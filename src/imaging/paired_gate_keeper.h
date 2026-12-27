#pragma once

#include <atomic>
#include <memory>

namespace Licasa {

class ImageResourcePolicy;
struct ParallelDecodePair;

// Holds the processing gate on its own thread for the full half of a paired decode. The full
// response may retire after cancellation, but its paired preview must not retire until the
// keeper has released the gate, so the keeper's thread keeps the pair alive as long as it needs.
// The resource policy must outlive that thread.
class PairedGateKeeper final {
  public:
    PairedGateKeeper(std::shared_ptr<ParallelDecodePair> pair,
                     std::shared_ptr<std::atomic_bool> cancelled,
                     ImageResourcePolicy& resourcePolicy);

    // False when no keeper thread could be started. The gate is then left to the caller.
    bool start();
    // Blocks until the keeper holds the gate or has given up. Returns the image limit admitted
    // for the full decode in megapixels, or 0 when the gate was never taken.
    int waitForAdmission() const;
    // Ends an admitted full decode: the keeper releases once a preview beside it has finished.
    void finishDecode();
    // Blocks until the keeper has released the gate, unless cancellation leaves the preview
    // which ran beside it to hold the keeper.
    void waitForRelease();

  private:
    struct State;
    static void holdGate(State& state, ParallelDecodePair& pair, const std::atomic_bool& cancelled,
                         ImageResourcePolicy& resourcePolicy);

    const std::shared_ptr<State> state_;
    const std::shared_ptr<ParallelDecodePair> pair_;
    const std::shared_ptr<std::atomic_bool> cancelled_;
    ImageResourcePolicy& resourcePolicy_;
};

} // namespace Licasa
