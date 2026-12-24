#include "io/atomic_file_copy.h"
#include "io/checked_save_file.h"
#if defined(Q_OS_UNIX)
#include "file_size_limit.h"

#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>
#endif

#include <QDir>
#include <QTemporaryDir>
#include <QTest>

#include <atomic>
#include <chrono>
#include <future>
#include <limits>

using namespace Licasa;

namespace {
bool writeBytes(const QString& path, const QByteArray& bytes)
{
    QFile file(path);
    return file.open(QIODevice::WriteOnly) && file.write(bytes) == bytes.size();
}

QByteArray readBytes(const QString& path)
{
    QFile file(path);
    return file.open(QIODevice::ReadOnly) ? file.readAll() : QByteArray{};
}

// Deterministically change the source after its last read, before commit. This
// exercises the final identity check without a timing-dependent writer thread.
class MutatingFile final : public QFile {
  public:
    using QFile::QFile;

  protected:
    qint64 readData(char* data, qint64 size) override
    {
        const qint64 result = QFile::readData(data, size);
        QFile writer(fileName());
        if (writer.open(QIODevice::Append)) {
            writer.write("changed");
            writer.close();
        }
        return result;
    }
};
} // namespace

class AtomicFileCopyTest final : public QObject {
    Q_OBJECT

  private slots:
    void boundedRangeCopyReplacesDestination()
    {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        QByteArray payload(800003, Qt::Uninitialized);
        for (qsizetype i = 0; i < payload.size(); ++i) {
            payload[i] = char(i % 251);
        }
        const QString sourcePath = dir.filePath("source");
        const QString destination = dir.filePath("copy");
        const QByteArray original = "prefix" + payload + "trailer";
        QVERIFY(writeBytes(sourcePath, original));
        QVERIFY(writeBytes(destination, "old destination"));
        QFile source(sourcePath);
        QVERIFY(source.open(QIODevice::ReadOnly | QIODevice::Unbuffered));
        const auto identity = externalFileIdentity(source);
        QVERIFY(identity);
        const QString error =
            copyFileRangeAtomically(source, *identity, {6, quint64(payload.size())}, destination);
        QVERIFY2(error.isEmpty(), qPrintable(error));
        QCOMPARE(readBytes(destination), payload);
        QCOMPARE(readBytes(sourcePath), original);
    }

    void shortWritePreservesDestination_data()
    {
        QTest::addColumn<int>("size");
        QTest::newRow("buffered") << 4000;
        QTest::newRow("direct") << 800000;
    }

    void shortWritePreservesDestination()
    {
#if defined(Q_OS_UNIX)
        QFETCH(int, size);
        QTemporaryDir dir;
        const QString sourcePath = dir.filePath("source");
        const QString destination = dir.filePath("copy");
        QVERIFY(writeBytes(sourcePath, QByteArray(size, 's')));
        QVERIFY(writeBytes(destination, "old destination"));
        QFile source(sourcePath);
        QVERIFY(source.open(QIODevice::ReadOnly | QIODevice::Unbuffered));
        const auto identity = externalFileIdentity(source);
        QVERIFY(identity);
        QString error;
        {
            const FileSizeLimit limit(100);
            QVERIFY(limit.active());
            error = copyFileRangeAtomically(source, *identity, {0, quint64(size)}, destination);
        }
        QVERIFY2(!error.isEmpty(), "A truncated copy was reported as complete");
        QCOMPARE(readBytes(destination), QByteArray("old destination"));
        QCOMPARE(QDir(dir.path()).entryList(QDir::Files | QDir::Hidden),
                 QStringList({"copy", "source"}));
#else
        QSKIP("Needs a POSIX file size limit.");
#endif
    }

    // A save dialog can hand over any name. Looking whether it is the source
    // must not wait for someone to open the other end of a pipe.
    void pipeDestinationDoesNotBlock()
    {
#if defined(Q_OS_UNIX)
        QTemporaryDir dir;
        const QString sourcePath = dir.filePath("source");
        const QString destination = dir.filePath("pipe");
        QVERIFY(writeBytes(sourcePath, "payload"));
        const QByteArray pipe = QFile::encodeName(destination);
        QCOMPARE(::mkfifo(pipe.constData(), 0600), 0);
        const auto identity = externalFileIdentityAtPath(sourcePath);
        QVERIFY(identity);
        auto check = std::async(std::launch::async, [&] {
            return destinationAliasesSource(destination, sourcePath, *identity);
        });
        const bool answered = check.wait_for(std::chrono::seconds(5)) == std::future_status::ready;
        if (!answered) {
            // Let the waiting open() return, so that the test fails instead of hanging.
            const int writer = ::open(pipe.constData(), O_WRONLY | O_NONBLOCK);
            if (writer >= 0) {
                ::close(writer);
            }
        }
        QVERIFY2(answered, "Looking at a pipe waited for a writer");
        QVERIFY(!check.get());
#else
        QSKIP("Needs POSIX pipes.");
#endif
    }

    void progressCoversTheWholeRange()
    {
        QTemporaryDir dir;
        const QString sourcePath = dir.filePath("source");
        QVERIFY(writeBytes(sourcePath, QByteArray(600000, 's')));
        QFile source(sourcePath);
        QVERIFY(source.open(QIODevice::ReadOnly | QIODevice::Unbuffered));
        const auto identity = externalFileIdentity(source);
        QVERIFY(identity);
        QList<quint64> copied;
        const CopyControl control{nullptr, [&copied](quint64 done, quint64 total) {
                                      QCOMPARE(total, quint64(600000));
                                      copied.append(done);
                                  }};
        const QString error =
            copyFileRangeAtomically(source, *identity, {0, 600000}, dir.filePath("copy"), control);
        QVERIFY2(error.isEmpty(), qPrintable(error));
        QCOMPARE(copied, QList<quint64>({262144, 524288, 600000}));
    }

    void cancelledCopyPreservesDestination_data()
    {
        QTest::addColumn<bool>("midway");
        QTest::newRow("before-start") << false;
        QTest::newRow("midway") << true;
    }

    void cancelledCopyPreservesDestination()
    {
        QFETCH(bool, midway);
        QTemporaryDir dir;
        const QString sourcePath = dir.filePath("source");
        const QString destination = dir.filePath("copy");
        QVERIFY(writeBytes(sourcePath, QByteArray(800000, 's')));
        QVERIFY(writeBytes(destination, "old destination"));
        QFile source(sourcePath);
        QVERIFY(source.open(QIODevice::ReadOnly | QIODevice::Unbuffered));
        const auto identity = externalFileIdentity(source);
        QVERIFY(identity);
        std::atomic_bool cancelled{!midway};
        int chunks = 0;
        const CopyControl control{&cancelled, [&](quint64, quint64) {
                                      ++chunks;
                                      cancelled = true;
                                  }};
        QCOMPARE(copyFileRangeAtomically(source, *identity, {0, 800000}, destination, control),
                 QStringLiteral("The export was cancelled."));
        QCOMPARE(chunks, midway ? 1 : 0);
        QCOMPARE(readBytes(destination), QByteArray("old destination"));
        QCOMPARE(QDir(dir.path()).entryList(QDir::Files | QDir::Hidden),
                 QStringList({"copy", "source"}));
    }

    // An encoder that is cancelled mid-write must not leave its partial file behind.
    void cancelledWritesNeverReplaceTheDestination()
    {
        QTemporaryDir dir;
        const QString destination = dir.filePath("copy");
        QVERIFY(writeBytes(destination, "old destination"));
        std::atomic_bool cancelled{false};
        CheckedSaveFile output(destination);
        output.setCancellation(&cancelled);
        QVERIFY(output.open(QIODevice::WriteOnly));
        QCOMPARE(output.write("part"), qint64(4));
        cancelled = true;
        QCOMPARE(output.write("rest"), qint64(-1));
        QVERIFY(output.failed());
        QVERIFY(!output.commitChecked());
        QCOMPARE(readBytes(destination), QByteArray("old destination"));
        QCOMPARE(QDir(dir.path()).entryList(QDir::Files | QDir::Hidden), QStringList("copy"));
    }

    void destinationFailureNamesTheCause_data()
    {
        QTest::addColumn<QString>("problem");
        QTest::addColumn<QString>("expected");
        const QString permission = QStringLiteral(
            "You do not have permission to save there. Choose another folder or file name.");
        QTest::newRow("folder-in-the-way")
            << "folder" << "A folder already has that name. Choose another file name.";
        QTest::newRow("folder-gone") << "missing" << "The destination folder no longer exists.";
        QTest::newRow("long-name") << "long" << "That file name is too long. Choose a shorter one.";
        QTest::newRow("locked-folder") << "locked-folder" << permission;
        QTest::newRow("locked-file") << "locked-file" << permission;
    }

    void destinationFailureNamesTheCause()
    {
        QFETCH(QString, problem);
        QFETCH(QString, expected);
#if defined(Q_OS_UNIX)
        if (problem.startsWith("locked") && ::geteuid() == 0) {
            QSKIP("Permissions do not limit root.");
        }
#endif
        QTemporaryDir dir;
        const QString sourcePath = dir.filePath("source");
        QVERIFY(writeBytes(sourcePath, "source"));
        QVERIFY(QDir(dir.path()).mkpath("locked"));
        QString destination = dir.filePath("copy");
        if (problem == "folder") {
            destination = dir.filePath("locked");
        } else if (problem == "missing") {
            destination = dir.filePath("gone/copy");
        } else if (problem == "long") {
            destination = dir.filePath(QString(300, 'a'));
        } else if (problem == "locked-folder") {
            destination = dir.filePath("locked/copy");
            QVERIFY(
                QFile::setPermissions(dir.filePath("locked"), QFile::ReadOwner | QFile::ExeOwner));
        } else {
            QVERIFY(writeBytes(destination, "keep"));
            QVERIFY(QFile::setPermissions(destination, QFile::ReadOwner));
        }
        QFile source(sourcePath);
        QVERIFY(source.open(QIODevice::ReadOnly | QIODevice::Unbuffered));
        const auto identity = externalFileIdentity(source);
        QVERIFY(identity);
        const QString error = copyFileRangeAtomically(source, *identity, {0, 6}, destination);
        QVERIFY(QFile::setPermissions(dir.filePath("locked"),
                                      QFile::ReadOwner | QFile::WriteOwner | QFile::ExeOwner));
        QCOMPARE(error, expected);
        QCOMPARE(readBytes(sourcePath), QByteArray("source"));
    }

    void invalidRangePreservesDestination_data()
    {
        QTest::addColumn<quint64>("offset");
        QTest::addColumn<quint64>("length");
        QTest::newRow("past-end") << quint64(7) << quint64(1);
        QTest::newRow("too-long") << quint64(2) << quint64(5);
        QTest::newRow("overflow") << quint64(1) << std::numeric_limits<quint64>::max();
    }

    void invalidRangePreservesDestination()
    {
        QFETCH(quint64, offset);
        QFETCH(quint64, length);
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        const QString sourcePath = dir.filePath("source");
        const QString destination = dir.filePath("copy");
        QVERIFY(writeBytes(sourcePath, "source"));
        QVERIFY(writeBytes(destination, "keep"));
        QFile source(sourcePath);
        QVERIFY(source.open(QIODevice::ReadOnly | QIODevice::Unbuffered));
        const auto identity = externalFileIdentity(source);
        QVERIFY(identity);
        QVERIFY(
            !copyFileRangeAtomically(source, *identity, {offset, length}, destination).isEmpty());
        QCOMPARE(readBytes(destination), QByteArray("keep"));
    }

    void linkedDestinationIsRejected_data()
    {
        QTest::addColumn<bool>("hardLink");
        QTest::newRow("symlink") << false;
        QTest::newRow("hard-link") << true;
    }

    void linkedDestinationIsRejected()
    {
        QFETCH(bool, hardLink);
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        const QString sourcePath = dir.filePath("source");
        const QString destination = dir.filePath("alias");
        QVERIFY(writeBytes(sourcePath, "source"));
        if (hardLink) {
            QCOMPARE(::link(QFile::encodeName(sourcePath).constData(),
                            QFile::encodeName(destination).constData()),
                     0);
        } else {
            QVERIFY(QFile::link(sourcePath, destination));
        }
        QFile source(sourcePath);
        QVERIFY(source.open(QIODevice::ReadOnly | QIODevice::Unbuffered));
        const auto identity = externalFileIdentity(source);
        QVERIFY(identity);
        QVERIFY(!copyFileRangeAtomically(source, *identity, {0, 6}, destination).isEmpty());
        QCOMPARE(readBytes(sourcePath), QByteArray("source"));
        QCOMPARE(readBytes(destination), QByteArray("source"));
    }

    void sourceChangeAfterLastReadCancelsCommit()
    {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        const QString sourcePath = dir.filePath("source");
        const QString destination = dir.filePath("copy");
        QVERIFY(writeBytes(sourcePath, "source"));
        QVERIFY(writeBytes(destination, "keep"));
        MutatingFile source(sourcePath);
        QVERIFY(source.open(QIODevice::ReadOnly | QIODevice::Unbuffered));
        const auto identity = externalFileIdentity(source);
        QVERIFY(identity);
        QVERIFY(!copyFileRangeAtomically(source, *identity, {0, 6}, destination).isEmpty());
        QCOMPARE(readBytes(destination), QByteArray("keep"));
        QCOMPARE(readBytes(sourcePath), QByteArray("sourcechanged"));
        QCOMPARE(QDir(dir.path()).entryList(QDir::Files | QDir::Hidden).size(), 2);
    }

    void changedIdentityIsRejectedBeforeCopy()
    {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        const QString sourcePath = dir.filePath("source");
        const QString destination = dir.filePath("copy");
        QVERIFY(writeBytes(sourcePath, "source"));
        QFile source(sourcePath);
        QVERIFY(source.open(QIODevice::ReadOnly | QIODevice::Unbuffered));
        const auto identity = externalFileIdentity(source);
        QVERIFY(identity);
        QVERIFY(writeBytes(sourcePath, "replacement"));
        QVERIFY(!copyFileRangeAtomically(source, *identity, {0, 6}, destination).isEmpty());
        QVERIFY(!QFile::exists(destination));
    }

    void destinationFailurePreservesSource()
    {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        const QString sourcePath = dir.filePath("source");
        QVERIFY(writeBytes(sourcePath, "source"));
        QFile source(sourcePath);
        QVERIFY(source.open(QIODevice::ReadOnly | QIODevice::Unbuffered));
        const auto identity = externalFileIdentity(source);
        QVERIFY(identity);
        QVERIFY(!copyFileRangeAtomically(source, *identity, {0, 6}, dir.path()).isEmpty());
        QCOMPARE(readBytes(sourcePath), QByteArray("source"));
    }
};

QTEST_GUILESS_MAIN(AtomicFileCopyTest)
#include "tst_atomic_file_copy.moc"
