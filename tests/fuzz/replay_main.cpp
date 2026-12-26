#include "fuzz_seeds.h"
#include "fuzz_targets.h"

#include <QByteArray>
#include <QDir>
#include <QFile>
#include <QFileInfo>

#include <cstdio>
#include <cstdlib>
#include <utility>

// Runs saved inputs through the harnesses without libFuzzer, so inputs that once found a fault
// stay covered in every build.
// usage: licasa_fuzz_replay [--target NAME] PATH...
//        licasa_fuzz_replay --seeds DIRECTORY
//   With --target, each PATH is an input file or a directory of them. Without it, each PATH is a
//   regression root whose subdirectories are named after targets. --seeds writes sample images
//   for tools/run_fuzzers.py.
namespace {
using Target = int (*)(const std::uint8_t*, std::size_t);

#define LICASA_REPLAY(name)                                                                        \
    {                                                                                              \
        #name, &Licasa::Fuzz::name                                                                 \
    }
// A build without the reader keeps the name, so its saved inputs are skipped, not rejected.
#define LICASA_REPLAY_ABSENT(name)                                                                 \
    {                                                                                              \
        #name, nullptr                                                                             \
    }
const std::pair<const char*, Target> targets[] = {
    LICASA_REPLAY(motionPhoto),       LICASA_REPLAY(appleIdentifier), LICASA_REPLAY(livePhotoPair),
    LICASA_REPLAY(assetProbe),
#ifdef LICASA_FUZZ_HAVE_VIDEO
    LICASA_REPLAY(videoPreflight),
#else
    LICASA_REPLAY_ABSENT(videoPreflight),
#endif
    LICASA_REPLAY(containerMetadata), LICASA_REPLAY(imageProbe),
#ifdef LICASA_HAVE_FAST_PNG_DECODE
    LICASA_REPLAY(fastPng),           LICASA_REPLAY(fastPngRows),     LICASA_REPLAY(svgz),
#else
    LICASA_REPLAY_ABSENT(fastPng),    LICASA_REPLAY_ABSENT(fastPngRows),
    LICASA_REPLAY_ABSENT(svgz),
#endif
#ifdef LICASA_HAVE_FAST_PNG_PREVIEW
    LICASA_REPLAY(fastPngPreview),
#else
    LICASA_REPLAY_ABSENT(fastPngPreview),
#endif
    LICASA_REPLAY(fastPnm),           LICASA_REPLAY(fastXpm),
#ifdef LICASA_HAVE_FAST_TIFF_PREVIEW
    LICASA_REPLAY(fastTiff),
#else
    LICASA_REPLAY_ABSENT(fastTiff),
#endif
#ifdef LICASA_HAVE_FAST_WEBP_PREVIEW
    LICASA_REPLAY(fastWebp),
#else
    LICASA_REPLAY_ABSENT(fastWebp),
#endif
#ifdef LICASA_EARLY_PROGRESSIVE_JPEG
    LICASA_REPLAY(progressiveJpeg),
#else
    LICASA_REPLAY_ABSENT(progressiveJpeg),
#endif
    LICASA_REPLAY(readerQoi),         LICASA_REPLAY(readerApng),      LICASA_REPLAY(readerJp2),
    LICASA_REPLAY(readerHeif),        LICASA_REPLAY(readerJxl),       LICASA_REPLAY(readerAvif),
    LICASA_REPLAY(readerRaw),         LICASA_REPLAY(decodeReply),
};

const std::pair<const char*, Target>* find(const QString& name)
{
    for (const auto& entry : targets) {
        if (name == QLatin1String(entry.first)) {
            return &entry;
        }
    }
    return nullptr;
}

bool run(Target target, const QString& path, int& inputs)
{
    const QFileInfo info(path);
    if (info.isDir()) {
        for (const QFileInfo& entry :
             QDir(path).entryInfoList(QDir::Files | QDir::NoDotAndDotDot, QDir::Name)) {
            if (!run(target, entry.filePath(), inputs)) {
                return false;
            }
        }
        return true;
    }
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly)) {
        std::fprintf(stderr, "Cannot read %s\n", qPrintable(path));
        return false;
    }
    const QByteArray bytes = file.readAll();
    std::fprintf(stderr, "Replaying %s\n", qPrintable(path));
    target(reinterpret_cast<const std::uint8_t*>(bytes.constData()), std::size_t(bytes.size()));
    ++inputs;
    return true;
}
} // namespace

int main(int argc, char** argv)
{
    if (argc < 2) {
        std::fprintf(stderr, "usage: %s [--target NAME] PATH...\n", argv[0]);
        return EXIT_FAILURE;
    }
    int inputs = 0;
    if (QByteArray(argv[1]) == "--seeds") {
        return argc == 3 && Licasa::Fuzz::writeSeedImages(QString::fromLocal8Bit(argv[2]))
                   ? EXIT_SUCCESS
                   : EXIT_FAILURE;
    }
    if (QByteArray(argv[1]) == "--target") {
        const auto* entry = argc > 2 ? find(QString::fromLocal8Bit(argv[2])) : nullptr;
        if (!entry || !entry->second) {
            std::fprintf(stderr, "Unknown target\n");
            return EXIT_FAILURE;
        }
        for (int index = 3; index < argc; ++index) {
            if (!run(entry->second, QString::fromLocal8Bit(argv[index]), inputs)) {
                return EXIT_FAILURE;
            }
        }
    } else {
        // Every harness at least starts in every build.
        const std::uint8_t zeros[64] = {};
        for (const auto& [label, target] : targets) {
            for (const std::size_t size : {std::size_t(0), std::size_t(1), sizeof(zeros)}) {
                if (target) {
                    target(zeros, size);
                }
            }
        }
        for (int index = 1; index < argc; ++index) {
            const QDir root(QString::fromLocal8Bit(argv[index]));
            const auto entries = root.entryInfoList(QDir::Dirs | QDir::NoDotAndDotDot, QDir::Name);
            for (const QFileInfo& directory : entries) {
                const auto* entry = find(directory.fileName());
                if (!entry) {
                    std::fprintf(stderr, "Unknown target: %s\n", qPrintable(directory.fileName()));
                    return EXIT_FAILURE;
                }
                if (!entry->second) {
                    std::fprintf(stderr, "Not in this build: %s\n", entry->first);
                    continue;
                }
                if (!run(entry->second, directory.filePath(), inputs)) {
                    return EXIT_FAILURE;
                }
            }
        }
    }
    std::fprintf(stderr, "Replayed %d saved inputs\n", inputs);
    return EXIT_SUCCESS;
}
