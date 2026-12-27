#include "app/application_lifecycle.h"
#include "platform/application_identity.h"

#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QScopeGuard>
#include <QTemporaryDir>
#include <QtTest>

class ApplicationLifecycleTests final : public QObject {
    Q_OBJECT

  private slots:
    void visibleWindowAlwaysKeepsTheProcess()
    {
        for (const bool background : {false, true}) {
            for (const bool superseded : {false, true}) {
                QVERIFY(!Licasa::hiddenInstanceShouldExit(1, background, superseded));
                QVERIFY(!Licasa::hiddenInstanceShouldExit(2, background, superseded));
            }
        }
    }

    // There is no idle deadline: an enabled background copy of the current revision stays.
    void hiddenProcessStaysOnlyWhileEnabledAndCurrent()
    {
        QVERIFY(!Licasa::hiddenInstanceShouldExit(0, true, false));
        QVERIFY(Licasa::hiddenInstanceShouldExit(0, false, false));
        QVERIFY(Licasa::hiddenInstanceShouldExit(0, true, true));
        QVERIFY(Licasa::hiddenInstanceShouldExit(0, false, true));
    }

    void snapRevisionFollowsTheCurrentLink()
    {
        QTemporaryDir root;
        QVERIFY(root.isValid());
        const QDir snap(root.path());
        QVERIFY(snap.mkpath(QStringLiteral("7")));
        QVERIFY(snap.mkpath(QStringLiteral("x2")));
        const QString running = snap.filePath(QStringLiteral("7"));
        const QString current = snap.filePath(QStringLiteral("current"));
        QVERIFY(!Licasa::snapRevisionIsCurrent(running));   // No link: the snap was removed.
        QVERIFY(QFile::link(QStringLiteral("7"), current)); // Relative, as snapd writes it.
        QVERIFY(Licasa::snapRevisionIsCurrent(running));
        QVERIFY(QFile::remove(current));
        QVERIFY(QFile::link(QStringLiteral("x2"), current));
        QVERIFY(!Licasa::snapRevisionIsCurrent(running));
    }

    void onlyMountedRevisionsOfThisSnapCountAsInstalled()
    {
        QTemporaryDir root;
        QVERIFY(root.isValid());
        const QDir snap(root.path());
        for (const auto& revision : {QStringLiteral("7"), QStringLiteral("x2")}) {
            QVERIFY(snap.mkpath(revision + QStringLiteral("/meta")));
            QFile manifest(snap.filePath(revision + QStringLiteral("/meta/snap.yaml")));
            QVERIFY(manifest.open(QIODevice::WriteOnly));
        }
        QVERIFY(QFile::link(QStringLiteral("x2"), snap.filePath(QStringLiteral("current"))));
        const QString running = snap.filePath(QStringLiteral("7"));
        QVERIFY(Licasa::snapRevisionInstalled(running, QStringLiteral("7")));
        QVERIFY(Licasa::snapRevisionInstalled(running, QStringLiteral("x2")));
        QVERIFY(!Licasa::snapRevisionInstalled(running, QStringLiteral("8")));
        QVERIFY(!Licasa::snapRevisionInstalled({}, QStringLiteral("7")));
        // A revision is a number, or x and a number; anything else is not looked up.
        for (const char* name : {"", "x", "current", "7/", "../x2", "x-2"}) {
            QVERIFY2(!Licasa::snapRevisionInstalled(running, QString::fromLatin1(name)), name);
        }
    }

    void onlyTheSnapRunningThisExecutableCounts()
    {
        const bool hadSnap = qEnvironmentVariableIsSet("SNAP");
        const QByteArray savedSnap = qgetenv("SNAP");
        const auto restore = qScopeGuard([&] {
            if (hadSnap) {
                qputenv("SNAP", savedSnap);
            } else {
                qunsetenv("SNAP");
            }
        });
        const QString directory = QFileInfo(QCoreApplication::applicationFilePath()).absolutePath();
        qunsetenv("SNAP");
        QVERIFY(Licasa::runningSnapDirectory().isEmpty());
        qputenv("SNAP", QFile::encodeName(directory + QLatin1Char('/')));
        QCOMPARE(Licasa::runningSnapDirectory(), directory);
        // Variables inherited from another snap, such as an editor's terminal.
        for (const auto& other :
             {QStringLiteral("/snap/code/123"), directory + QStringLiteral("-other"),
              QStringLiteral("relative"), QString()}) {
            qputenv("SNAP", QFile::encodeName(other));
            QVERIFY2(Licasa::runningSnapDirectory().isEmpty(), qPrintable(other));
        }
    }
};

QTEST_GUILESS_MAIN(ApplicationLifecycleTests)
#include "tst_application_lifecycle.moc"
