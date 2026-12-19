#include "app/application_settings.h"
#include "imaging/image_resource_policy.h"
#include "imaging/nearby_preview_cache.h"
#include "png_preview_fixture.h"

#include <QElapsedTimer>
#include <QSemaphore>
#include <QSettings>
#include <QTemporaryDir>
#include <QTest>
#include <QThreadPool>

#include <atomic>
#include <memory>

using Licasa::NearbyPreviewCache;

// Whether a selected photo waits for a neighbour's unfinished read of its file.
class NearbyPngWaitTest final : public QObject {
    Q_OBJECT

    QTemporaryDir settings_, images_;
    QString path_;
    std::unique_ptr<Licasa::ViewerPreferences> preferences_;
    std::unique_ptr<Licasa::ImageResourcePolicy> policy_;

    struct Worker {
        std::shared_ptr<NearbyPreviewCache> cache = std::make_shared<NearbyPreviewCache>();
        QThreadPool pool;
        ~Worker()
        {
            cache->clear();
            pool.waitForDone();
        }
    };

    std::unique_ptr<Worker> started(int progress)
    {
        auto worker = std::make_unique<Worker>();
        worker->pool.setMaxThreadCount(1);
        NearbyPreviewCache* cache = worker->cache.get();
        if (!cache->setWindow({QUrl::fromLocalFile(path_)}, QSize(1000, 1000), 1024)) {
            return {};
        }
        QThreadPool* pool = &worker->pool;
        pool->start([cache, pool, this] { cache->run(*policy_, *pool); });
        QElapsedTimer timer;
        timer.start();
        while (cache->activePngProgress() < progress && timer.elapsed() < 10000 &&
               cache->count() == 0) {
            QTest::qSleep(0);
        }
        return cache->activePngProgress() >= progress ? std::move(worker) : nullptr;
    }

  private slots:
    void initTestCase()
    {
        QSettings::setDefaultFormat(QSettings::IniFormat);
        QSettings::setPath(QSettings::IniFormat, QSettings::UserScope, settings_.path());
        preferences_ = std::make_unique<Licasa::ViewerPreferences>();
        preferences_->setMaximumImageMegapixels(70);
        policy_ = std::make_unique<Licasa::ImageResourcePolicy>(*preferences_);
        path_ = images_.filePath("large.png");
        QVERIFY(LicasaTest::writePlainLargePng(path_, false, 8000));
    }

    void rule_data()
    {
        QTest::addColumn<int>("progress");
        QTest::addColumn<int>("waited");
        QTest::addColumn<int>("stalled");
        QTest::addColumn<int>("ownWork");
        QTest::addColumn<bool>("canStart");
        QTest::addColumn<bool>("wait");
        const auto row = [](const char* tag, int progress, int waited, int stalled, int own,
                            bool canStart, bool wait) {
            QTest::newRow(tag) << progress << waited << stalled << own << canStart << wait;
        };
        row("unknown", -1, 0, 0, 650, true, true);
        row("unknown-near-limit", -1, 699, 699, 650, true, true);
        row("unknown-at-limit", -1, 700, 700, 650, true, false);
        row("just-begun", 0, 0, 0, 650, true, false);
        row("own-read-still-sooner", 349, 10, 0, 650, true, false);
        row("equally-soon", 350, 10, 0, 650, true, true);
        row("nearly-done", 950, 10, 0, 650, true, true);
        row("gate-busy-just-begun", 0, 0, 0, 650, false, true);
        row("gate-busy-past-the-old-limit", 200, 5000, 0, 650, false, true);
        row("slow-own-reader-waits", 0, 0, 0, 1000, true, true);
        row("slow-own-reader-past-the-old-limit", 500, 5000, 0, 1000, true, true);
        row("short-stall", 500, 400, 149, 1000, true, true);
        row("stalled", 500, 400, 150, 1000, true, false);
        row("stalled-with-busy-gate", 500, 400, 150, 650, false, false);
    }

    void rule()
    {
        QFETCH(int, progress);
        QFETCH(int, waited);
        QFETCH(int, stalled);
        QFETCH(int, ownWork);
        QFETCH(bool, canStart);
        QFETCH(bool, wait);
        QCOMPARE(NearbyPreviewCache::worthWaiting({progress, waited, stalled, ownWork, canStart}),
                 wait);
    }

    void earlyReadIsStoppedForAQuickerOne()
    {
        auto worker = started(0);
        QVERIFY(worker);
        const int begun = worker->cache->activePngProgress();
        if (begun > 300) {
            QSKIP("The reader was too quick to be caught near its start.");
        }
        worker->cache->waitForActivePng(path_, nullptr, 650, [] { return true; });
        worker->pool.waitForDone();
        QVERIFY(worker->cache->lookup(path_).isNull());
        QCOMPARE(worker->cache->activePngProgress(), -1);
    }

    void lateReadIsWaitedFor()
    {
        auto worker = started(450);
        QVERIFY(worker);
        worker->cache->waitForActivePng(path_, nullptr, 650, [] { return true; });
        QVERIFY(!worker->cache->lookup(path_).isNull());
    }

    void busyGateKeepsAnEarlyRead()
    {
        auto worker = started(0);
        QVERIFY(worker);
        worker->cache->waitForActivePng(path_, nullptr, 650, [] { return false; });
        QVERIFY(!worker->cache->lookup(path_).isNull());
    }

    void slowOwnReaderWaitsForAnEarlyRead()
    {
        auto worker = started(0);
        QVERIFY(worker);
        worker->cache->waitForActivePng(path_, nullptr, 1000, [] { return true; });
        QVERIFY(!worker->cache->lookup(path_).isNull());
    }

    void gateThatFreesUpEndsTheWait()
    {
        auto worker = started(0);
        QVERIFY(worker);
        if (worker->cache->activePngProgress() > 200) {
            QSKIP("The reader was too quick to be caught near its start.");
        }
        int asked = 0;
        worker->cache->waitForActivePng(path_, nullptr, 900, [&asked] { return ++asked > 2; });
        QVERIFY(asked > 2);
        worker->pool.waitForDone();
        // Either outcome is right for this timing; neither may hang or crash.
        QCOMPARE(worker->cache->activePngProgress(), -1);
    }

    void otherFilesAndCancelledPhotosDoNotWait()
    {
        auto worker = started(0);
        QVERIFY(worker);
        QElapsedTimer timer;
        timer.start();
        worker->cache->waitForActivePng(images_.filePath("other.png"), nullptr, 1000,
                                        [] { return false; });
        std::atomic_bool cancelled{true};
        worker->cache->waitForActivePng(path_, &cancelled, 1000, [] { return false; });
        QVERIFY2(timer.elapsed() < 50, qPrintable(QString::number(timer.elapsed())));
        QVERIFY(worker->cache->activePngProgress() >= 0 || worker->cache->count() > 0);
    }

    // Inspecting a file can take long on slow storage. The interface thread
    // must still be able to move, count and clear the cache meanwhile.
    void slowFileInspectionDoesNotHoldTheCache_data()
    {
        QTest::addColumn<int>("action");
        QTest::addColumn<bool>("delivered");
        QTest::newRow("count") << 0 << true;
        QTest::newRow("cancel-heavy-codec") << 1 << true;
        QTest::newRow("same-window-again") << 2 << true;
        QTest::newRow("window-without-it") << 3 << false;
        QTest::newRow("cleared") << 4 << false;
        QTest::newRow("cleared-and-prepared-again") << 5 << false;
        QTest::newRow("file-changed") << 6 << false;
    }

    void slowFileInspectionDoesNotHoldTheCache()
    {
        QFETCH(int, action);
        QFETCH(bool, delivered);
        const QString path = images_.filePath("small.png");
        QImage photo(400, 300, QImage::Format_RGB32);
        photo.fill(QColor(10, 140, 70));
        QVERIFY(photo.save(path));
        auto cache = std::make_shared<NearbyPreviewCache>();
        QThreadPool pool;
        pool.setMaxThreadCount(1);
        const QList<QUrl> window{QUrl::fromLocalFile(path)};
        const auto prepare = [&] {
            if (cache->setWindow(window, QSize(800, 600), 1024)) {
                pool.start([&] { cache->run(*policy_, pool); });
            }
            pool.waitForDone();
        };
        prepare();
        QCOMPARE(cache->count(), 1);

        QSemaphore inspecting, go;
        std::atomic_bool slow{true};
        cache->inspectFile = [&](const QString& file) {
            if (slow.exchange(false)) {
                inspecting.release();
                go.acquire();
            }
            auto stamp = NearbyPreviewCache::fileStamp(file);
            if (action == 6) {
                stamp.size += 1;
            }
            return stamp;
        };
        QImage found;
        QThreadPool other;
        other.start([&] { found = cache->lookup(path); });
        QVERIFY(inspecting.tryAcquire(1, 5000));
        QSemaphore done;
        QThreadPool interface;
        interface.start([&] {
            switch (action) {
            case 1:
                cache->cancelActiveHeavyCodec();
                break;
            case 2:
                cache->setWindow(window, QSize(800, 600), 1024);
                break;
            case 3:
                cache->setWindow({QUrl::fromLocalFile(images_.filePath("none.png"))},
                                 QSize(800, 600), 1024);
                break;
            case 4:
            case 5:
                cache->clear();
                break;
            default:
                cache->count();
                break;
            }
            done.release();
        });
        const bool answered = done.tryAcquire(1, 1500);
        if (answered && action == 5) {
            prepare();
        }
        go.release();
        other.waitForDone();
        interface.waitForDone();
        QVERIFY2(answered, "The cache was held while the file was inspected.");
        QCOMPARE(!found.isNull(), delivered);
        if (action == 6) {
            QCOMPARE(cache->count(), 0);
            QCOMPARE(cache->retainedBytes(), 0);
        } else if (action <= 2) {
            QCOMPARE(cache->count(), 1);
            QCOMPARE(cache->hits(), quint64(1));
            QCOMPARE(found.pixelColor(100, 100), QColor(10, 140, 70));
        }
        cache->clear();
        pool.waitForDone();
    }

    void clearingEndsTheWait()
    {
        auto worker = started(0);
        QVERIFY(worker);
        QThreadPool other;
        NearbyPreviewCache* cache = worker->cache.get();
        other.start([cache] {
            QTest::qSleep(10);
            cache->clear();
        });
        cache->waitForActivePng(path_, nullptr, 1000, [] { return false; });
        other.waitForDone();
        worker->pool.waitForDone();
        QVERIFY(cache->lookup(path_).isNull());
    }
};

QTEST_GUILESS_MAIN(NearbyPngWaitTest)
#include "tst_nearby_png_wait.moc"
