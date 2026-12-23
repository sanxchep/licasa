# Hostile-input harnesses for the parsers and readers Licasa wrote itself (tests/fuzz).
# Every build replays the saved inputs; LICASA_BUILD_FUZZERS (Clang) adds one libFuzzer target
# per harness, driven by tools/run_fuzzers.py.

set(LICASA_FUZZ_TARGETS
        motionPhoto appleIdentifier livePhotoPair assetProbe containerMetadata imageProbe
        fastPnm fastXpm readerQoi readerApng readerJp2 readerHeif readerJxl
        readerAvif readerRaw decodeReply)

add_library(licasa_fuzz_harnesses STATIC
        tests/fuzz/fuzz_asset_probe.cpp
        tests/fuzz/fuzz_containers.cpp
        tests/fuzz/fuzz_decode_reply.cpp
        tests/fuzz/fuzz_fast_readers.cpp
        tests/fuzz/fuzz_image_probe.cpp
        tests/fuzz/fuzz_live_photo.cpp
        tests/fuzz/fuzz_motion_photo.cpp
        tests/fuzz/fuzz_reader_plugins.cpp
        tests/fuzz/fuzz_support.cpp
        tests/fuzz/fuzz_support.h
        tests/fuzz/fuzz_targets.h
        src/io/byte_range_device.cpp
        src/io/byte_range_device.h
        src/media/android_motion_photo.cpp
        src/media/live_photo_pairing.cpp
        src/media/photo_asset_probe.cpp
        src/media/photo_asset_probe.h)
target_include_directories(licasa_fuzz_harnesses PUBLIC tests/fuzz)
target_link_libraries(licasa_fuzz_harnesses PUBLIC licasa_image_services)
target_compile_definitions(licasa_fuzz_harnesses PRIVATE
        "LICASA_FUZZ_PLUGIN_DIR=\"${CMAKE_CURRENT_BINARY_DIR}/plugins\"")

# zlib builds the generated PNG inputs and repairs PNG checksums while fuzzing.
find_package(ZLIB REQUIRED)
target_link_libraries(licasa_fuzz_harnesses PUBLIC ZLIB::ZLIB)

set(licasa_fuzz_definitions)
if(LICASA_HAVE_FAST_PNG_DECODE)
    list(APPEND licasa_fuzz_definitions LICASA_HAVE_FAST_PNG_DECODE)
    list(APPEND LICASA_FUZZ_TARGETS fastPng fastPngRows svgz)
endif()
if(LICASA_HAVE_FAST_PNG_PREVIEW)
    target_sources(licasa_fuzz_harnesses PRIVATE tests/fuzz/fuzz_fast_png_preview.cpp)
    list(APPEND licasa_fuzz_definitions LICASA_HAVE_FAST_PNG_PREVIEW)
    list(APPEND LICASA_FUZZ_TARGETS fastPngPreview)
endif()
if(LICASA_HAVE_FAST_TIFF_PREVIEW)
    list(APPEND licasa_fuzz_definitions LICASA_HAVE_FAST_TIFF_PREVIEW)
    list(APPEND LICASA_FUZZ_TARGETS fastTiff)
endif()
if(LICASA_WEBP_FOUND)
    list(APPEND licasa_fuzz_definitions LICASA_HAVE_FAST_WEBP_PREVIEW)
    list(APPEND LICASA_FUZZ_TARGETS fastWebp)
endif()
if(LICASA_ENABLE_EARLY_PROGRESSIVE_JPEG)
    list(APPEND licasa_fuzz_definitions LICASA_EARLY_PROGRESSIVE_JPEG)
    list(APPEND LICASA_FUZZ_TARGETS progressiveJpeg)
endif()
if(LICASA_ENABLE_MOTION_PLAYBACK)
    target_sources(licasa_fuzz_harnesses PRIVATE
            tests/fuzz/fuzz_video_preflight.cpp
            src/media/motion/motion_photo_playback.h)
    target_link_libraries(licasa_fuzz_harnesses PUBLIC Qt6::Multimedia)
    list(APPEND licasa_fuzz_definitions LICASA_FUZZ_HAVE_VIDEO)
    list(APPEND LICASA_FUZZ_TARGETS videoPreflight)
endif()
target_compile_definitions(licasa_fuzz_harnesses PUBLIC ${licasa_fuzz_definitions})
licasa_enable_warnings(licasa_fuzz_harnesses)

set(licasa_fuzz_plugins)
foreach(plugin IN ITEMS licasa_qoi_plugin licasa_jp2_plugin
        licasa_apng licasa_apng_plugin licasa_heif licasa_heif_plugin licasa_jxl licasa_jxl_plugin
        licasa_avif licasa_avif_plugin licasa_raw licasa_raw_plugin)
    if(TARGET ${plugin})
        list(APPEND licasa_fuzz_plugins ${plugin})
    endif()
endforeach()
add_dependencies(licasa_fuzz_harnesses ${licasa_fuzz_plugins})

add_executable(licasa_fuzz_replay tests/fuzz/replay_main.cpp tests/fuzz/fuzz_seeds.cpp
        tests/fuzz/fuzz_seeds.h)
target_link_libraries(licasa_fuzz_replay PRIVATE licasa_fuzz_harnesses)
licasa_enable_warnings(licasa_fuzz_replay)
if(BUILD_TESTING)
    list(APPEND LICASA_TEST_TARGETS licasa_fuzz_replay)
    add_test(NAME licasa_fuzz_regressions COMMAND licasa_fuzz_replay
            "${CMAKE_CURRENT_SOURCE_DIR}/tests/fuzz/regressions")
    set_tests_properties(licasa_fuzz_regressions PROPERTIES
            TIMEOUT 120 LABELS "security;fast")
endif()

if(LICASA_BUILD_FUZZERS)
    if(NOT CMAKE_CXX_COMPILER_ID MATCHES "Clang")
        message(FATAL_ERROR "LICASA_BUILD_FUZZERS needs Clang")
    endif()
    add_custom_target(licasa_fuzzers)
    foreach(target IN LISTS LICASA_FUZZ_TARGETS)
        add_executable(licasa_fuzz_${target} tests/fuzz/fuzz_entry.cpp)
        target_compile_definitions(licasa_fuzz_${target} PRIVATE LICASA_FUZZ_ENTRY=${target})
        if(target MATCHES "^(fastPng|fastPngPreview|readerApng|containerMetadata|imageProbe)$")
            target_compile_definitions(licasa_fuzz_${target} PRIVATE LICASA_FUZZ_REPAIR_PNG)
        endif()
        target_link_libraries(licasa_fuzz_${target} PRIVATE licasa_fuzz_harnesses)
        licasa_enable_warnings(licasa_fuzz_${target})
        target_link_options(licasa_fuzz_${target} PRIVATE -fsanitize=fuzzer)
        add_dependencies(licasa_fuzzers licasa_fuzz_${target})
    endforeach()
endif()
