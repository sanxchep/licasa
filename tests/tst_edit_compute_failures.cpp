#include "imaging/compute/edit_compute.h"

#include <QLibrary>
#include <QtTest>

#include <future>
#include <limits>
#include <memory>
#include <vector>

namespace {
std::atomic_bool* cancellationToSet = nullptr;
void cancelDuringParameterWrite() { cancellationToSet->store(true, std::memory_order_relaxed); }
} // namespace

class EditComputeFailureTests final : public QObject {
    Q_OBJECT

    struct DriverProbe {
        using Reset = void (*)();
        using Fail = void (*)(int);
        using Count = int (*)();
        using SetCallback = void (*)(void (*)());

        QLibrary library;
        Reset reset = nullptr;
        Fail failParameterWrite = nullptr;
        Fail failFinishAfter = nullptr;
        Fail failAllocation = nullptr;
        Fail failSourceAtLeast = nullptr;
        SetCallback onParameterWrite = nullptr;
        Count uploads = nullptr;
        Count finishes = nullptr;
        Count pendingWrites = nullptr;
        Count unsafeReleases = nullptr;
        Count contextsDestroyed = nullptr;

        explicit DriverProbe(bool cuda)
            : library(cuda ? QStringLiteral("cuda") : QStringLiteral("OpenCL"), 1)
        {}

        bool initialize()
        {
            reset = reinterpret_cast<Reset>(library.resolve("licasaFakeComputeReset"));
            failParameterWrite =
                reinterpret_cast<Fail>(library.resolve("licasaFakeComputeFailParameterWrite"));
            failFinishAfter =
                reinterpret_cast<Fail>(library.resolve("licasaFakeComputeFailFinishAfter"));
            failAllocation =
                reinterpret_cast<Fail>(library.resolve("licasaFakeComputeFailAllocation"));
            failSourceAtLeast =
                reinterpret_cast<Fail>(library.resolve("licasaFakeComputeFailSourceAtLeast"));
            onParameterWrite =
                reinterpret_cast<SetCallback>(library.resolve("licasaFakeComputeOnParameterWrite"));
            uploads = reinterpret_cast<Count>(library.resolve("licasaFakeComputeUploads"));
            finishes = reinterpret_cast<Count>(library.resolve("licasaFakeComputeFinishes"));
            pendingWrites =
                reinterpret_cast<Count>(library.resolve("licasaFakeComputePendingWrites"));
            unsafeReleases =
                reinterpret_cast<Count>(library.resolve("licasaFakeComputeUnsafeReleases"));
            contextsDestroyed =
                reinterpret_cast<Count>(library.resolve("licasaFakeComputeContextsDestroyed"));
            return reset && failParameterWrite && failFinishAfter && uploads && finishes &&
                   pendingWrites && unsafeReleases && failAllocation && failSourceAtLeast &&
                   onParameterWrite && contextsDestroyed;
        }
    };

  private slots:
    void initialClockBeforeEpochDoesNotCool()
    {
        QVERIFY(Licasa::gpuEditTestFreshSlotBeforeEpoch());
    }

    void uploadFailureDrainsAndInvalidatesResidentBase_data()
    {
        QTest::addColumn<bool>("cuda");
        QTest::newRow("opencl") << false;
        QTest::newRow("cuda") << true;
    }

    void uploadFailureDrainsAndInvalidatesResidentBase()
    {
        QFETCH(bool, cuda);
        DriverProbe probe(cuda);
        QVERIFY2(probe.initialize(), qPrintable(probe.library.errorString()));
        probe.reset();
        // Keep borrowed host pixels alive through device teardown even when
        // the intentionally broken old driver fails an assertion below.
        QImage original(4, 4, QImage::Format_ARGB32);
        original.fill(Qt::red);
        QImage replacement(4, 4, QImage::Format_ARGB32);
        replacement.fill(Qt::blue);
        QImage result(original.size(), original.format());
        const Licasa::EditUniforms identity{};
        QString error;
        auto device =
            cuda ? Licasa::createCudaEditDevice(error) : Licasa::createOpenClEditDevice(error);
        QVERIFY2(device, qPrintable(error));
        QVERIFY(device->description.contains(QStringLiteral("Deterministic fake compute")));

        const quint64 originalIdentity = quint64(original.cacheKey());

        QVERIFY(device->run(original, result, originalIdentity, identity, true, false, nullptr));
        QCOMPARE(result, original);
        const int uploads = probe.uploads();
        QVERIFY(device->run(original, result, originalIdentity, identity, true, false, nullptr));
        QCOMPARE(probe.uploads(),
                 uploads); // Successful same-source requests still reuse residency.

        const int finishes = probe.finishes();
        probe.failParameterWrite(1);
        QVERIFY(!device->run(replacement, result, quint64(replacement.cacheKey()), identity, true,
                             false, nullptr));
        QCOMPARE(probe.pendingWrites(), 0);
        QVERIFY(probe.finishes() > finishes);
        QCOMPARE(probe.unsafeReleases(), 0);

        // The failed replacement changed the device input. The original
        // identity must be uploaded again, rather than reusing those bytes.
        probe.failParameterWrite(0);
        const int uploadsAfterFailure = probe.uploads();
        QVERIFY(device->run(original, result, originalIdentity, identity, true, false, nullptr));
        QCOMPARE(probe.uploads(), uploadsAfterFailure + 1);
        QCOMPARE(result, original);
        device->releaseImageBuffers();
        QCOMPARE(device->retainedImageBytes(), std::size_t(0));
        device.reset();
        QCOMPARE(probe.pendingWrites(), 0);
        QCOMPARE(probe.unsafeReleases(), 0);
        probe.reset();
    }

    void failedFenceCannotPublishResidentBase_data()
    {
        QTest::addColumn<bool>("cuda");
        QTest::addColumn<int>("failureCountdown");
        QTest::newRow("opencl-command-fence") << false << 1;
        QTest::newRow("cuda-command-fence") << true << 1;
        // The OpenCL fixture's blocking readback also finishes its queue.
        // CUDA readback is synchronous, leaving only the explicit and cleanup fences.
        QTest::newRow("opencl-cleanup-fence") << false << 3;
        QTest::newRow("cuda-cleanup-fence") << true << 2;
    }

    void failedFenceCannotPublishResidentBase()
    {
        QFETCH(bool, cuda);
        QFETCH(int, failureCountdown);
        DriverProbe probe(cuda);
        QVERIFY2(probe.initialize(), qPrintable(probe.library.errorString()));
        probe.reset();
        QImage source(4, 4, QImage::Format_ARGB32);
        source.fill(Qt::green);
        QImage result(source.size(), source.format());
        const Licasa::EditUniforms identity{};
        QString error;
        auto device =
            cuda ? Licasa::createCudaEditDevice(error) : Licasa::createOpenClEditDevice(error);
        QVERIFY2(device, qPrintable(error));

        probe.failFinishAfter(failureCountdown);
        const bool success =
            device->run(source, result, quint64(source.cacheKey()), identity, true, false, nullptr);
        QCOMPARE(success, failureCountdown > 1);
        QCOMPARE(probe.pendingWrites(), 0);
        const int uploadsAfterFailure = probe.uploads();
        QVERIFY(device->run(source, result, quint64(source.cacheKey()), identity, true, false,
                            nullptr));
        QCOMPARE(probe.uploads(), uploadsAfterFailure + 1);
        QCOMPARE(result, source);
        const int uploadsAfterRecovery = probe.uploads();
        QVERIFY(device->run(source, result, quint64(source.cacheKey()), identity, true, false,
                            nullptr));
        QCOMPARE(probe.uploads(), uploadsAfterRecovery);
        device.reset();
        probe.reset();
    }

    void orchestrationCooldownAndRecovery_data()
    {
        QTest::addColumn<bool>("cuda");
        QTest::newRow("opencl") << false;
        QTest::newRow("cuda") << true;
    }

    void orchestrationCooldownAndRecovery()
    {
        QFETCH(bool, cuda);
        DriverProbe probe(cuda);
        QVERIFY2(probe.initialize(), qPrintable(probe.library.errorString()));
        probe.reset();
        const auto backend =
            cuda ? Licasa::ImageEditBackend::Cuda : Licasa::ImageEditBackend::OpenCl;
        Licasa::ImageEditExecution execution;
        execution.requested = backend;
        probe.failParameterWrite(1);
        for (int i = 0; i < 3; ++i) {
            QVERIFY(!Licasa::warmGpuImageEdits(execution));
        }
        const int finishes = probe.finishes();
        QVERIFY(!Licasa::warmGpuImageEdits(execution));
        QVERIFY(execution.detail.contains(QStringLiteral("cooling down")));
        QCOMPARE(probe.finishes(), finishes);
        QCOMPARE(probe.contextsDestroyed(), 0);

        // A real editing request falls back to the same CPU pixels during cooldown.
        QImage source(35, 29, QImage::Format_ARGB32);
        source.fill(qRgba(31, 82, 147, 255));
        Licasa::ImageEditParameters parameters;
        parameters.exposure = 0.4;
        parameters.sharpen = 0.5;
        parameters.soften = 0.2; // The pipeline has separate color and sharpen requests.
        QImage reference = source;
        Licasa::ImageEditExecution cpu;
        cpu.requested = Licasa::ImageEditBackend::Cpu;
        QVERIFY(Licasa::applyImageEdits(reference, parameters, nullptr, &cpu));
        QImage actual = source;
        execution.requested = backend;
        QVERIFY(Licasa::applyImageEdits(actual, parameters, nullptr, &execution));
        QCOMPARE(actual, reference);
        QCOMPARE(execution.used, Licasa::ImageEditBackend::Cpu);
        QCOMPARE(probe.finishes(), finishes);

        Licasa::advanceGpuEditTestClock(999);
        QVERIFY(!Licasa::warmGpuImageEdits(execution));
        QCOMPARE(probe.finishes(), finishes);
        Licasa::advanceGpuEditTestClock(1);
        QVERIFY(!Licasa::warmGpuImageEdits(execution)); // Failed probe starts another cooldown.
        QVERIFY(probe.finishes() > finishes);
        const int afterProbe = probe.finishes();
        QVERIFY(!Licasa::warmGpuImageEdits(execution));
        QCOMPARE(probe.finishes(), afterProbe);
        Licasa::advanceGpuEditTestClock(1000);
        probe.failParameterWrite(0);
        QVERIFY(Licasa::warmGpuImageEdits(execution));
        QCOMPARE(execution.used, backend);
        // A successful warm-up clears a streak containing only warm-up failures.
        probe.failParameterWrite(1);
        QImage afterWarmup = source;
        for (int i = 0; i < 2; ++i) {
            QVERIFY(!Licasa::tryGpuImageEdits(afterWarmup, parameters, true, false, nullptr,
                                              execution));
        }
        probe.failParameterWrite(0);
        QVERIFY(Licasa::tryGpuImageEdits(afterWarmup, parameters, true, false, nullptr, execution));

        // A successful warm-up must not survive a later cooldown as a health receipt.
        QImage warmupSource = source;
        probe.failParameterWrite(1);
        for (int i = 0; i < 3; ++i) {
            QVERIFY(!Licasa::tryGpuImageEdits(warmupSource, parameters, true, false, nullptr,
                                              execution));
        }
        const int beforeWarmupProbe = probe.finishes();
        QVERIFY(!Licasa::warmGpuImageEdits(execution));
        QCOMPARE(probe.finishes(), beforeWarmupProbe);
        Licasa::advanceGpuEditTestClock(1000);
        QVERIFY(!Licasa::warmGpuImageEdits(execution));
        QVERIFY(probe.finishes() > beforeWarmupProbe);
        const int afterWarmupProbe = probe.finishes();
        QVERIFY(!Licasa::warmGpuImageEdits(execution));
        QCOMPARE(probe.finishes(), afterWarmupProbe);
        Licasa::advanceGpuEditTestClock(1000);
        probe.failParameterWrite(0);
        QVERIFY(Licasa::warmGpuImageEdits(execution));
        QVERIFY(probe.finishes() > afterWarmupProbe);
        const int afterWarmupRecovery = probe.finishes();
        QVERIFY(Licasa::warmGpuImageEdits(execution));
        QCOMPARE(probe.finishes(), afterWarmupRecovery);
        QImage recoveredEdit = source;
        QVERIFY(
            Licasa::tryGpuImageEdits(recoveredEdit, parameters, true, false, nullptr, execution));

        // The driver really fails its parameter write while cancellation is
        // set. The boolean result cannot identify the cause, so the failure is
        // conservatively not counted when cancellation is observed afterward.
        QImage image = source;
        probe.failParameterWrite(1);
        for (int i = 0; i < 2; ++i) {
            QVERIFY(!Licasa::tryGpuImageEdits(image, parameters, true, false, nullptr, execution));
        }
        std::atomic_bool alreadyCancelled{true};
        const int beforeCancellation = probe.finishes();
        QVERIFY(!Licasa::tryGpuImageEdits(image, parameters, true, false, &alreadyCancelled,
                                          execution));
        QCOMPARE(probe.finishes(), beforeCancellation);
        std::atomic_bool cancelled{false};
        cancellationToSet = &cancelled;
        probe.onParameterWrite(cancelDuringParameterWrite);
        QVERIFY(!Licasa::tryGpuImageEdits(image, parameters, true, false, &cancelled, execution));
        QVERIFY(cancelled.load());
        probe.onParameterWrite(nullptr);
        cancellationToSet = nullptr;
        probe.failParameterWrite(0);
        QVERIFY(Licasa::tryGpuImageEdits(image, parameters, true, false, nullptr, execution));

        // A failed device run also falls through the real pipeline to CPU pixels.
        probe.failParameterWrite(1);
        actual = source;
        execution.requested = backend;
        QVERIFY(Licasa::applyImageEdits(actual, parameters, nullptr, &execution));
        QCOMPARE(actual, reference);
        QCOMPARE(execution.used, Licasa::ImageEditBackend::Cpu);
        probe.failParameterWrite(0);
        image = source;
        QVERIFY(Licasa::tryGpuImageEdits(image, parameters, true, false, nullptr, execution));
        QCOMPARE(image, source);
        // The CPU-fallback pipeline also attempted sharpen; clear that
        // operation's failure before testing a fresh color-only budget.
        QVERIFY(Licasa::tryGpuImageEdits(image, parameters, false, true, nullptr, execution));

        // The successful color run cleared the previous color failures.
        probe.failParameterWrite(1);
        for (int i = 0; i < 2; ++i) {
            QVERIFY(!Licasa::tryGpuImageEdits(image, parameters, true, false, nullptr, execution));
            QVERIFY(!execution.detail.contains(QStringLiteral("cooling down")));
        }
        probe.failParameterWrite(0);
        QVERIFY(Licasa::tryGpuImageEdits(image, parameters, true, false, nullptr, execution));

        // Allocation pressure is recoverable, even if it causes repeated failures.
        Licasa::releaseGpuImageEditBuffers();
        probe.failAllocation(1);
        for (int i = 0; i < 3; ++i) {
            QVERIFY(!Licasa::tryGpuImageEdits(image, parameters, true, false, nullptr, execution));
        }
        probe.failAllocation(0);
        QVERIFY(!Licasa::tryGpuImageEdits(image, parameters, true, false, nullptr, execution));
        QVERIFY(execution.detail.contains(QStringLiteral("cooling down")));
        Licasa::advanceGpuEditTestClock(1000);
        QVERIFY(Licasa::tryGpuImageEdits(image, parameters, true, false, nullptr, execution));
        QCOMPARE(probe.contextsDestroyed(), 0);
        Licasa::releaseGpuImageEditBuffers();
    }

    void automaticCooldownDoesNotSwitchBackend()
    {
        DriverProbe cuda(true), opencl(false);
        QVERIFY(cuda.initialize());
        QVERIFY(opencl.initialize());
        Licasa::ImageEditExecution execution;
        execution.requested = Licasa::ImageEditBackend::Automatic;
        Licasa::ImageEditParameters parameters;
        parameters.exposure = 0.2;
        QImage source(512, 512, QImage::Format_ARGB32);
        source.fill(Qt::blue);
        cuda.failParameterWrite(1);
        for (int i = 0; i < 3; ++i) {
            QImage image = source;
            QVERIFY(!Licasa::tryGpuImageEdits(image, parameters, true, false, nullptr, execution));
        }
        const int cudaFinishes = cuda.finishes();
        const int openclFinishes = opencl.finishes();
        QImage image = source;
        QVERIFY(!Licasa::tryGpuImageEdits(image, parameters, true, false, nullptr, execution));
        QCOMPARE(cuda.finishes(), cudaFinishes);
        QCOMPARE(opencl.finishes(), openclFinishes);
        QVERIFY(execution.detail.contains(QStringLiteral("cooling down")));
        execution.requested = Licasa::ImageEditBackend::OpenCl;
        QVERIFY(Licasa::tryGpuImageEdits(image, parameters, true, false, nullptr, execution));
        QCOMPARE(execution.used, Licasa::ImageEditBackend::OpenCl);
        cuda.failParameterWrite(0);
        Licasa::advanceGpuEditTestClock(1000);
        execution.requested = Licasa::ImageEditBackend::Automatic;
        QVERIFY(Licasa::tryGpuImageEdits(image, parameters, true, false, nullptr, execution));
        QCOMPARE(execution.used, Licasa::ImageEditBackend::Cuda);
        Licasa::releaseGpuImageEditBuffers();
    }

    void concurrentRequestsPermitOnlyOneFailedProbe_data()
    {
        QTest::addColumn<bool>("cuda");
        QTest::newRow("opencl") << false;
        QTest::newRow("cuda") << true;
    }

    void concurrentRequestsPermitOnlyOneFailedProbe()
    {
        QFETCH(bool, cuda);
        DriverProbe probe(cuda);
        QVERIFY(probe.initialize());
        const auto backend =
            cuda ? Licasa::ImageEditBackend::Cuda : Licasa::ImageEditBackend::OpenCl;
        Licasa::ImageEditParameters parameters;
        parameters.exposure = 0.3;
        QImage source(35, 29, QImage::Format_ARGB32);
        source.fill(Qt::red);
        Licasa::ImageEditExecution execution;
        execution.requested = backend;
        probe.failParameterWrite(1);
        for (int i = 0; i < 3; ++i) {
            QImage image = source;
            QVERIFY(!Licasa::tryGpuImageEdits(image, parameters, true, false, nullptr, execution));
        }
        Licasa::advanceGpuEditTestClock(1000);
        const int before = probe.finishes();
        std::promise<void> start;
        const std::shared_future<void> ready = start.get_future().share();
        std::vector<std::future<bool>> calls;
        for (int i = 0; i < 8; ++i) {
            calls.push_back(std::async(std::launch::async, [&, ready] {
                QImage image = source;
                Licasa::ImageEditExecution callExecution;
                callExecution.requested = backend;
                ready.wait();
                return Licasa::tryGpuImageEdits(image, parameters, true, false, nullptr,
                                                callExecution);
            }));
        }
        start.set_value();
        for (auto& call : calls) {
            QVERIFY(!call.get());
        }
        // Failed parameter writes cause exactly one cleanup fence per attempted run.
        QCOMPARE(probe.finishes(), before + 1);
        QCOMPARE(probe.contextsDestroyed(), 0);
        probe.failParameterWrite(0);
        Licasa::advanceGpuEditTestClock(1000);
        QImage image = source;
        QVERIFY(Licasa::tryGpuImageEdits(image, parameters, true, false, nullptr, execution));
        QCOMPARE(image, source);
        Licasa::releaseGpuImageEditBuffers();
    }

    void sameBucketSmallRecoveryKeepsOnlyLargeFailure_data()
    {
        QTest::addColumn<bool>("cuda");
        QTest::newRow("opencl") << false;
        QTest::newRow("cuda") << true;
    }

    void sameBucketSmallRecoveryKeepsOnlyLargeFailure()
    {
        QFETCH(bool, cuda);
        DriverProbe probe(cuda);
        QVERIFY(probe.initialize());
        QVERIFY(Licasa::advanceGpuEditTestClock(6000));
        Licasa::ImageEditExecution execution;
        execution.requested =
            cuda ? Licasa::ImageEditBackend::Cuda : Licasa::ImageEditBackend::OpenCl;
        Licasa::ImageEditParameters parameters;
        QImage large(35, 29, QImage::Format_ARGB32);
        QImage small(16, 16, QImage::Format_ARGB32);
        large.fill(Qt::blue);
        small.fill(Qt::red);
        auto run = [&](const QImage& source) {
            QImage image = source;
            return Licasa::tryGpuImageEdits(image, parameters, true, false, nullptr, execution);
        };
        probe.failParameterWrite(1);
        QVERIFY(!run(large));
        QVERIFY(!run(small));
        probe.failParameterWrite(0);
        QVERIFY(run(small));
        probe.failParameterWrite(1);
        QVERIFY(!run(small));
        probe.failParameterWrite(0);
        QVERIFY(run(small)); // Neither recovered small failure can renew cooldown.

        // The large failure survived both small successes and still counts.
        probe.failParameterWrite(1);
        QVERIFY(!run(small));
        QVERIFY(!run(small));
        probe.failParameterWrite(0);
        QVERIFY(!run(small));
        QVERIFY(execution.detail.contains(QStringLiteral("cooling down")));
        QVERIFY(Licasa::advanceGpuEditTestClock(1000));
        QVERIFY(run(large));
        Licasa::releaseGpuImageEditBuffers();
    }

    void smallWarmupDoesNotClearLargeEditFailures_data()
    {
        QTest::addColumn<bool>("cuda");
        QTest::newRow("opencl") << false;
        QTest::newRow("cuda") << true;
    }

    void smallWarmupDoesNotClearLargeEditFailures()
    {
        QFETCH(bool, cuda);
        DriverProbe probe(cuda);
        QVERIFY(probe.initialize());
        const auto backend =
            cuda ? Licasa::ImageEditBackend::Cuda : Licasa::ImageEditBackend::OpenCl;
        Licasa::ImageEditExecution execution;
        execution.requested = backend;
        Licasa::ImageEditParameters parameters;
        parameters.exposure = 0.3;
        QImage source(35, 29, QImage::Format_ARGB32);
        source.fill(Qt::blue);
        // Warm-up is 1024 bytes; this image is 4060 bytes.
        probe.failSourceAtLeast(2048);
        for (int i = 0; i < 3; ++i) {
            QImage image = source;
            QVERIFY(!Licasa::tryGpuImageEdits(image, parameters, true, false, nullptr, execution));
        }
        Licasa::advanceGpuEditTestClock(1000);
        QVERIFY(Licasa::warmGpuImageEdits(execution));
        QImage image = source;
        QVERIFY(!Licasa::tryGpuImageEdits(image, parameters, true, false, nullptr, execution));
        const int afterFailedProbe = probe.finishes();
        QVERIFY(!Licasa::tryGpuImageEdits(image, parameters, true, false, nullptr, execution));
        QVERIFY(execution.detail.contains(QStringLiteral("cooling down")));
        QCOMPARE(probe.finishes(), afterFailedProbe);
        Licasa::advanceGpuEditTestClock(1000);
        QVERIFY(Licasa::warmGpuImageEdits(execution));
        QVERIFY(!Licasa::tryGpuImageEdits(image, parameters, true, false, nullptr, execution));
        const int afterSecondProbe = probe.finishes();
        QVERIFY(!Licasa::tryGpuImageEdits(image, parameters, true, false, nullptr, execution));
        QCOMPARE(probe.finishes(), afterSecondProbe);
        probe.failSourceAtLeast(0);
        Licasa::advanceGpuEditTestClock(1000);
        QVERIFY(Licasa::tryGpuImageEdits(image, parameters, true, false, nullptr, execution));
        QCOMPARE(image, source);
        Licasa::releaseGpuImageEditBuffers();
    }

    void alternatingOperationsDoNotClearFailures_data()
    {
        QTest::addColumn<bool>("cuda");
        QTest::addColumn<int>("failingOperation");
        QTest::addColumn<int>("successfulOperation");
        for (bool cuda : {false, true}) {
            for (const auto& pair : {std::pair{1, 2}, std::pair{2, 1}, std::pair{3, 1},
                                     std::pair{3, 2}, std::pair{1, 3}, std::pair{2, 3}}) {
                const QByteArray name = QByteArray(cuda ? "cuda-" : "opencl-") +
                                        QByteArray::number(pair.first) + "-after-" +
                                        QByteArray::number(pair.second);
                QTest::newRow(name.constData()) << cuda << pair.first << pair.second;
            }
        }
    }

    void alternatingOperationsDoNotClearFailures()
    {
        QFETCH(bool, cuda);
        QFETCH(int, failingOperation);
        QFETCH(int, successfulOperation);
        DriverProbe probe(cuda);
        QVERIFY(probe.initialize());
        Licasa::ImageEditExecution execution;
        execution.requested =
            cuda ? Licasa::ImageEditBackend::Cuda : Licasa::ImageEditBackend::OpenCl;
        Licasa::ImageEditParameters parameters;
        parameters.exposure = 0.3;
        parameters.sharpen = 0.4;
        QImage source(35, 29, QImage::Format_ARGB32);
        source.fill(Qt::blue);
        auto run = [&](int operation) {
            QImage image = source;
            return Licasa::tryGpuImageEdits(image, parameters, operation & 1, operation & 2,
                                            nullptr, execution);
        };
        for (int i = 0; i < 3; ++i) {
            probe.failParameterWrite(1);
            QVERIFY(!run(failingOperation));
            if (i < 2) {
                probe.failParameterWrite(0);
                QVERIFY(run(successfulOperation));
            }
        }
        probe.failParameterWrite(0);
        const int before = probe.finishes();
        QVERIFY(!run(successfulOperation));
        QVERIFY(execution.detail.contains(QStringLiteral("cooling down")));
        QCOMPARE(probe.finishes(), before);
        QVERIFY(Licasa::advanceGpuEditTestClock(1000));
        // A successful different operation and warm-up do not clear this streak.
        QVERIFY(Licasa::warmGpuImageEdits(execution));
        QVERIFY(run(successfulOperation));
        probe.failParameterWrite(1);
        QVERIFY(!run(failingOperation));
        probe.failParameterWrite(0);
        QVERIFY(!run(failingOperation));
        QVERIFY(execution.detail.contains(QStringLiteral("cooling down")));
        QVERIFY(Licasa::advanceGpuEditTestClock(1000));
        QVERIFY(run(failingOperation));
        // Recovery of the failing operation clears its own streak.
        probe.failParameterWrite(1);
        QVERIFY(!run(failingOperation));
        probe.failParameterWrite(0);
        QVERIFY(run(failingOperation));
        Licasa::releaseGpuImageEditBuffers();
    }

    void rollingFailureBudget_data()
    {
        QTest::addColumn<bool>("cuda");
        QTest::newRow("opencl") << false;
        QTest::newRow("cuda") << true;
    }

    void rollingFailureBudget()
    {
        QFETCH(bool, cuda);
        DriverProbe probe(cuda);
        QVERIFY(probe.initialize());
        Licasa::ImageEditExecution execution;
        execution.requested =
            cuda ? Licasa::ImageEditBackend::Cuda : Licasa::ImageEditBackend::OpenCl;
        Licasa::ImageEditParameters parameters;
        QImage source(35, 29, QImage::Format_ARGB32);
        source.fill(Qt::blue);
        auto run = [&](int operation) {
            QImage image = source;
            return Licasa::tryGpuImageEdits(image, parameters, operation & 1, operation & 2,
                                            nullptr, execution);
        };
        // Expire state left by earlier cases and invalidate any cached warm-up.
        QVERIFY(Licasa::advanceGpuEditTestClock(6000));
        probe.failParameterWrite(1);
        for (int i = 0; i < 3; ++i) {
            QVERIFY(!run(1));
        }
        QVERIFY(Licasa::advanceGpuEditTestClock(6000));
        probe.failParameterWrite(0);
        QVERIFY(run(1)); // Also clears the setup operation on the old policy.
        probe.failParameterWrite(1);

        // Distributed failures, including warm-up, must collectively trip.
        QVERIFY(!Licasa::warmGpuImageEdits(execution));
        QVERIFY(!execution.detail.contains(QStringLiteral("cooling down")));
        QVERIFY(!run(2));
        QVERIFY(!execution.detail.contains(QStringLiteral("cooling down")));
        QVERIFY(!run(3));
        QVERIFY(!execution.detail.contains(QStringLiteral("cooling down")));
        const int before = probe.finishes();
        QVERIFY(!run(1));
        QVERIFY(execution.detail.contains(QStringLiteral("cooling down")));
        QCOMPARE(probe.finishes(), before);

        // With the old workload gone, its bucket expires at six seconds.
        // Two new failures must not renew cooldown.
        QVERIFY(Licasa::advanceGpuEditTestClock(6000));
        QVERIFY(!run(1));
        QVERIFY(!run(2));
        probe.failParameterWrite(0);
        QVERIFY(run(3)); // Different successful operation preserves both failures.
        probe.failParameterWrite(1);
        QVERIFY(!run(3));
        probe.failParameterWrite(0);
        QVERIFY(!run(1));
        QVERIFY(execution.detail.contains(QStringLiteral("cooling down")));
        QVERIFY(Licasa::advanceGpuEditTestClock(1000));
        QVERIFY(run(1)); // A matching success removes color's failure only.
        probe.failParameterWrite(1);
        QVERIFY(!run(1)); // Other two failures still contribute to the budget.
        probe.failParameterWrite(0);
        QVERIFY(!run(1));
        QVERIFY(execution.detail.contains(QStringLiteral("cooling down")));
        QVERIFY(Licasa::advanceGpuEditTestClock(6000));
        QVERIFY(run(1));

        // A busy operation must not evict other operations' still-live failures
        // when a later success clears the busy operation's own evidence.
        probe.failParameterWrite(1);
        QVERIFY(!run(1));
        QVERIFY(!run(2));
        QVERIFY(!run(3));
        QVERIFY(Licasa::advanceGpuEditTestClock(1000));
        QVERIFY(!run(3));
        QVERIFY(Licasa::advanceGpuEditTestClock(1000));
        QVERIFY(!run(3));
        QVERIFY(Licasa::advanceGpuEditTestClock(1000));
        QVERIFY(!run(3)); // More than three combined failures; storage stays bounded.
        QVERIFY(Licasa::advanceGpuEditTestClock(1000));
        probe.failParameterWrite(0);
        QVERIFY(run(3));
        probe.failParameterWrite(1);
        QVERIFY(!run(3));
        probe.failParameterWrite(0);
        QVERIFY(!run(1));
        QVERIFY(execution.detail.contains(QStringLiteral("cooling down")));
        QVERIFY(Licasa::advanceGpuEditTestClock(6000));
        QVERIFY(run(1));
        Licasa::releaseGpuImageEditBuffers();
    }

    void rollingWindowBoundary_data()
    {
        QTest::addColumn<bool>("cuda");
        QTest::newRow("opencl") << false;
        QTest::newRow("cuda") << true;
    }

    void rollingWindowBoundary()
    {
        QFETCH(bool, cuda);
        DriverProbe probe(cuda);
        QVERIFY(probe.initialize());
        Licasa::ImageEditExecution execution;
        execution.requested =
            cuda ? Licasa::ImageEditBackend::Cuda : Licasa::ImageEditBackend::OpenCl;
        Licasa::ImageEditParameters parameters;
        QImage source(35, 29, QImage::Format_ARGB32);
        source.fill(Qt::red);
        auto run = [&](bool color, bool sharpen) {
            QImage image = source;
            return Licasa::tryGpuImageEdits(image, parameters, color, sharpen, nullptr, execution);
        };
        QVERIFY(Licasa::advanceGpuEditTestClock(6000));
        probe.failParameterWrite(1);
        QVERIFY(!run(true, false));
        QVERIFY(!run(false, true));
        QVERIFY(Licasa::advanceGpuEditTestClock(5999));
        QVERIFY(!run(true, true)); // Both older failures still count.
        probe.failParameterWrite(0);
        QVERIFY(!run(true, true));
        QVERIFY(execution.detail.contains(QStringLiteral("cooling down")));
        // The older buckets expire; the newer combined bucket remains.
        QVERIFY(Licasa::advanceGpuEditTestClock(1000));
        probe.failParameterWrite(1);
        QVERIFY(!run(true, false));
        QVERIFY(!run(false, true));
        probe.failParameterWrite(0);
        QVERIFY(!run(true, true));
        QVERIFY(execution.detail.contains(QStringLiteral("cooling down")));
        QVERIFY(Licasa::advanceGpuEditTestClock(6000));
        QVERIFY(run(true, true));

        // Expire only the oldest bucket at exactly six seconds.
        probe.failParameterWrite(1);
        QVERIFY(!run(true, false));
        QVERIFY(Licasa::advanceGpuEditTestClock(5999));
        QVERIFY(!run(false, true));
        QVERIFY(Licasa::advanceGpuEditTestClock(1));
        QVERIFY(!run(true, true));
        QVERIFY(!execution.detail.contains(QStringLiteral("cooling down")));
        QVERIFY(!run(true, false)); // The two newer events still count.
        probe.failParameterWrite(0);
        QVERIFY(!run(true, false));
        QVERIFY(execution.detail.contains(QStringLiteral("cooling down")));
        QVERIFY(Licasa::advanceGpuEditTestClock(6000));
        QVERIFY(run(true, false));
        Licasa::releaseGpuImageEditBuffers();
    }

    void smallEditDoesNotClearLargeFailures_data()
    {
        QTest::addColumn<bool>("cuda");
        QTest::addColumn<int>("operation");
        for (bool cuda : {false, true}) {
            for (int operation : {1, 2, 3}) {
                const QByteArray name =
                    QByteArray(cuda ? "cuda-" : "opencl-") + QByteArray::number(operation);
                QTest::newRow(name.constData()) << cuda << operation;
            }
        }
    }

    void smallEditDoesNotClearLargeFailures()
    {
        QFETCH(bool, cuda);
        QFETCH(int, operation);
        DriverProbe probe(cuda);
        QVERIFY(probe.initialize());
        Licasa::ImageEditExecution execution;
        execution.requested =
            cuda ? Licasa::ImageEditBackend::Cuda : Licasa::ImageEditBackend::OpenCl;
        Licasa::ImageEditParameters parameters;
        QImage large(35, 29, QImage::Format_ARGB32);
        QImage small(16, 16, QImage::Format_ARGB32);
        large.fill(Qt::red);
        small.fill(Qt::blue);
        auto run = [&](const QImage& source) {
            QImage image = source;
            return Licasa::tryGpuImageEdits(image, parameters, operation & 1, operation & 2,
                                            nullptr, execution);
        };
        QVERIFY(Licasa::advanceGpuEditTestClock(6000));
        probe.failSourceAtLeast(2048);
        for (int i = 0; i < 3; ++i) {
            QVERIFY(!run(large));
            if (i < 2) {
                QVERIFY(run(small));
            }
        }
        QVERIFY(!run(small));
        QVERIFY(execution.detail.contains(QStringLiteral("cooling down")));
        QVERIFY(Licasa::advanceGpuEditTestClock(1000));
        QVERIFY(run(small));
        QVERIFY(!run(large));
        QVERIFY(!run(small));
        QVERIFY(execution.detail.contains(QStringLiteral("cooling down")));
        QVERIFY(Licasa::advanceGpuEditTestClock(1000));
        probe.failSourceAtLeast(0);
        QVERIFY(run(large)); // Same-sized recovery clears the large failures.
        probe.failParameterWrite(1);
        QVERIFY(!run(small));
        QVERIFY(!run(small));
        probe.failParameterWrite(0);
        QVERIFY(run(large)); // Larger success also clears smaller failures.
        probe.failParameterWrite(1);
        QVERIFY(!run(small));
        probe.failParameterWrite(0);
        QVERIFY(run(small));
        Licasa::releaseGpuImageEditBuffers();
    }

    void largeBucketCannotBeMasked_data()
    {
        QTest::addColumn<bool>("cuda");
        QTest::newRow("opencl") << false;
        QTest::newRow("cuda") << true;
    }

    void largeBucketCannotBeMasked()
    {
        QFETCH(bool, cuda);
        DriverProbe probe(cuda);
        QVERIFY(probe.initialize());
        Licasa::ImageEditExecution execution;
        execution.requested =
            cuda ? Licasa::ImageEditBackend::Cuda : Licasa::ImageEditBackend::OpenCl;
        Licasa::ImageEditParameters parameters;
        QImage large(35, 29, QImage::Format_ARGB32);
        QImage small(16, 16, QImage::Format_ARGB32);
        large.fill(Qt::red);
        small.fill(Qt::blue);
        auto run = [&](const QImage& source) {
            QImage image = source;
            return Licasa::tryGpuImageEdits(image, parameters, true, false, nullptr, execution);
        };
        QVERIFY(Licasa::advanceGpuEditTestClock(6000));
        probe.failParameterWrite(1);
        for (int i = 0; i < 3; ++i) {
            QVERIFY(!run(large));
        }
        // Accumulate newer small failures in separate buckets.
        for (int i = 0; i < 3; ++i) {
            QVERIFY(Licasa::advanceGpuEditTestClock(1000));
            QVERIFY(!run(small));
        }
        QVERIFY(Licasa::advanceGpuEditTestClock(1000));
        probe.failParameterWrite(0);
        QVERIFY(run(small));
        probe.failParameterWrite(1);
        QVERIFY(!run(small));
        probe.failParameterWrite(0);
        QVERIFY(!run(small));
        QVERIFY(execution.detail.contains(QStringLiteral("cooling down")));
        // The original large bucket expires, permitting recovery on the new workload.
        QVERIFY(Licasa::advanceGpuEditTestClock(2000));
        QVERIFY(run(small));
        probe.failParameterWrite(1);
        QVERIFY(!run(small));
        probe.failParameterWrite(0);
        QVERIFY(run(small));
        Licasa::releaseGpuImageEditBuffers();
    }

    void laterSmallFailuresDoNotExtendLargeExpiry_data()
    {
        QTest::addColumn<bool>("cuda");
        QTest::newRow("opencl") << false;
        QTest::newRow("cuda") << true;
    }

    void laterSmallFailuresDoNotExtendLargeExpiry()
    {
        QFETCH(bool, cuda);
        DriverProbe probe(cuda);
        QVERIFY(probe.initialize());
        Licasa::ImageEditExecution execution;
        execution.requested =
            cuda ? Licasa::ImageEditBackend::Cuda : Licasa::ImageEditBackend::OpenCl;
        Licasa::ImageEditParameters parameters;
        QImage large(35, 29, QImage::Format_ARGB32);
        QImage small(16, 16, QImage::Format_ARGB32);
        large.fill(Qt::red);
        small.fill(Qt::blue);
        auto run = [&](const QImage& source) {
            QImage image = source;
            return Licasa::tryGpuImageEdits(image, parameters, true, false, nullptr, execution);
        };
        QVERIFY(Licasa::advanceGpuEditTestClock(6000));
        probe.failParameterWrite(1);
        for (int i = 0; i < 3; ++i) {
            QVERIFY(!run(large));
        }
        for (int i = 0; i < 4; ++i) {
            QVERIFY(Licasa::advanceGpuEditTestClock(1000));
            QVERIFY(!run(small));
        }
        QVERIFY(Licasa::advanceGpuEditTestClock(1000));
        probe.failParameterWrite(0);
        QVERIFY(run(small)); // The original bucket is still conservatively live.
        probe.failParameterWrite(1);
        QVERIFY(!run(small));
        probe.failParameterWrite(0);
        QVERIFY(!run(small));
        QVERIFY(execution.detail.contains(QStringLiteral("cooling down")));
        // The large bucket expires at its fixed six-second boundary, even
        // though small failures have continued in subsequent time buckets.
        QVERIFY(Licasa::advanceGpuEditTestClock(1000));
        QVERIFY(run(small));
        probe.failParameterWrite(1);
        QVERIFY(!run(small));
        probe.failParameterWrite(0);
        QVERIFY(run(small));
        Licasa::releaseGpuImageEditBuffers();
    }

    void testClockRejectsBackwardAndOverflowAdvances()
    {
        DriverProbe probe(true);
        QVERIFY(probe.initialize());
        Licasa::ImageEditExecution execution;
        execution.requested = Licasa::ImageEditBackend::Cuda;
        Licasa::ImageEditParameters parameters;
        parameters.exposure = 0.3;
        QImage image(35, 29, QImage::Format_ARGB32);
        image.fill(Qt::red);
        probe.failParameterWrite(1);
        for (int i = 0; i < 3; ++i) {
            QVERIFY(!Licasa::tryGpuImageEdits(image, parameters, true, false, nullptr, execution));
        }
        const int before = probe.finishes();
        QVERIFY(!Licasa::advanceGpuEditTestClock(-1));
        QVERIFY(!Licasa::advanceGpuEditTestClock(std::numeric_limits<int>::min()));
        QVERIFY(!Licasa::tryGpuImageEdits(image, parameters, true, false, nullptr, execution));
        QCOMPARE(probe.finishes(), before);
        probe.failParameterWrite(0);
        QVERIFY(Licasa::advanceGpuEditTestClock(1000));
        QVERIFY(Licasa::tryGpuImageEdits(image, parameters, true, false, nullptr, execution));
        Licasa::releaseGpuImageEditBuffers();

        // Position at max minus one cooldown, then exercise a representable
        // deadline and an overflowing deadline on independent devices.
        Licasa::placeGpuEditTestClockAtLimit();
        Licasa::ImageEditExecution opencl;
        opencl.requested = Licasa::ImageEditBackend::OpenCl;
        DriverProbe openclProbe(false);
        QVERIFY(openclProbe.initialize());
        openclProbe.failParameterWrite(1);
        for (int i = 0; i < 3; ++i) {
            QVERIFY(!Licasa::tryGpuImageEdits(image, parameters, true, false, nullptr, opencl));
        }
        openclProbe.failParameterWrite(0);
        QVERIFY(Licasa::advanceGpuEditTestClock(500));
        QVERIFY(!Licasa::tryGpuImageEdits(image, parameters, true, false, nullptr, opencl));
        QVERIFY(opencl.detail.contains(QStringLiteral("cooling down")));
        probe.failParameterWrite(1);
        for (int i = 0; i < 3; ++i) {
            QVERIFY(!Licasa::tryGpuImageEdits(image, parameters, true, false, nullptr, execution));
        }
        probe.failParameterWrite(0);
        QVERIFY(!Licasa::tryGpuImageEdits(image, parameters, true, false, nullptr, execution));
        QVERIFY(execution.detail.contains(QStringLiteral("cooling down")));
        QVERIFY(Licasa::advanceGpuEditTestClock(500));
        QVERIFY(Licasa::tryGpuImageEdits(image, parameters, true, false, nullptr, opencl));
        // Trigger a fresh cooldown exactly at max, where no later deadline exists.
        openclProbe.failParameterWrite(1);
        for (int i = 0; i < 3; ++i) {
            QVERIFY(!Licasa::tryGpuImageEdits(image, parameters, true, false, nullptr, opencl));
        }
        openclProbe.failParameterWrite(0);
        QVERIFY(!Licasa::tryGpuImageEdits(image, parameters, true, false, nullptr, opencl));
        QVERIFY(opencl.detail.contains(QStringLiteral("cooling down")));
        QVERIFY(!Licasa::tryGpuImageEdits(image, parameters, true, false, nullptr, execution));
        QVERIFY(execution.detail.contains(QStringLiteral("cooling down")));
        QVERIFY(!Licasa::advanceGpuEditTestClock(1));
        QVERIFY(!Licasa::advanceGpuEditTestClock(std::numeric_limits<int>::max()));
        QVERIFY(Licasa::advanceGpuEditTestClock(0));
    }
};

QTEST_GUILESS_MAIN(EditComputeFailureTests)
#include "tst_edit_compute_failures.moc"
