#pragma once

#include <cstddef>
#include <cstdint>

// Every harness. Input layouts are described at each definition; tools/run_fuzzers.py writes the
// seed files in the same layouts.
namespace Licasa::Fuzz {

#define LICASA_FUZZ_TARGET(name) int name(const std::uint8_t* data, std::size_t size)

LICASA_FUZZ_TARGET(motionPhoto);
LICASA_FUZZ_TARGET(appleIdentifier);
LICASA_FUZZ_TARGET(livePhotoPair);
LICASA_FUZZ_TARGET(assetProbe);
LICASA_FUZZ_TARGET(videoPreflight);
LICASA_FUZZ_TARGET(containerMetadata);
LICASA_FUZZ_TARGET(imageProbe);
LICASA_FUZZ_TARGET(fastPng);
LICASA_FUZZ_TARGET(fastPngRows);
LICASA_FUZZ_TARGET(fastPngPreview);
LICASA_FUZZ_TARGET(fastPnm);
LICASA_FUZZ_TARGET(fastXpm);
LICASA_FUZZ_TARGET(fastTiff);
LICASA_FUZZ_TARGET(fastWebp);
LICASA_FUZZ_TARGET(progressiveJpeg);
LICASA_FUZZ_TARGET(svgz);
LICASA_FUZZ_TARGET(readerQoi);
LICASA_FUZZ_TARGET(readerApng);
LICASA_FUZZ_TARGET(readerJp2);
LICASA_FUZZ_TARGET(readerHeif);
LICASA_FUZZ_TARGET(readerJxl);
LICASA_FUZZ_TARGET(readerAvif);
LICASA_FUZZ_TARGET(readerRaw);
LICASA_FUZZ_TARGET(decodeReply);

} // namespace Licasa::Fuzz
