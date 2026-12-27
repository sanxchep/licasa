#include "platform/wayland_resize_guard.h"

#include <QDeadlineTimer>
#include <QEvent>
#include <QQuickWindow>
#include <QThread>

namespace {

// Longer than the 100 ms Qt itself may wait for the compositor inside a frame.
constexpr int frameWaitLimitMs = 250;

} // namespace

void WaylandResizeGuard::watch(QQuickWindow* window)
{
    if (watched_.contains(window)) {
        return;
    }
    watched_.insert(window);
    connect(window, &QObject::destroyed, this, [this, window] { watched_.remove(window); });
    connect(
        window, &QQuickWindow::beforeFrameBegin, window,
        [frames = frames_, window] {
            // A frame drawn on the window's own thread cannot overlap a resize.
            if (QThread::currentThread() != window->thread()) {
                const QMutexLocker lock(&frames->mutex);
                frames->drawing.insert(window);
            }
        },
        Qt::DirectConnection);
    connect(
        window, &QQuickWindow::afterFrameEnd, window,
        [frames = frames_, window] {
            const QMutexLocker lock(&frames->mutex);
            frames->drawing.remove(window);
            frames->finished.wakeAll();
        },
        Qt::DirectConnection);
}

bool WaylandResizeGuard::eventFilter(QObject* watched, QEvent* event)
{
    if (event->type() == QEvent::Expose) {
        // A window is exposed before its first frame.
        if (auto* window = qobject_cast<QQuickWindow*>(watched)) {
            watch(window);
        }
    } else if (event->type() == QEvent::MetaCall &&
               watched->inherits("QtWaylandClient::QWaylandWindow")) {
        // Qt applies a configure from a queued call. Which call it is cannot be
        // told from outside, so all of them wait; a redraw would have had to
        // wait for the same frame.
        const QDeadlineTimer deadline(frameWaitLimitMs);
        QMutexLocker lock(&frames_->mutex);
        while (!frames_->drawing.isEmpty() && frames_->finished.wait(&frames_->mutex, deadline)) {
        }
    }
    return false;
}
