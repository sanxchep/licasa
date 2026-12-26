#include "imaging/format_support.h"

#include <QDir>
#include <QFile>
#include <QTemporaryDir>
#include <QtTest>

#include <chrono>
#include <filesystem>

class FormatNavigationTest final : public QObject {
    Q_OBJECT

  private slots:
    void browsesReadableImagesInFilenameOrder();
    void handlesLargeDirectoriesAndMissingCurrentFile();
    void keepsFiveNeighborsOnEitherSide();
    void preparesDirectoryIndexInBackground();
    void pendingIndexFollowsTheFolder();
    void pendingIndexOfAMixedFolder();
    void pendingIndexOfAVanishedPhoto();
    void listsUppercaseAndAlternativeNames();
};

void FormatNavigationTest::browsesReadableImagesInFilenameOrder()
{
    QTemporaryDir directory;
    QVERIFY(directory.isValid());
    for (const QString& name : {QStringLiteral("b photo.png"), QStringLiteral("a.jpg"),
                                QStringLiteral("C.PNG"), QStringLiteral("notes.txt")}) {
        QFile file(directory.filePath(name));
        QVERIFY(file.open(QIODevice::WriteOnly));
    }

    const Licasa::FormatSupport formats;
    const QUrl first = QUrl::fromLocalFile(directory.filePath(QStringLiteral("a.jpg")));
    const QUrl second = QUrl::fromLocalFile(directory.filePath(QStringLiteral("b photo.png")));
    const QUrl third = QUrl::fromLocalFile(directory.filePath(QStringLiteral("C.PNG")));
    QCOMPARE(formats.adjacentImage(first, 1), second);
    QCOMPARE(formats.adjacentImage(second, -1), first);
    QCOMPARE(formats.adjacentImage(third, 1), first);
    QCOMPARE(formats.adjacentImage(first, -1), third);
    const QList<QUrl> smallWindow = formats.nearbyImages(first, 5);
    QCOMPARE(smallWindow.size(), 2);
    QCOMPARE(smallWindow.at(0), second);
    QCOMPARE(smallWindow.at(1), third);
    QVERIFY(formats.adjacentImage(first, 0).isEmpty());
    QVERIFY(formats.adjacentImage(QUrl(QStringLiteral("https://example.org/a.png")), 1).isEmpty());
}

void FormatNavigationTest::handlesLargeDirectoriesAndMissingCurrentFile()
{
    QTemporaryDir directory;
    QVERIFY(directory.isValid());
    for (int index = 0; index < 250; ++index) {
        const QString name = QStringLiteral("image-%1.png").arg(index, 3, 10, QLatin1Char('0'));
        QFile file(directory.filePath(name));
        QVERIFY(file.open(QIODevice::WriteOnly));
    }

    const Licasa::FormatSupport formats;
    const auto image = [&directory](int index) {
        return QUrl::fromLocalFile(
            directory.filePath(QStringLiteral("image-%1.png").arg(index, 3, 10, QLatin1Char('0'))));
    };
    QCOMPARE(formats.adjacentImage(image(100), 1), image(101));
    QCOMPARE(formats.adjacentImage(image(100), -1), image(99));
    QCOMPARE(formats.adjacentImage(image(249), 1), image(0));
    QVERIFY(formats.adjacentImage(image(250), -1).isEmpty());
}

void FormatNavigationTest::keepsFiveNeighborsOnEitherSide()
{
    QTemporaryDir directory;
    QVERIFY(directory.isValid());
    const auto image = [&directory](int index) {
        return QUrl::fromLocalFile(
            directory.filePath(QStringLiteral("image-%1.png").arg(index, 2, 10, QLatin1Char('0'))));
    };
    for (int index = 0; index < 16; ++index) {
        QFile file(image(index).toLocalFile());
        QVERIFY(file.open(QIODevice::WriteOnly));
    }

    const Licasa::FormatSupport formats;
    const QList<QUrl> aroundSeven = formats.nearbyImages(image(7), 5);
    QCOMPARE(aroundSeven.size(), 10);
    for (int distance = 1; distance <= 5; ++distance) {
        QCOMPARE(aroundSeven.at((distance - 1) * 2), image(7 + distance));
        QCOMPARE(aroundSeven.at((distance - 1) * 2 + 1), image(7 - distance));
    }
    const QList<QUrl> movingRight = formats.nearbyImages(image(7), 5, 1);
    const QList<QUrl> movingLeft = formats.nearbyImages(image(7), 5, -1);
    for (int distance = 1; distance <= 5; ++distance) {
        QCOMPARE(movingRight.at(distance - 1), image(7 + distance));
        QCOMPARE(movingRight.at(5 + distance - 1), image(7 - distance));
        QCOMPARE(movingLeft.at(distance - 1), image(7 - distance));
        QCOMPARE(movingLeft.at(5 + distance - 1), image(7 + distance));
    }
    const QList<QUrl> aroundEight = formats.nearbyImages(image(8), 5);
    QCOMPARE(aroundEight.size(), 10);
    QVERIFY(!aroundEight.contains(image(2)));
    QVERIFY(aroundEight.contains(image(13)));
    QCOMPARE(formats.adjacentImage(image(15), 1), image(0));
}

void FormatNavigationTest::preparesDirectoryIndexInBackground()
{
    QTemporaryDir directory;
    QVERIFY(directory.isValid());
    for (int index = 0; index < 3000; ++index) {
        QFile file(
            directory.filePath(QStringLiteral("image-%1.png").arg(index, 4, 10, QLatin1Char('0'))));
        QVERIFY(file.open(QIODevice::WriteOnly));
    }
    const auto image = [&directory](int index) {
        return QUrl::fromLocalFile(
            directory.filePath(QStringLiteral("image-%1.png").arg(index, 4, 10, QLatin1Char('0'))));
    };

    Licasa::FormatSupport formats;
    QSignalSpy ready(&formats, &Licasa::FormatSupport::directoryIndexReady);
    QVERIFY(!formats.hasDirectoryIndex(image(1500)));
    QVERIFY(!formats.directoryIndexPending(QUrl(QStringLiteral("https://example.org/a.png"))));
    formats.prepareDirectoryIndex(image(1500));
    // The folder is announced as pending until the worker has delivered it, and
    // only that folder. Viewers wait for it instead of scanning it themselves.
    QVERIFY(formats.directoryIndexPending(image(1500)));
    QVERIFY(formats.directoryIndexPending(image(0)));
    QTemporaryDir otherDirectory;
    const QString other = otherDirectory.filePath(QStringLiteral("other.png"));
    QVERIFY(QFile(other).open(QIODevice::WriteOnly));
    QVERIFY(!formats.directoryIndexPending(QUrl::fromLocalFile(other)));
    QVERIFY(!formats.directoryIndexPending(QUrl(QStringLiteral("https://example.org/a.png"))));
    // A user can still navigate while the worker is building the cache.
    QCOMPARE(formats.adjacentImage(image(1500), 1), image(1501));
    QTRY_COMPARE_WITH_TIMEOUT(ready.size(), 1, 5000);
    QVERIFY(formats.hasDirectoryIndex(image(1500)));
    QVERIFY(!formats.directoryIndexPending(image(1500)));
    const QList<QUrl> nearby = formats.nearbyImages(image(1500), 2);
    QCOMPARE(nearby, (QList<QUrl>{image(1501), image(1499), image(1502), image(1498)}));
}

void FormatNavigationTest::pendingIndexFollowsTheFolder()
{
    QTemporaryDir directory;
    const QUrl image = QUrl::fromLocalFile(directory.filePath(QStringLiteral("a.png")));
    QVERIFY(QFile(image.toLocalFile()).open(QIODevice::WriteOnly));
    Licasa::FormatSupport formats;
    formats.prepareDirectoryIndex(image);
    QVERIFY(formats.directoryIndexPending(image));
    // A scan of the folder as it was is not worth waiting for.
    const std::filesystem::path folder(directory.path().toStdString());
    const auto scanned = std::filesystem::last_write_time(folder);
    std::filesystem::last_write_time(folder, scanned - std::chrono::hours(1));
    QVERIFY(!formats.directoryIndexPending(image));
    std::filesystem::last_write_time(folder, scanned);
    QVERIFY(formats.directoryIndexPending(image));
    // Neither is one whose result is already known.
    QCOMPARE(formats.adjacentImage(image, 1), QUrl());
    QVERIFY(!formats.directoryIndexPending(image));
}

// What a press waits for equals what it would have found itself, also among
// files that are no photos.
void FormatNavigationTest::pendingIndexOfAMixedFolder()
{
    QTemporaryDir directory;
    QDir folder(directory.path());
    for (int index = 0; index < 400; ++index) {
        for (const char* name : {"b%1.png", "A%1.JPG", "note%1.txt", "c%1.jpeg", "data%1"}) {
            QVERIFY(QFile(folder.filePath(QString::fromLatin1(name).arg(index)))
                        .open(QIODevice::WriteOnly));
        }
    }
    QVERIFY(folder.mkdir(QStringLiteral("folder.png")));
    QVERIFY(QFile(folder.filePath(QStringLiteral("ä.png"))).open(QIODevice::WriteOnly));
    const auto url = [&](const char* name) {
        return QUrl::fromLocalFile(folder.filePath(QString::fromUtf8(name)));
    };
    Licasa::FormatSupport background, direct;
    QSignalSpy ready(&background, &Licasa::FormatSupport::directoryIndexReady);
    background.prepareDirectoryIndex(url("b17.png"));
    QVERIFY(background.directoryIndexPending(url("b17.png")));
    QTRY_COMPARE_WITH_TIMEOUT(ready.size(), 1, 5000);
    for (const char* name : {"b17.png", "A0.JPG", "c399.jpeg", "ä.png", "note3.txt"}) {
        for (const int direction : {1, -1}) {
            QCOMPARE(background.adjacentImage(url(name), direction),
                     direct.adjacentImage(url(name), direction));
        }
    }
}

// The photo, or its folder, disappears while a press waits.
void FormatNavigationTest::pendingIndexOfAVanishedPhoto()
{
    QTemporaryDir directory;
    const QDir folder(directory.path());
    for (const char* name : {"a.png", "b.png", "c.png"}) {
        QVERIFY(QFile(folder.filePath(QString::fromLatin1(name))).open(QIODevice::WriteOnly));
    }
    const auto url = [&](const char* name) {
        return QUrl::fromLocalFile(folder.filePath(QString::fromLatin1(name)));
    };
    const std::filesystem::path path(directory.path().toStdString());
    const auto earlier = std::filesystem::last_write_time(path) - std::chrono::hours(1);
    std::filesystem::last_write_time(path, earlier);
    Licasa::FormatSupport formats;
    QSignalSpy ready(&formats, &Licasa::FormatSupport::directoryIndexReady);
    formats.prepareDirectoryIndex(url("b.png"));
    QVERIFY(formats.directoryIndexPending(url("b.png")));
    QVERIFY(QFile::remove(url("b.png").toLocalFile()));
    QVERIFY(!formats.directoryIndexPending(url("b.png")));
    QTest::qWait(50);
    QVERIFY(!formats.directoryIndexPending(url("b.png")));
    QCOMPARE(ready.size(), 0);
    QCOMPARE(formats.adjacentImage(url("a.png"), 1), url("c.png"));

    std::filesystem::last_write_time(path, earlier);
    formats.prepareDirectoryIndex(url("a.png"));
    QVERIFY(formats.directoryIndexPending(url("a.png")));
    QVERIFY(directory.remove());
    QVERIFY(!formats.directoryIndexPending(url("a.png")));
    QTest::qWait(50);
    QVERIFY(!formats.directoryIndexPending(url("a.png")));
    QCOMPARE(formats.adjacentImage(url("a.png"), 1), QUrl());
}

// Qt's own dialog compares patterns case by case, and cameras write IMG_0001.JPG.
void FormatNavigationTest::listsUppercaseAndAlternativeNames()
{
    const Licasa::FormatSupport formats;
    const QString filter = formats.nameFilters().value(0);
    const qsizetype open = filter.lastIndexOf(QLatin1Char('('));
    QVERIFY(open >= 0 && filter.endsWith(QLatin1Char(')')));
    const QStringList patterns = filter.mid(open + 1).chopped(1).split(QLatin1Char(' '));
    for (const char* pattern : {"*.png", "*.PNG", "*.jpg", "*.JPG", "*.jfif", "*.JFIF"}) {
        QVERIFY2(patterns.contains(QLatin1String(pattern)), pattern);
    }

    QTemporaryDir directory;
    const QDir folder(directory.path());
    for (const char* name : {"a.png", "b.jfif", "c.JPE", "d.png"}) {
        QVERIFY(QFile(folder.filePath(QString::fromLatin1(name))).open(QIODevice::WriteOnly));
    }
    const auto url = [&](const char* name) {
        return QUrl::fromLocalFile(folder.filePath(QString::fromLatin1(name)));
    };
    QCOMPARE(formats.adjacentImage(url("a.png"), 1), url("b.jfif"));
    QCOMPARE(formats.adjacentImage(url("b.jfif"), 1), url("c.JPE"));
}

QTEST_GUILESS_MAIN(FormatNavigationTest)
#include "tst_format_navigation.moc"
