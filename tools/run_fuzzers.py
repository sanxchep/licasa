#!/usr/bin/env python3
"""Seed and run the libFuzzer targets of a LICASA_BUILD_FUZZERS build (tests/fuzz).

Configure with Clang and -DLICASA_BUILD_FUZZERS=ON -DLICASA_SANITIZER=address,undefined
-DCMAKE_CXX_FLAGS=-fsanitize=fuzzer-no-link, build licasa_fuzzers and licasa_fuzz_replay, then:

    python3 tools/run_fuzzers.py BUILD --seconds 120

Corpora persist in BUILD/fuzz-corpus; crashing inputs land in BUILD/fuzz-artifacts and every run
writes BUILD/fuzz-logs/<target>.log. Keep a crashing input as tests/fuzz/regressions/<target>/.
"""
import argparse
import concurrent.futures
import gzip
import os
from pathlib import Path
import re
import struct
import subprocess
import sys
import zlib

ROOT = Path(__file__).resolve().parents[1]
ASSET_ROOTS = (ROOT / "tests/test-assets", ROOT / "test-assets")
SEED_LIMIT = 192 * 1024
# Order of tests/fuzz/fuzz_image_probe.cpp.
PROBE_EXTENSIONS = ["png", "svg", "svgz", "webp", "jpg", "tif", "bmp", "gif", "ico", "xpm",
                    "pbm", "ppm", "tga", "qoi", "jp2", "heic", "avif", "jxl", "dng"]


def u16(value):
    return struct.pack(">H", value)


def u32(value):
    return struct.pack(">I", value)


def le16(value):
    return struct.pack("<H", value)


def le32(value):
    return struct.pack("<I", value)


def box(kind, payload):
    return u32(len(payload) + 8) + kind + payload


def assets(*suffixes, limit=SEED_LIMIT):
    found = []
    for root in ASSET_ROOTS:
        if root.is_dir():
            found += [path for path in sorted(root.rglob("*"))
                      if path.is_file() and path.suffix.lower() in suffixes
                      and path.stat().st_size <= limit]
    return [path.read_bytes() for path in found]


def png_chunk(kind, data):
    return u32(len(data)) + kind + data + u32(zlib.crc32(kind + data))


def png(width, height, color=2, depth=8, interlace=0, before=(), after=()):
    channels = {0: 1, 2: 3, 3: 1, 4: 2, 6: 4}[color]
    stride = (width * channels * depth + 7) // 8
    rows = b"".join(bytes([y % 5]) + bytes((x * 3 + y) % 256 for x in range(stride))
                    for y in range(height))
    header = u32(width) + u32(height) + bytes([depth, color, 0, 0, interlace])
    chunks = [png_chunk(b"IHDR", header), *before]
    if color == 3:
        chunks.append(png_chunk(b"PLTE", bytes(range(48))))
    chunks += [png_chunk(b"IDAT", zlib.compress(rows)), *after, png_chunk(b"IEND", b"")]
    return b"\x89PNG\r\n\x1a\n" + b"".join(chunks)


def apng(width, height):
    rows = b"".join(b"\0" + bytes((x + y) % 256 for x in range(width * 4)) for y in range(height))

    def control(sequence, delay):
        return png_chunk(b"fcTL", u32(sequence) + u32(width) + u32(height) + u32(0) + u32(0)
                         + u16(delay) + u16(100) + b"\0\0")

    header = u32(width) + u32(height) + bytes([8, 6, 0, 0, 0])
    return (b"\x89PNG\r\n\x1a\n" + png_chunk(b"IHDR", header)
            + png_chunk(b"acTL", u32(2) + u32(0)) + control(0, 10)
            + png_chunk(b"IDAT", zlib.compress(rows)) + control(1, 20)
            + png_chunk(b"fdAT", u32(2) + zlib.compress(rows)) + png_chunk(b"IEND", b""))


def tiff(width, height, samples=3, bits=8, compression=1, photometric=2, rows_per_strip=None,
         data=None):
    rows_per_strip = rows_per_strip or height
    stride = width * samples * bits // 8
    if data is None:
        data = bytes((i * 7) % 256 for i in range(stride * rows_per_strip))
    strip = zlib.compress(data) if compression in (8, 32946) else data
    entries = {256: (4, [width]), 257: (4, [height]), 258: (3, [bits] * samples),
               259: (3, [compression]), 262: (3, [photometric]), 273: (4, [0]),
               277: (3, [samples]), 278: (4, [rows_per_strip]), 279: (4, [len(strip)]),
               284: (3, [1])}
    if samples == 4:
        entries[338] = (3, [2])
    ifd_offset = 8
    extra_offset = ifd_offset + 2 + 12 * len(entries) + 4
    extra = b""
    records = []
    for tag, (kind, values) in sorted(entries.items()):
        size = 2 if kind == 3 else 4
        encoded = b"".join(le16(v) if kind == 3 else le32(v) for v in values)
        if len(values) * size > 4:
            records.append([tag, kind, len(values), le32(extra_offset + len(extra))])
            extra += encoded
        else:
            records.append([tag, kind, len(values), encoded.ljust(4, b"\0")])
    strip_offset = extra_offset + len(extra)
    for record in records:
        if record[0] == 273:
            record[3] = le32(strip_offset)
    body = le16(len(records)) + b"".join(le16(t) + le16(k) + le32(c) + v
                                         for t, k, c, v in records) + le32(0)
    return b"II*\0" + le32(ifd_offset) + body + extra + strip


def xpm(width, height, chars=1):
    keys = [".", "#"] if chars == 1 else ["..", "##"]
    lines = [f'"{width} {height} 2 {chars}"', f'"{keys[0]} c None"', f'"{keys[1]} c #3366CC"']
    lines += ['"' + "".join(keys[(x + y) % 2] for x in range(width)) + '"' for y in range(height)]
    return ("/* XPM */\nstatic char *seed[] = {\n" + ",\n".join(lines) + "\n};\n").encode()


def pnm(width, height):
    return (f"P6\n# seed\n{width} {height}\n255\n".encode()
            + bytes(i % 251 for i in range(width * height * 3)))


def tga(width, height):
    header = bytes([0, 0, 2, 0, 0, 0, 0, 0, 0, 0, 0, 0]) + le16(width) + le16(height)
    return header + bytes([24, 0]) + bytes(i % 253 for i in range(width * height * 3))


def bmp(width, height):
    stride = (width * 3 + 3) & ~3
    pixels = bytes(i % 241 for i in range(stride * abs(height)))
    info = le32(40) + struct.pack("<iiHHIIiiII", width, height, 1, 24, 0, len(pixels), 0, 0, 0, 0)
    return b"BM" + le32(14 + len(info) + len(pixels)) + le32(0) + le32(14 + len(info)) + info + pixels


def svg(width, height):
    return (f'<svg xmlns="http://www.w3.org/2000/svg" width="{width}" height="{height}">'
            f'<rect width="{width}" height="{height}" fill="#36c"/></svg>').encode()


def qoi(width, height):
    data = b"".join(bytes([0xFE, x % 256, y % 256, (x + y) % 256]) for y in range(height)
                    for x in range(width))
    return b"qoif" + u32(width) + u32(height) + b"\x03\x00" + data + b"\0" * 7 + b"\x01"


def video():
    return bytes.fromhex("000000186674797069736f6d0000020069736f6d6d703431") + box(b"mdat", b"0" * 32)


def movie_boxes(width, height, matrix):
    fixed = [matrix[0], matrix[1], 0, matrix[2], matrix[3], 0, 0, 0, 1 << 14]
    tkhd = box(b"tkhd", b"\0\0\0\x07" + b"\0" * 36
               + b"".join(struct.pack(">i", v) for v in fixed) + u32(width << 16)
               + u32(height << 16))
    entry = b"\0" * 6 + u16(1) + b"\0" * 16 + u16(width) + u16(height) + b"\0" * 50
    stsd = box(b"stsd", b"\0\0\0\0" + u32(1) + box(b"avc1", entry))
    mdia = box(b"mdia", box(b"minf", box(b"stbl", stsd)))
    return video() + box(b"moov", box(b"trak", tkhd + mdia))


def jpeg_with_app1(jpeg, signature, payload):
    body = signature + payload
    if not jpeg.startswith(b"\xff\xd8") or len(body) + 2 > 0xFFFF:
        return None
    return jpeg[:2] + b"\xff\xe1" + u16(len(body) + 2) + body + jpeg[2:]


XMP_HEAD = ('<x:xmpmeta xmlns:x="adobe:ns:meta/">'
            '<rdf:RDF xmlns:rdf="http://www.w3.org/1999/02/22-rdf-syntax-ns#">')
XMP_TAIL = "</rdf:RDF></x:xmpmeta>"
CAMERA = "http://ns.google.com/photos/1.0/camera/"


def container_xmp(mime, video_length, padding=None):
    pad = f' Item:Padding="{padding}"' if padding is not None else ""
    return (XMP_HEAD + f'<rdf:Description xmlns:GCamera="{CAMERA}" '
            'xmlns:Container="http://ns.google.com/photos/1.0/container/" '
            'xmlns:Item="http://ns.google.com/photos/1.0/container/item/" '
            'GCamera:MotionPhoto="1" GCamera:MotionPhotoVersion="1" '
            'GCamera:MotionPhotoPresentationTimestampUs="1000">'
            "<Container:Directory><rdf:Seq>"
            f'<rdf:li rdf:parseType="Resource"><Container:Item Item:Mime="{mime}" '
            f'Item:Semantic="Primary" Item:Length="0"{pad}/></rdf:li>'
            '<rdf:li rdf:parseType="Resource"><Container:Item Item:Mime="video/mp4" '
            f'Item:Semantic="MotionPhoto" Item:Length="{video_length}"/></rdf:li>'
            "</rdf:Seq></Container:Directory></rdf:Description>" + XMP_TAIL).encode()


def legacy_xmp(video_length):
    return (XMP_HEAD + f'<rdf:Description xmlns:GCamera="{CAMERA}" GCamera:MicroVideo="1" '
            f'GCamera:MicroVideoVersion="1" GCamera:MicroVideoOffset="{video_length}" '
            'GCamera:MicroVideoPresentationTimestampUs="5"/>' + XMP_TAIL).encode()


def seft_jpeg(records):
    data = b"\xff\xd8\xff\xd9"
    placed = []
    for kind, name, payload in records:
        content = le16(0) + le16(kind) + le32(len(name)) + name + payload
        placed.append((kind, len(data), len(content)))
        data += content
    start = len(data)
    header = b"SEFH" + le32(106) + le32(len(placed))
    for kind, offset, length in placed:
        header += le16(0) + le16(kind) + le32(start - offset) + le32(length)
    return data + header + le32(len(header)) + b"SEFT"


def apple_tiff(identifier):
    maker = (b"Apple iOS\0" + bytes.fromhex("00014d4d") + u16(1) + u16(0x0011) + u16(2)
             + u32(len(identifier) + 1) + u32(32) + u32(0) + identifier + b"\0")
    return (b"MM\0*" + u32(8) + u16(1) + u16(0x8769) + u16(4) + u32(1) + u32(26) + u32(0)
            + u16(1) + u16(0x927C) + u16(7) + u32(len(maker)) + u32(44) + u32(0) + maker)


def apple_movie(identifier, quicktime=False):
    key = b"com.apple.quicktime.content.identifier"
    keys = box(b"keys", b"\0" * 4 + u32(1) + u32(len(key) + 8) + b"mdta" + key)
    item = box(u32(1), box(b"data", u32(1) + u32(0) + identifier))
    meta = keys + box(b"ilst", item)
    if quicktime:
        meta = box(b"hdlr", b"\0" * 8 + b"mdta" + b"\0" * 14) + meta
    else:
        meta = b"\0" * 4 + meta
    return box(b"moov", box(b"meta", meta))


def decode_reply(width, height, stride, kind, profile):
    """A decoder worker's Reply (src/isolation/decode_protocol.h) describing a picture."""
    header = struct.pack("<IIII", 0x4443494C, 1, 6, 0)
    fields = struct.pack("<QI12i", width * height, 1, width, height, width, height, 0, 0,
                         width, height, stride, kind, 2835, 2835)
    return header + fields + struct.pack("<5I", profile, 4, 2, 3, 0) + b"textabdng"


def split(prefix, first, second):
    return (u16 if prefix == 2 else u32)(len(first)) + first + second


def corpora(generated):
    """Seed inputs for each target, in the layouts documented at each harness."""
    made = {path.suffix[1:].lower(): [] for path in generated}
    for path in generated:
        made[path.suffix[1:].lower()].append(path.read_bytes())

    def images(*suffixes):
        out = list(assets(*["." + s for s in suffixes]))
        for suffix in suffixes:
            out += [data for data in made.get(suffix, []) if len(data) <= SEED_LIMIT]
        return out

    jpegs = images("jpg", "jpeg")
    small_jpeg = min((data for data in jpegs if data.startswith(b"\xff\xd8")), key=len)
    pngs = images("png") + [png(1, 1), png(7, 5, 6), png(64, 48), png(33, 9, 3, 8),
                            png(12, 8, 0, 16), png(9, 9, 2, 8, 1)]
    apngs = images("apng") + [apng(16, 12)]
    webps = images("webp")
    tiffs = images("tif", "tiff") + [
        tiff(64, 48), tiff(64, 48, compression=8), tiff(31, 17, 4), tiff(64, 48, 1, 16, 1, 1),
        tiff(40, 40, rows_per_strip=8), tiff(5000, 5000, rows_per_strip=1)]
    ppms = images("ppm") + [pnm(1, 1), pnm(64, 48), pnm(640, 7)]
    xpms = images("xpm") + [xpm(4, 4), xpm(9, 3, 2)]
    heics = images("heic", "heif")
    avifs = images("avif")
    jxls = images("jxl")
    raws = images("dng")
    jp2s = images("jp2", "j2k")
    qois = images("qoi") + [qoi(1, 1), qoi(32, 16)]
    tgas = images("tga") + [tga(9, 7)]
    bmps = images("bmp") + [bmp(9, 7), bmp(9, -7)]
    svgs = [svg(64, 48)] + assets(".svg")
    svgzs = [gzip.compress(data, mtime=0) for data in svgs]
    videos = assets(".mp4", ".mov") + [video(), movie_boxes(640, 480, (0, 1 << 16, -(1 << 16), 0))]
    identifier = b"8F0A7D14-7C4E-4B07-9F62-3A1E0C9C0C11"

    motion_clip = video()
    xmp_cases = [(container_xmp("image/jpeg", len(motion_clip)), small_jpeg + motion_clip),
                 (legacy_xmp(len(motion_clip)), small_jpeg + motion_clip)]
    mpvd = u32(len(motion_clip) + 8) + b"mpvd" + motion_clip
    xmp_cases.append((container_xmp("image/heic", len(motion_clip), 8),
                      box(b"ftyp", b"heic\0\0\0\0mif1") + mpvd))
    xmp_cases.append((container_xmp("image/avif", len(motion_clip), 8),
                      box(b"ftyp", b"avif\0\0\0\0mif1") + mpvd))
    samsung = seft_jpeg([(0x0A01, b"Image_UTC_Data", b"1459694074807"),
                         (0x0A30, b"MotionPhoto_Data", motion_clip)])
    xmp_cases += [(b"", samsung), (container_xmp("image/jpeg", len(motion_clip) + 60), samsung)]

    xmp_signature = b"http://ns.adobe.com/xap/1.0/\0"
    probe_jpegs = [jpeg_with_app1(small_jpeg, xmp_signature,
                                  container_xmp("image/jpeg", len(motion_clip))),
                   jpeg_with_app1(small_jpeg, xmp_signature, legacy_xmp(len(motion_clip)))]
    probe_jpegs = [data + motion_clip for data in probe_jpegs if data] + [samsung]
    apple_jpeg = jpeg_with_app1(small_jpeg, b"Exif\0\0", apple_tiff(identifier))
    movies = [apple_movie(identifier), apple_movie(identifier, True)]

    probe_seeds = []
    for index, extension in enumerate(PROBE_EXTENSIONS):
        sources = {"png": pngs[:4], "svg": svgs[:2], "svgz": svgzs[:2], "webp": webps[:4],
                   "jpg": jpegs[:4], "tif": tiffs[:4], "bmp": bmps, "gif": images("gif")[:4],
                   "ico": images("ico")[:2], "xpm": xpms[:2], "pbm": ppms[:1], "ppm": ppms[:2],
                   "tga": tgas, "qoi": qois[:2], "jp2": jp2s[:2], "heic": heics[:2],
                   "avif": avifs[:2], "jxl": jxls[:2], "dng": raws[:2]}[extension]
        probe_seeds += [bytes([index]) + data for data in sources]

    def sized(files):
        return [bytes([width, height]) + data for data in files for width, height in
                ((63, 47), (7, 5))]

    def reader(files):
        return [bytes([flags, options]) + data for data in files
                for flags, options in ((0x00, 0), (0x41, 0), (0x30, 0), (0x83, 0))]

    return {
        "motionPhoto": [split(2, x, f) for x, f in xmp_cases],
        "appleIdentifier": [apple_tiff(identifier), u32(6) + b"Exif\0\0" + apple_tiff(identifier),
                            u32(0) + apple_tiff(identifier)],
        "livePhotoPair": [split(4, apple_jpeg, movie) for movie in movies],
        "assetProbe": [b"\0" + split(4, data, b"") for data in probe_jpegs]
        + [b"\0" + split(4, apple_jpeg, movie) for movie in movies]
        + [b"\x01" + split(4, data, b"") for data in heics[:4]]
        + [b"\x02" + split(4, data, b"") for data in avifs[:4]],
        "videoPreflight": videos,
        "containerMetadata": pngs[:6] + avifs + heics[:2] + jpegs[:8],
        "imageProbe": probe_seeds,
        "fastPng": pngs,
        # [width][height][options][row bytes]: see the harness.
        "fastPngRows": [bytes([width, height, options]) + bytes(range(1, 250, 7))
                        for width, height in ((0, 0), (16, 7), (127, 63)) for options in (0, 1, 6, 13)],
        "fastPngPreview": sized(pngs[:12]),
        "fastPnm": sized(ppms),
        "fastXpm": xpms,
        "fastTiff": sized(tiffs),
        "fastWebp": sized(webps),
        "progressiveJpeg": sized(jpegs[:12]),
        "svgz": svgzs,
        "readerQoi": reader(qois),
        "readerApng": reader(apngs),
        "readerJp2": reader(jp2s) + [bytes([0x01, 0x02]) + data for data in jp2s],
        "readerHeif": reader(heics[:8]),
        "readerJxl": reader(jxls[:8]),
        "readerAvif": reader(avifs[:8]),
        "readerRaw": reader(raws[:6]),
        # [shared memory size][pixel budget][reply]: see the harness.
        "decodeReply": [struct.pack("<II", stride * height + profile, 1 << 24)
                        + decode_reply(width, height, stride, kind, profile)
                        for width, height, stride, kind, profile in
                        ((8, 6, 32, 5, 0), (5, 3, 16, 13, 128), (7, 2, 8, 24, 0))],
    }


def seed(build, targets):
    seeds = build / "fuzz-seeds"
    subprocess.run([build / "licasa_fuzz_replay", "--seeds", seeds], check=True)
    generated = [path for path in sorted(seeds.iterdir()) if path.is_file()]
    every = corpora(generated)
    for target in targets:
        directory = build / "fuzz-corpus" / target
        directory.mkdir(parents=True, exist_ok=True)
        for index, data in enumerate(every[target]):
            (directory / f"seed-{index:03d}").write_bytes(data)


def statistics(log):
    """The last executed-input and coverage counts of one run's log.

    Read line by line: a child's peak memory starts from this process's, so loading a large log
    here would make every later target exceed libFuzzer's memory limit before it fuzzes.
    """
    executed = coverage = "?"
    with log.open("rb") as lines:
        for line in lines:
            if found := re.search(rb"stat::number_of_executed_units:\s*(\d+)", line):
                executed = found[1].decode()
            elif found := re.search(rb"cov: (\d+)", line):
                coverage = found[1].decode()
    return executed, coverage


def run(build, target, arguments):
    artifacts = build / "fuzz-artifacts"
    artifacts.mkdir(exist_ok=True)
    log = build / "fuzz-logs" / f"{target}.log"
    log.parent.mkdir(exist_ok=True)
    command = [build / f"licasa_fuzz_{target}", build / "fuzz-corpus" / target,
               f"-max_total_time={arguments.seconds}", f"-timeout={arguments.timeout}",
               f"-rss_limit_mb={arguments.rss}", f"-malloc_limit_mb={arguments.malloc}",
               f"-max_len={arguments.max_len}",
               f"-artifact_prefix={artifacts}/{target}-", "-print_final_stats=1"]
    environment = dict(os.environ)
    environment.setdefault("ASAN_OPTIONS", "allocator_may_return_null=1")
    environment.setdefault("UBSAN_OPTIONS", "print_stacktrace=1")
    with log.open("wb") as output:
        code = subprocess.run(command, stdout=output, stderr=subprocess.STDOUT,
                              env=environment, cwd=build).returncode
    return target, code, *statistics(log)


def main():
    parser = argparse.ArgumentParser(description=__doc__,
                                     formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("build", type=Path)
    parser.add_argument("--seconds", type=int, default=120, help="fuzzing time per target")
    parser.add_argument("--jobs", type=int, default=min(4, max(1, (os.cpu_count() or 2) // 2)),
                        help="targets run at once; each may use --rss of memory")
    parser.add_argument("--target", action="append", help="only these targets")
    parser.add_argument("--timeout", type=int, default=25, help="seconds per input")
    parser.add_argument("--rss", type=int, default=2560, help="memory limit per process, MiB")
    parser.add_argument("--malloc", type=int, default=4096,
                        help="largest single allocation, MiB (libpng reserves a PNG's declared "
                             "eXIf size before finding the data missing)")
    parser.add_argument("--max-len", type=int, default=SEED_LIMIT)
    arguments = parser.parse_args()
    build = arguments.build.resolve()
    built = sorted(path.name.removeprefix("licasa_fuzz_") for path in build.glob("licasa_fuzz_*")
                   if path.is_file() and os.access(path, os.X_OK) and path.suffix == ""
                   and path.name != "licasa_fuzz_replay")
    targets = arguments.target or built
    missing = [target for target in targets if target not in built]
    if missing or not targets:
        parser.error(f"not built: {', '.join(missing) or 'no fuzz targets in ' + str(build)}")
    seed(build, targets)
    failed = 0
    with concurrent.futures.ThreadPoolExecutor(arguments.jobs) as pool:
        for target, code, executed, coverage in pool.map(lambda t: run(build, t, arguments),
                                                         targets):
            failed += code != 0
            print(f"{target:20} exit {code:3}  inputs {executed:>10}  coverage {coverage:>6}",
                  flush=True)
    return 1 if failed else 0


if __name__ == "__main__":
    sys.exit(main())
