#pragma once

#include "media/motion/motion_photo_backend_interface.h"
#include "media/motion/motion_photo_frame.h"
#include "media/motion/motion_photo_playback_policy.h"
#include "media/photo_asset_probe.h"

#include <QObject>
#include <QSize>
#include <functional>
#include <memory>
#include <mutex>
#include <optional>

namespace Licasa {
// C++ integration boundary only: no QML registration or raw-range invokables.
// Constructing this controller creates no media objects. The policy must outlive
// it; all methods and destruction belong on its owning (GUI) thread. Call stop
// before navigation, hiding, editing or saving. Stop completion is asynchronous.
class MotionPhotoPlayback final : public QObject {
    Q_OBJECT
  public:
    using FrameReadyCallback = std::function<void(MotionPhotoFrameRaster)>;

    explicit MotionPhotoPlayback(MotionPhotoResourcePolicy& policy, QObject* parent = nullptr);
    ~MotionPhotoPlayback() override;

    void play(const PhotoAssetInfo& asset);
    void pause();
    void resume();
    void seek(qint64 milliseconds);
    // Pauses and shows the frame before (-1) or after (+1) the one on screen.
    // A request made while the previous one is still decoding is ignored.
    void step(int direction);
    void stop();
    void setFrameReadyCallback(FrameReadyCallback callback);

    bool active() const;
    bool playing() const;
    bool seekable() const;
    qint64 position() const;
    qint64 duration() const;
    QString error() const { return error_; }
    MotionPhotoFailure failure() const { return failure_; }
    // Explicit export operation only. No QVideoFrame/backend handle crosses this boundary.
    std::optional<MotionPhotoFrameRaster> captureCurrentFrame() const;

  signals:
    void changed();
    // Metadata only in this increment: no frame raster is copied or retained.
    void frameDecoded(const QSize& size, qint64 timestampUs);

  private:
    struct Session;
    void clear();
    void fail(MotionPhotoFailure failure, const QString& message);
    void startPreview(qint64 positionMs, qint64 targetUs, qint64 beforeUs, bool endTimes);
    void startStep(qint64 lookBackUs);
    void abandonPreview();
    // gate is the heavy-operation gate if the caller already holds it.
    void start(const PhotoAssetInfo& asset, quint64 generation, std::unique_lock<QMutex> gate = {});
    void pauseTransport();
    // Runs request(true) with the gate held, at once or when the decode that
    // holds it is done; request(false) if that takes too long. Neither once
    // wanted() says that a later press has taken the request back.
    void whenGateHeld(std::function<void(bool)> request, std::function<bool()> wanted = {},
                      int waitedMs = 0);
    void releaseGateIfIdle();
    void connectPlayerSignals(quint64 generation);
    void connectFrameSink(quint64 generation);
    void admitAndPlay();
    MotionPhotoResourcePolicy& policy_;
    std::unique_ptr<Session> session_;
    QString error_;
    MotionPhotoFailure failure_ = MotionPhotoFailure::None;
    quint64 generation_ = 0;
    qint64 pendingSeek_ = 0;
    bool seekQueued_ = false;
    quint64 resumeRequest_ = 0;
    FrameReadyCallback frameReadyCallback_;
};
} // namespace Licasa
