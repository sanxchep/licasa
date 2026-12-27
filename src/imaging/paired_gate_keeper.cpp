#include "imaging/paired_gate_keeper.h"

#include "imaging/async_decode_test_hook.h"
#include "imaging/image_resource_policy.h"
#include "imaging/parallel_decode_pair.h"

#include <QMutex>
#include <QMutexLocker>
#include <QWaitCondition>

#include <chrono>
#include <mutex>
#include <system_error>
#include <thread>
#include <utility>

namespace Licasa {

struct PairedGateKeeper::State {
    QMutex mutex;
    QWaitCondition changed;
    bool launchResolved = false;
    bool launchAllowed = false;
    bool admitted = false;
    bool decodeFinished = false;
    bool stopped = false;
    int maximumMegapixels = 0;
};

PairedGateKeeper::PairedGateKeeper(std::shared_ptr<ParallelDecodePair> pair,
                                   std::shared_ptr<std::atomic_bool> cancelled,
                                   ImageResourcePolicy& resourcePolicy)
    : state_(std::make_shared<State>()), pair_(std::move(pair)), cancelled_(std::move(cancelled)),
      resourcePolicy_(resourcePolicy)
{}

void PairedGateKeeper::holdGate(State& state, ParallelDecodePair& pair,
                                const std::atomic_bool& cancelled,
                                ImageResourcePolicy& resourcePolicy)
{
    {
        QMutexLocker lock(&state.mutex);
        while (!state.launchResolved) {
            state.changed.wait(&state.mutex);
        }
        if (!state.launchAllowed) {
            notifyAsyncDecodeTest("keeper-launch-aborted");
            state.stopped = true;
            state.changed.wakeAll();
            return;
        }
    }
    std::unique_lock<QMutex> gate(resourcePolicy.processingMutex(), std::defer_lock);
    notifyAsyncDecodeTest("keeper-waiting");
    while (!cancelled.load(std::memory_order_relaxed) &&
           !gate.try_lock_for(std::chrono::milliseconds(5))) {
    }
    if (!gate.owns_lock()) {
        pair.endFull();
        QMutexLocker lock(&state.mutex);
        state.stopped = true;
        state.changed.wakeAll();
        return;
    }
    const int maximumMegapixels = resourcePolicy.prepareForProcessing();
    {
        QMutexLocker lock(&pair.mutex);
        pair.maximumMegapixels = maximumMegapixels;
        pair.fullOwnsGate = true;
        pair.fullGateCondition.wakeAll();
    }
    {
        QMutexLocker lock(&state.mutex);
        state.maximumMegapixels = maximumMegapixels;
        state.admitted = true;
        state.changed.wakeAll();
        while (!state.decodeFinished) {
            state.changed.wait(&state.mutex);
        }
    }
    {
        QMutexLocker lock(&pair.mutex);
        pair.fullEnded = true;
        pair.fullGateCondition.wakeAll();
        while (pair.previewBypassedGate && !pair.previewFinished) {
            pair.previewFinishedCondition.wait(&pair.mutex);
        }
    }
    gate.unlock();
    {
        QMutexLocker lock(&pair.mutex);
        pair.fullOwnsGate = false;
        pair.fullGateCondition.wakeAll();
    }
    {
        QMutexLocker lock(&state.mutex);
        state.stopped = true;
        state.changed.wakeAll();
    }
}

bool PairedGateKeeper::start()
{
    try {
        notifyAsyncDecodeTest("keeper-before-create");
        std::thread keeperThread(
            [state = state_, pair = pair_, cancelled = cancelled_, policy = &resourcePolicy_] {
                holdGate(*state, *pair, *cancelled, *policy);
            });
        try {
            notifyAsyncDecodeTest("keeper-before-detach");
            keeperThread.detach();
        } catch (...) {
            {
                QMutexLocker lock(&state_->mutex);
                state_->launchResolved = true;
                state_->changed.wakeAll();
            }
            if (keeperThread.joinable()) {
                keeperThread.join();
            } else {
                QMutexLocker lock(&state_->mutex);
                while (!state_->stopped) {
                    state_->changed.wait(&state_->mutex);
                }
            }
            throw;
        }
        {
            QMutexLocker lock(&state_->mutex);
            state_->launchAllowed = true;
            state_->launchResolved = true;
            state_->changed.wakeAll();
        }
        return true;
    } catch (const std::system_error&) {
        QMutexLocker lock(&state_->mutex);
        state_->stopped = true;
        return false;
    }
}

int PairedGateKeeper::waitForAdmission() const
{
    QMutexLocker lock(&state_->mutex);
    while (!state_->admitted && !state_->stopped) {
        state_->changed.wait(&state_->mutex);
    }
    return state_->maximumMegapixels;
}

void PairedGateKeeper::finishDecode()
{
    {
        QMutexLocker lock(&pair_->mutex);
        pair_->fullEnded = true;
        pair_->fullGateCondition.wakeAll();
    }
    QMutexLocker lock(&state_->mutex);
    state_->decodeFinished = true;
    state_->changed.wakeAll();
}

void PairedGateKeeper::waitForRelease()
{
    bool previewKeepsKeeperAlive = false;
    {
        const auto cancelled = [this] { return cancelled_->load(std::memory_order_relaxed); };
        QMutexLocker pairLock(&pair_->mutex);
        while (pair_->previewBypassedGate && !pair_->previewFinished && !cancelled()) {
            notifyAsyncDecodeTest("full-waiting");
            pair_->previewFinishedCondition.wait(&pair_->mutex, 20);
        }
        previewKeepsKeeperAlive =
            cancelled() && pair_->previewBypassedGate && !pair_->previewFinished;
    }
    if (!previewKeepsKeeperAlive) {
        QMutexLocker lock(&state_->mutex);
        while (!state_->stopped) {
            state_->changed.wait(&state_->mutex);
        }
    }
}

} // namespace Licasa
