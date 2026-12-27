#include "fuzz_support.h"

#include "imaging/image_resource_policy.h"

#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QGuiApplication>
#include <QTemporaryDir>

#include <algorithm>

#ifdef LICASA_HAVE_FAST_TIFF_PREVIEW
#include <tiffio.h>
#endif

namespace Licasa::Fuzz {
namespace {
QTemporaryDir& scratch()
{
    static QTemporaryDir directory(QDir::tempPath() + QStringLiteral("/licasa-fuzz-XXXXXX"));
    LICASA_FUZZ_CHECK(directory.isValid());
    return directory;
}

void fatalMessagesOnly(QtMsgType type, const QMessageLogContext&, const QString& message)
{
    if (type == QtFatalMsg) {
        std::fprintf(stderr, "Qt fatal: %s\n", qPrintable(message));
        std::abort();
    }
}
} // namespace

void ensureApplication()
{
    static const auto* application = [] {
        const QByteArray root = scratch().path().toLocal8Bit();
        qputenv("QT_QPA_PLATFORM", "offscreen");
        qputenv("XDG_CONFIG_HOME", root + "/config");
        qputenv("XDG_CACHE_HOME", root + "/cache");
        qputenv("XDG_DATA_HOME", root + "/data");
        ImageResourcePolicy::initializeDecoderEnvironment();
        qInstallMessageHandler(fatalMessagesOnly);
#ifdef LICASA_HAVE_FAST_TIFF_PREVIEW
        // libtiff prints every malformed tag to stderr, which grows a run's log to gigabytes.
        TIFFSetErrorHandler(nullptr);
        TIFFSetWarningHandler(nullptr);
#endif
        static int argc = 1;
        static char name[] = "licasa-fuzz";
        static char* argv[] = {name, nullptr};
        auto* created = new QGuiApplication(argc, argv);
        QCoreApplication::setOrganizationName(QStringLiteral("LicasaFuzz"));
        QCoreApplication::setApplicationName(QStringLiteral("LicasaFuzz"));
        QCoreApplication::addLibraryPath(QStringLiteral(LICASA_FUZZ_PLUGIN_DIR));
        return created;
    }();
    Q_UNUSED(application);
}

QByteArray bytesOf(const std::uint8_t* data, std::size_t size)
{
    return QByteArray(reinterpret_cast<const char*>(data), qsizetype(size));
}

QString workFile(const QString& name, const QByteArray& bytes)
{
    const QString path = scratch().filePath(name);
    QFile file(path);
    LICASA_FUZZ_CHECK(file.open(QIODevice::WriteOnly | QIODevice::Truncate));
    LICASA_FUZZ_CHECK(file.write(bytes) == bytes.size());
    return path;
}

void removeWorkFile(const QString& name) { QFile::remove(scratch().filePath(name)); }

Split splitPrefixed(const QByteArray& input, int prefix)
{
    if (input.size() < prefix) {
        return {};
    }
    quint64 length = 0;
    for (int index = 0; index < prefix; ++index) {
        length = (length << 8) | uchar(input[index]);
    }
    const QByteArray body = input.mid(prefix);
    const qsizetype first = qsizetype(std::min<quint64>(length, quint64(body.size())));
    return {body.left(first), body.mid(first)};
}

} // namespace Licasa::Fuzz
