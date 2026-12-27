#!/usr/bin/env python3
"""Verify installed image codecs, bounds, lazy loading, and package-local libraries."""
import argparse
import hashlib
import json
import os
from pathlib import Path
import subprocess
import shutil
import sys
import tempfile
from urllib.request import urlopen

from fetch_raw_vendor_samples import fetch_samples as fetch_raw_samples

ROOT = Path(__file__).resolve().parents[1]

# AVIF_PACKAGE_AUTOMATION_V1
# APNG_STAGE3_PACKAGE_AUTOMATION_V1
# HEIF_SEQUENCE_STAGE3_PACKAGE_AUTOMATION_V1
VENDOR_SAMPLES = {
    "iphone15pro.heic": (
        "https://dl.photoprism.app/samples/Brands/Apple/Apple%20iPhone%2015%20Pro/iphone_15_pro.heic",
        "c68e438f92341da271a731a059113db9395366f4c2f78ead5ded64deba7de463"),
    "xiaomi-mi10-ultra.heic": (
        "https://dl.photoprism.app/samples/Brands/Xiaomi/Xiaomi%20Mi%2010%20Ultra/IMG_20211010_145903.HEIC",
        "37e9ce9a3c6d9083322566a869e390d45df3d7aed991d77ddfe880d822326e37"),
}


def require(condition, *detail):
    """A qualification gate. Unlike `assert`, it also runs under `python -O`."""
    if not condition:
        raise AssertionError(*detail)


def parse_arguments():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("prefix", type=Path)
    parser.add_argument("--vendor-cache", type=Path, required=True)
    parser.add_argument("--output", type=Path, required=True)
    parser.add_argument("--jxl", action="store_true")
    parser.add_argument(
        "--jp2", action="store_true", help="qualify the installed JPEG 2000 reader"
    )
    parser.add_argument("--raw", action="store_true")
    parser.add_argument(
        "--avif",
        action="store_true",
        help="qualify the installed AVIF reader with the pinned public corpus",
    )
    # AVIF_STAGE4_PACKAGE_ANIMATION_V1
    parser.add_argument(
        "--avif-animation",
        action="store_true",
        help="qualify installed animated-AVIF frame count, timing and seeking",
    )
    parser.add_argument(
        "--apng",
        action="store_true",
        help="qualify the installed APNG reader, animation contract and PNG fallback",
    )
    parser.add_argument(
        "--heif-sequence",
        type=Path,
        help="qualify an installed HEIF image-sequence reader with a pinned external fixture",
    )
    return parser, parser.parse_args()


# Fixtures and inputs.

def fetch_vendor_samples(cache):
    """Download the public camera samples once and verify their digests on every run."""
    sources = {}
    for name, (url, digest) in VENDOR_SAMPLES.items():
        path = cache / name
        if not path.exists():
            with urlopen(url, timeout=30) as response:
                data = response.read(32 * 1024 * 1024 + 1)
            if len(data) > 32 * 1024 * 1024 or hashlib.sha256(data).hexdigest() != digest:
                raise RuntimeError(f"Invalid sample download: {name}")
            path.write_bytes(data)
        if hashlib.sha256(path.read_bytes()).hexdigest() != digest:
            raise RuntimeError(f"Sample checksum mismatch: {path}")
        sources[name] = {"url": url, "sha256": digest, "provenance": "PhotoPrism public camera-test samples"}
    return sources


def still_samples(args, cache):
    """Return the fixtures for the requested readers and the provenance of any camera RAW."""
    assets = ROOT / "tests/test-assets"
    samples = list((assets / "modern/heif").rglob("*.heic")) + [cache / n for n in VENDOR_SAMPLES]
    if args.jxl:
        samples += list((assets / "modern/jxl").rglob("*.jxl"))
    if args.jp2:
        samples += [
            assets / "formats/additional-probes/jpeg-2000.jp2",
            assets / "formats/additional-probes/jpeg-2000-codestream.j2k",
        ]
    raw_sources = {}
    if args.raw:
        raw_paths, raw_provenance = fetch_raw_samples(cache / "raw", check_only=True, verbose=False)
        for source, path in zip(raw_provenance, raw_paths, strict=True):
            raw_sources[path.name] = source
            samples.append(path)
        samples += list((assets / "modern/raw").glob("*.dng"))
    return samples, raw_sources


def apng_fixtures():
    """Return every APNG fixture, the animated one to probe and a plain PNG."""
    apng_dir = ROOT / "tests/test-assets/animated/apng"
    samples = sorted(apng_dir.glob("*.apng"))
    if not samples:
        raise RuntimeError(f"APNG package qualification has no fixtures under {apng_dir}")
    animation = apng_dir / "hd-transparent-1280x720.apng"
    if not animation.is_file():
        raise RuntimeError(f"APNG package qualification requires {animation}")
    static_png = ROOT / "tests/test-assets/formats/core-matrix/png/full-hd-1920x1080.png"
    if not static_png.is_file():
        raise RuntimeError(f"APNG package qualification requires static PNG fixture {static_png}")
    return samples, animation, static_png


def avif_fixtures(corpus):
    """Return the representative AVIF stills and the reference PNG from the pinned corpus."""
    samples = [
        corpus / "link-u-avif-sample-images/kimono.avif",
        corpus / "link-u-avif-sample-images/kimono.crop.avif",
        corpus / "libavif-v1.4.2/tests/data/draw_points_idat_progressive.avif",
    ]
    reference_png = corpus / "link-u-avif-sample-images/kimono.png"
    required = [
        corpus / "sources.json",
        ROOT / "tools/fetch_avif_corpus.py",
        ROOT / "tests/test-assets/modern/avif/external-sources.json",
        reference_png,
        *samples,
    ]
    missing = [str(path) for path in required if not path.exists()]
    if missing:
        raise RuntimeError(
            "AVIF package qualification requires the verified public corpus; missing: " + ", ".join(missing)
        )
    return samples, reference_png


def avif_animation_fixture():
    """Return the pinned 4K animation and its description."""
    animation_dir = ROOT / "build/deps/avif-animation-large"
    animation = animation_dir / "avif-4k-8f-10fps.avif"
    fixture_path = animation_dir / "fixture.json"
    if not animation.is_file() or not fixture_path.is_file():
        raise RuntimeError(
            "AVIF animation qualification requires the pinned 4K fixture "
            "and fixture.json under build/deps/avif-animation-large"
        )
    fixture = json.loads(fixture_path.read_text(encoding="utf-8"))
    digest = hashlib.sha256(animation.read_bytes()).hexdigest()
    if digest != fixture["sha256"]:
        raise RuntimeError(f"Animated AVIF fixture checksum mismatch: {digest}")
    require(fixture["width"] == 3840)
    require(fixture["height"] == 2160)
    require(fixture["frames"] == 8)
    return animation, fixture


def verify_avif_corpus(corpus, scratch):
    """Run the corpus verifier offline on a copy and return its evidence.

    The corpus is a read-only input in the container, and fetch_avif_corpus.py rewrites
    sources.json even with --offline, so the verifier gets an exact temporary copy.
    """
    verified_copy = scratch / "verified-avif-corpus"
    shutil.copytree(corpus, verified_copy, symlinks=True)
    verified = subprocess.run(
        [
            sys.executable,
            str(ROOT / "tools/fetch_avif_corpus.py"),
            "--manifest",
            str(ROOT / "tests/test-assets/modern/avif/external-sources.json"),
            "--output",
            str(verified_copy),
            "--offline",
        ],
        capture_output=True,
        text=True,
        check=True,
        timeout=30,
    )
    return {
        "corpus_provenance": json.loads((verified_copy / "sources.json").read_text(encoding="utf-8")),
        "corpus_offline_verifier_stdout": verified.stdout,
    }


# Installed programs.

def package_environment(config_home):
    """The caller's environment without developer libraries, with hostile allocation overrides."""
    env = dict(os.environ)
    env.pop("QT_PLUGIN_PATH", None)
    env.pop("LD_LIBRARY_PATH", None)
    env.update(QT_QPA_PLATFORM="offscreen", XDG_CONFIG_HOME=config_home,
               QT_IMAGEIO_MAXALLOC="0", LIBHEIF_SECURITY_LIMITS="off")
    return env


def run_diagnostics(prefix, mode, megapixels, paths, *, env, timeout):
    completed = subprocess.run(
        [str(prefix / "bin/licasa_diagnostics"), mode, "--megapixels", str(megapixels), *map(str, paths)],
        env=env, capture_output=True, text=True, check=True, timeout=timeout
    )
    return json.loads(completed.stdout)


def run_animation_probe(prefix, sample_path, *, env, timeout, forced_format=None):
    probe_binary = prefix / "bin/licasa_animation_probe"
    if not probe_binary.is_file():
        raise RuntimeError(f"installed animation probe is missing: {probe_binary}")

    command = [str(probe_binary), str(sample_path)]
    if forced_format is not None:
        command.append(forced_format)
    completed = subprocess.run(
        command, env=env, capture_output=True, text=True, check=True, timeout=timeout
    )
    # Read the final line from stdout, falling back only when stdout is blank.
    output = completed.stdout.strip() or completed.stderr.strip()
    return json.loads(output.splitlines()[-1])


# Animation contracts.

def require_frame_seeks(probe, requested, frame_size_ok):
    """Each requested frame decodes at an acceptable size and delay, then frame 0 again."""
    checks = probe["frame_checks"]
    require([row["requested"] for row in checks] == requested, checks)
    for row in checks:
        require(row["jumped"] and row["decoded"], row)
        require(row["current"] == row["requested"], row)
        require(frame_size_ok(row), row)
        require(10 <= row["delay_ms"] <= 60000, row)
    back = probe["seek_back_to_zero"]
    require(back["jumped"] and back["decoded"] and back["current"] == 0, back)


def require_packaged(libraries, prefix, codec):
    for library in libraries:
        require(library.resolve(strict=True).is_relative_to(prefix),
                f"{codec} escaped installed package: {library}")


def probe_heif_sequence(prefix, sample, env):
    probe = run_animation_probe(prefix, sample, env=env, timeout=120, forced_format="heics")
    require(probe["ok"], probe)
    require(probe["forced_format"] == "heics", probe)
    require(probe["format"] == "heics", probe)
    require(probe["animation"] is True, probe)
    require(probe["frames_initial"] == 0, probe)
    require(probe["streaming_count_discovery"] is True, probe)
    require(probe["frames"] == 120, probe)
    require(probe["loop_count"] == 0, probe)
    require(probe["declared_width"] == 256, probe)
    require(probe["declared_height"] == 144, probe)
    require("heics" in probe["read_formats"], probe)
    require("heifs" in probe["read_formats"], probe)
    require("image/heic-sequence" in probe["read_mime_types"], probe)
    require("image/heif-sequence" in probe["read_mime_types"], probe)
    require("libheif 1.23.7" in probe["decoder_backend"], probe)
    require("libde265" in probe["decoder_backend"], probe)
    require("heif image sequence" in probe["preview_path"].lower(), probe)
    require_frame_seeks(probe, [0, 60, 119], lambda row: row["width"] == 256 and row["height"] == 144)
    require(int(probe["native_raster_pixels"]) == 256 * 144, probe)

    mapped = [Path(item) for item in probe["mapped_codec_libraries"]]
    require(any(item.name == "liblicasa_heif.so" for item in mapped), mapped)
    require(any(item.name == "libheif.so.1.23.7" for item in mapped), mapped)
    require(any(item.name.startswith("libde265.so.") for item in mapped), mapped)
    require_packaged(mapped, prefix, "HEIF sequence codec")
    return probe


def probe_avif_animation(prefix, sample, fixture, env):
    probe = run_animation_probe(prefix, sample, env=env, timeout=90)
    require(probe["ok"], probe)
    require(probe["format"] == "avif", probe)
    require(probe["animation"] is True, probe)
    require(probe["frames"] == fixture["frames"], probe)
    require(probe["declared_width"] == fixture["width"], probe)
    require(probe["declared_height"] == fixture["height"], probe)
    require("avif" in probe["read_formats"], probe)
    require("image/avif" in probe["read_mime_types"], probe)
    require(probe["can_read_after_last"] is False, probe)
    require_frame_seeks(
        probe, [0, 4, 7],
        lambda row: row["width"] == fixture["width"] and row["height"] == fixture["height"])
    require(int(probe["native_raster_pixels"]) == fixture["width"] * fixture["height"], probe)

    mapped = [Path(item) for item in probe["mapped_codec_libraries"]]
    require(any("libavif" in item.name for item in mapped), mapped)
    require(any("libdav1d" in item.name for item in mapped), mapped)
    require(any("libyuv" in item.name for item in mapped), mapped)
    require_packaged(mapped, prefix, "animated AVIF")
    return probe


def probe_apng_animation(prefix, sample, env):
    probe = run_animation_probe(prefix, sample, env=env, timeout=30, forced_format="apng")
    require(probe["ok"], probe)
    require(probe["forced_format"] == "apng", probe)
    require(probe["format"] == "apng", probe)
    require(probe["animation"] is True, probe)
    require(probe["frames"] >= 2, probe)
    require(probe["declared_width"] == 1280, probe)
    require(probe["declared_height"] == 720, probe)
    require("apng" in probe["read_formats"], probe)
    require("image/apng" in probe["read_mime_types"], probe)
    require(probe["can_read_after_last"] is False, probe)
    require_frame_seeks(
        probe, [0, probe["frames"] // 2, probe["frames"] - 1],
        lambda row: 0 < row["width"] <= 1280 and 0 < row["height"] <= 720)
    require(0 < int(probe["native_raster_pixels"]) <= 1280 * 720, probe)

    mapped = [Path(item) for item in probe["mapped_codec_libraries"]]
    backends = [item for item in mapped if "licasa_apng" in item.name]
    require(backends, mapped)
    require_packaged(backends, prefix, "APNG backend")
    return probe


# Probes that run before the fixtures are decoded.

def require_lazy_avif(report):
    """Discovering image/avif for a plain PNG must not load libavif, dav1d or libyuv."""
    sample = report["samples"][0]
    require(sample["decoded"] and sample["format"] == "png", sample)
    eager = [
        library
        for library in sample["process"]["mapped_optional_libraries"]
        if any(token in Path(library).name for token in ("libavif", "libdav1d", "libyuv"))
    ]
    require(not eager, f"ordinary PNG eagerly loaded AVIF native libraries: {eager}")


def probe_apng(prefix, animation, static_png, scratch, env):
    """The animation contract, then a plain PNG and an APNG named .png taking the right reader."""
    animation_probe = probe_apng_animation(prefix, animation, env)

    static_probe = run_diagnostics(prefix, "--formats", 25, [static_png], env=env, timeout=30)
    sample = static_probe["samples"][0]
    require(sample["decoded"], sample)
    require(sample["format"] == "png", sample)
    require(sample["animation"] is False, sample)

    apng_as_png = scratch / "apng-as-png.png"
    shutil.copyfile(animation, apng_as_png)
    renamed_probe = run_diagnostics(prefix, "--formats", 25, [apng_as_png], env=env, timeout=30)
    sample = renamed_probe["samples"][0]
    require(sample["decoded"], sample)
    require(sample["format"] == "apng", sample)
    require(sample["animation"] is True, sample)
    require(sample["frames"] >= 2, sample)
    return {
        "animation_probe": animation_probe,
        "static_png_fallback_probe": static_probe,
        "apng_stored_as_png_probe": renamed_probe,
    }


# The decode report.

def require_registrations(report, prefix, args):
    """Nothing loads early, and each requested reader is registered and advertised."""
    require(not report["before_decode"]["mapped_optional_libraries"], "codec library eagerly loaded")
    require(report["qt_allocation_mib"] == 191)
    desktop = (prefix / "share/applications/licasa.desktop").read_text()
    advertised = next(line.removeprefix("MimeType=").split(";")
                      for line in desktop.splitlines() if line.startswith("MimeType="))
    require(set(advertised) - {""} <= set(report["read_mime_types"]), "desktop advertises a missing reader")

    if args.avif:
        require("avif" in report["read_formats"], "installed package does not expose AVIF")
        require("image/avif" in report["read_mime_types"], "Qt AVIF plugin does not advertise image/avif")
        require("image/avif" in advertised, "installed desktop file does not advertise image/avif")

    if args.jp2:
        require("jp2" in report["read_formats"], "installed package does not expose JP2")
        jp2_plugin = prefix / "lib/licasa/plugins/imageformats/liblicasa_jp2_plugin.so"
        require(jp2_plugin.is_file(), jp2_plugin)

    if args.apng:
        require("apng" in report["read_formats"], "installed package does not expose APNG")
        require("image/apng" in report["read_mime_types"], "Qt APNG plugin does not advertise image/apng")
        require("image/apng" in advertised,
                "installed desktop file does not advertise qualified image/apng support")

    if args.heif_sequence:
        require("heics" in report["read_formats"], "installed package does not expose HEIC sequences")
        require("heifs" in report["read_formats"], "installed package does not expose HEIF sequences")
        require("image/heic-sequence" in report["read_mime_types"],
                "Qt HEIF plugin does not advertise image/heic-sequence")
        require("image/heif-sequence" in report["read_mime_types"],
                "Qt HEIF plugin does not advertise image/heif-sequence")
        require("image/heic-sequence" in advertised,
                "desktop file does not advertise qualified image/heic-sequence support")
        require("image/heif-sequence" in advertised,
                "desktop file does not advertise qualified image/heif-sequence support")


def require_apng_still(sample):
    require(sample["format"] == "apng", sample)
    require(sample["animation"] is True, sample)
    require(sample["frames"] >= 2, sample)
    declared_pixels = sample["declared_width"] * sample["declared_height"]
    require(declared_pixels > 0, sample)
    require(0 < sample["largest_native_raster_pixels"] <= declared_pixels, sample)
    require(sample["native_scaled_option"] is False, sample)
    require("full admitted apng canvas" in sample["preview_path"].lower(), sample)


def require_avif_still(sample):
    require(sample["format"] == "avif", sample)
    require("libavif 1.4.2" in sample["decoder_backend"], sample)
    require("dav1d" in sample["decoder_backend"], sample)
    require("libyuv 1924" in sample["decoder_backend"], sample)
    declared_pixels = sample["declared_width"] * sample["declared_height"]
    require(declared_pixels > 0, sample)
    require(sample["largest_native_raster_pixels"] >= declared_pixels, sample)
    require("full native raster required" in sample["preview_path"].lower(), sample)


def require_sample(sample, before_decode, prefix, jp2):
    """One fixture's row: refused where it must be, otherwise decoded within bounds."""
    path = Path(sample["path"])
    suffix = path.suffix.lower()
    if suffix == ".dng":
        require(not sample["raw_development"], sample)
        if path.name in ("broken-preview-offset.dng", "oversized-preview.dng", "truncated.dng",
                         "no-preview.dng"):
            require(not sample["decoded"] and sample["largest_native_raster_pixels"] == 0, sample)
            return
    if path.parent.name == "broken":
        require(not sample["decoded"] and sample["largest_native_raster_pixels"] == 0, sample)
        return
    if path.name in ("single-48mp.heic", "large-48mp.jxl"):
        require(not sample["decoded"] and "limit" in sample["codec_error"], sample)
        require(sample["largest_native_raster_pixels"] == 0, sample)
        return
    require(sample["decoded"], sample)

    if suffix == ".apng":
        require_apng_still(sample)
    if suffix == ".avif":
        require_avif_still(sample)
    if jp2 and suffix in (".jp2", ".j2k"):
        require(sample["format"] == "jp2", sample)
        require((sample["declared_width"], sample["declared_height"]) == (640, 360), sample)

    require(0 < sample["decoded_width"] <= 1200 and 0 < sample["decoded_height"] <= 900, sample)
    require(sample["largest_native_raster_pixels"] <= 25_000_000, sample)
    require(sample["process"]["storage_write_bytes"] == before_decode["storage_write_bytes"],
            "format decode wrote to storage")
    for library in sample["process"]["mapped_optional_libraries"]:
        require(Path(library).is_relative_to(prefix), f"developer/system codec dependency: {library}")


def require_decodes(report, prefix, jp2):
    before_decode = report["before_decode"]
    quick = [path for path in before_decode["mapped_qt_libraries"] if "libQt6Quick.so." in path]
    require(len(quick) == 1 and Path(quick[0]).is_relative_to(prefix),
            "package is missing the Qt Quick cleanup fix")
    for sample in report["samples"]:
        require_sample(sample, before_decode, prefix, jp2)


def require_admitted_48mp(admitted, prefix):
    """A 48 MP single-coded image refused at 25 MP decodes within a 100 MP budget."""
    sample = admitted["samples"][0]
    require(sample["decoded"] and sample["largest_native_raster_pixels"] == 48_000_000, sample)
    require(sample["decoded_width"] == 1200 and sample["decoded_height"] == 900, sample)
    require(sample["process"]["storage_write_bytes"] == admitted["before_decode"]["storage_write_bytes"])
    for library in sample["process"]["mapped_optional_libraries"]:
        require(Path(library).is_relative_to(prefix), library)


# Linkage of each private codec, and its section of the report.

def installed_codec(prefix, codec):
    """Return the codec's native backend and Qt adapter."""
    backend = prefix / f"lib/licasa/plugins/licasa-codecs/liblicasa_{codec}.so"
    adapter = prefix / f"lib/licasa/plugins/imageformats/liblicasa_{codec}_plugin.so"
    require(backend.is_file(), backend)
    require(adapter.is_file(), adapter)
    return backend, adapter


def linkage(library):
    return subprocess.check_output(["ldd", str(library)], text=True)


def resolved_dependency(backend_linkage, soname, prefix):
    prefix_text = soname + " => "
    for line in backend_linkage.splitlines():
        stripped = line.strip()
        if stripped.startswith(prefix_text):
            value = stripped.split("=>", 1)[1].split("(", 1)[0].strip()
            require(value and value != "not found", f"{soname} did not resolve: {line}")
            path = Path(value).resolve(strict=True)
            require(path.is_relative_to(prefix), f"{soname} escaped installed package: {path}")
            return path
    raise AssertionError(f"{soname} missing from backend linkage")


def qualify_avif(report, prefix, corpus, samples):
    rows = [sample for sample in report["samples"] if Path(sample["path"]).suffix.lower() == ".avif"]
    require(len(rows) == len(samples), rows)
    mapped = [
        library
        for sample in rows
        for library in sample["process"]["mapped_optional_libraries"]
        if "libavif" in Path(library).name
    ]
    require(mapped, "AVIF decode did not map libavif")
    for library in mapped:
        require(Path(library).is_relative_to(prefix), library)

    backend, adapter = installed_codec(prefix, "avif")
    backend_ldd = linkage(backend)
    adapter_ldd = linkage(adapter)
    forbidden_adapter = [token for token in ("libavif", "libdav1d", "libyuv") if token in adapter_ldd]
    require(not forbidden_adapter,
            f"Qt AVIF adapter eagerly links native AVIF libraries: {forbidden_adapter}")
    return {
        "backend_linkage": {
            soname: str(resolved_dependency(backend_ldd, soname, prefix))
            for soname in ("libavif.so.16", "libdav1d.so.7", "libyuv.so")
        },
        "adapter_native_dependencies": forbidden_adapter,
        "representative_samples": [str(path.relative_to(corpus)) for path in samples],
    }


def qualify_heif_sequence(prefix, sample, probe):
    backend, adapter = installed_codec(prefix, "heif")
    backend_ldd = linkage(backend)
    adapter_ldd = linkage(adapter)
    require("libheif" not in adapter_ldd and "libde265" not in adapter_ldd,
            "Qt HEIF adapter must lazy-load the native HEIF backend")
    return {
        "fixture": str(sample),
        "animation_probe": probe,
        "backend_ldd": backend_ldd,
        "adapter_ldd": adapter_ldd,
        "desktop_mime_advertised": True,
        "libheif_version": "1.23.7",
        "libde265_version": "1.1.3",
    }


def qualify_apng(prefix, samples, evidence):
    backend, adapter = installed_codec(prefix, "apng")
    backend_ldd = linkage(backend)
    adapter_ldd = linkage(adapter)
    require("licasa_apng" not in adapter_ldd, "Qt APNG adapter must lazy-load the APNG backend")
    return {
        "fixtures": [str(path.relative_to(ROOT)) for path in samples],
        **evidence,
        "backend_ldd": backend_ldd,
        "adapter_ldd": adapter_ldd,
        "new_native_dependencies": [],
        "desktop_mime_advertised": True,
    }


def print_verdicts(args, sample_count):
    print(f"Verified {sample_count} installed image samples; native codecs stayed lazy and package-local.")
    if args.avif:
        print(
            "AVIF package gate passed: corpus provenance, MIME registration, "
            "PNG lazy loading, representative still/clap/progressive decode, "
            "native-raster accounting, and package-local linkage verified."
        )
        if args.avif_animation:
            print(
                "AVIF animation package gate passed: 4K/8-frame metadata, "
                "frame 0/middle/final decode, timing, backward seek, native "
                "raster accounting, MIME registration and package-local native "
                "libraries verified."
            )
    if args.jp2:
        print("JP2 package gate passed: JP2 and raw J2K decoded through the installed reader.")
    if args.heif_sequence:
        print(
            "HEIF sequence package gate passed: streaming frame-count discovery, "
            "120-frame seeking, timing, backward seek, native-raster accounting, "
            "sequence MIME registration and package-local libheif/libde265 verified."
        )
    if args.apng:
        print(
            "APNG package gate passed: installed APNG registration, representative "
            "fixtures, animation seeking, static-PNG fallthrough, native-raster "
            "accounting, desktop MIME advertisement and package-local backend verified."
        )


def main():
    parser, args = parse_arguments()
    # A failed rerun must not leave an earlier successful qualification receipt.
    args.output.parent.mkdir(parents=True, exist_ok=True)
    args.output.write_text("{}\n")
    prefix = args.prefix.resolve(strict=True)
    cache = args.vendor_cache.resolve()
    cache.mkdir(parents=True, exist_ok=True)
    heif_sequence = args.heif_sequence.resolve(strict=True) if args.heif_sequence else None

    sources = fetch_vendor_samples(cache)
    samples, raw_sources = still_samples(args, cache)
    sources.update(raw_sources)
    if args.apng:
        apng_samples, apng_animation, apng_static_png = apng_fixtures()
        samples += apng_samples
    if args.avif_animation and not args.avif:
        parser.error("--avif-animation requires --avif")
    if args.avif:
        avif_corpus = ROOT / "build/deps/avif-samples"
        avif_samples, avif_reference_png = avif_fixtures(avif_corpus)
        samples += avif_samples
        if args.avif_animation:
            avif_animation_path, avif_fixture = avif_animation_fixture()

    single_48mp_heic = ROOT / "tests/test-assets/modern/heif/single-48mp.heic"
    with tempfile.TemporaryDirectory(prefix="licasa-package-smoke-") as temporary:
        scratch = Path(temporary)
        if args.avif:
            avif_corpus_evidence = verify_avif_corpus(avif_corpus, scratch)
        env = package_environment(temporary)
        if heif_sequence:
            heif_probe = probe_heif_sequence(prefix, heif_sequence, env)
        if args.avif:
            lazy_png = run_diagnostics(prefix, "--formats", 25, [avif_reference_png], env=env, timeout=30)
            if args.avif_animation:
                avif_animation_probe = probe_avif_animation(prefix, avif_animation_path, avif_fixture, env)
            require_lazy_avif(lazy_png)
        if args.apng:
            apng_evidence = probe_apng(prefix, apng_animation, apng_static_png, scratch, env)

        report = run_diagnostics(prefix, "--formats", 25, sorted(samples), env=env, timeout=60)
        admitted = run_diagnostics(prefix, "--formats", 100, [single_48mp_heic], env=env, timeout=60)
        admitted_jxl = None
        if args.jxl:
            large_jxl = ROOT / "tests/test-assets/modern/jxl/large-48mp.jxl"
            admitted_jxl = run_diagnostics(prefix, "--formats", 100, [large_jxl], env=env, timeout=60)
        viewer_env = dict(env, QT_QUICK_BACKEND="software", QSG_RENDER_LOOP="basic")
        rejected_viewer = run_diagnostics(prefix, "--viewer", 25, [single_48mp_heic], env=viewer_env,
                                          timeout=40)

    require_registrations(report, prefix, args)
    require_decodes(report, prefix, args.jp2)
    if args.avif:
        report["avif_package_qualification"] = {
            **avif_corpus_evidence,
            "isolated_png_lazy_probe": lazy_png,
            **qualify_avif(report, prefix, avif_corpus, avif_samples),
        }
        if args.avif_animation:
            report["avif_package_qualification"].update(
                animation_fixture=avif_fixture, animation_probe=avif_animation_probe)
    if heif_sequence:
        report["heif_sequence_package_qualification"] = qualify_heif_sequence(prefix, heif_sequence,
                                                                              heif_probe)
    if args.apng:
        report["apng_package_qualification"] = qualify_apng(prefix, apng_samples, apng_evidence)

    report["vendor_sample_sources"] = sources
    require(admitted["qt_allocation_mib"] == 763)
    require_admitted_48mp(admitted, prefix)
    report["automatic_single_coded_at_100mp"] = admitted
    if admitted_jxl:
        require_admitted_48mp(admitted_jxl, prefix)
        report["admitted_jxl_at_100mp"] = admitted_jxl
    require(rejected_viewer.get("image_failed") and rejected_viewer["first_error_presented_ms"] < 5000,
            rejected_viewer)
    require("first_preview_presented_ms" not in rejected_viewer, rejected_viewer)
    report["rejected_single_coded_window_at_25mp"] = rejected_viewer
    report["qualification"] = (
        "Installed package; no development library/plugin environment; hostile allocation overrides; "
        "all decodes and bounds checked. Qt base runtime supplied by Ubuntu 24.04."
    )
    args.output.parent.mkdir(parents=True, exist_ok=True)
    args.output.write_text(json.dumps(report, indent=2) + "\n")
    print_verdicts(args, len(samples))


if __name__ == "__main__":
    main()
