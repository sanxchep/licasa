#pragma once

#include <QMutex>
#include <QObject>
#include <QSet>
#include <QWaitCondition>

#include <memory>

class QQuickWindow;

// Qt holds a Wayland resize back while a frame is being drawn only for windows
// with client-side decorations (6.4 and 6.8). Without them the new size can be
// acknowledged just before the old-sized frame is committed, and GNOME then
// places a full-screen window as if it were still small. Install on the
// application: queued calls to Wayland windows wait for frames being drawn.
class WaylandResizeGuard final : public QObject {
  public:
    using QObject::QObject;

    bool eventFilter(QObject* watched, QEvent* event) override;

  private:
    void watch(QQuickWindow* window);

    struct Frames {
        QMutex mutex;
        QWaitCondition finished;
        QSet<const QObject*> drawing;
    };
    // Shared with the signal handlers, which run on the render threads.
    const std::shared_ptr<Frames> frames_ = std::make_shared<Frames>();
    QSet<const QObject*> watched_;
};
