#include "platform/touchpad_pinch.h"

#include <QGuiApplication>
#include <QNativeGestureEvent>
#include <QWindow>

bool TouchpadPinch::eventFilter(QObject* watched, QEvent* event)
{
    if (event->type() != QEvent::NativeGesture) {
        return QObject::eventFilter(watched, event);
    }
    const auto* gesture = static_cast<QNativeGestureEvent*>(event);
    if (gesture->gestureType() == Qt::BeginNativeGesture ||
        gesture->gestureType() == Qt::EndNativeGesture) {
        spread_ = 1.0;
        started_ = false;
        return false;
    }
    if (gesture->gestureType() != Qt::ZoomNativeGesture) {
        return false;
    }

    // Wayland and X11 report the spread since the start, and Qt passes on the difference to
    // the previous one. Qt Quick's PinchHandler multiplies these, which zooms too far.
    const qreal spread = spread_ + gesture->value();
    if (spread > 0.0) {
        const qreal factor = spread / spread_;
        spread_ = spread;
        const bool started = !started_;
        started_ = true;
        // On X11 the place in the window is from before its last change of size. The place on
        // the screen is right, but Wayland does not know that one.
        const auto* window = qobject_cast<QWindow*>(watched);
        const bool x11 = window && QGuiApplication::platformName() == QLatin1String("xcb");
        emit pinched(x11 ? window->mapFromGlobal(gesture->globalPosition()) : gesture->position(),
                     factor, started);
    }
    event->accept();
    return true;
}
