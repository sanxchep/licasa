#include "platform/resting_pointer.h"

#include <QCoreApplication>
#include <QMouseEvent>
#include <QNativeGestureEvent>
#include <QVariant>
#include <QWheelEvent>
#include <QWindow>

namespace {

// GNOME animates the window between the two sizes for this long. The places it reports
// meanwhile belong to a window that is still growing or shrinking.
constexpr qint64 switchAnimationMs = 250;

void sendInstead(QWindow* window, QInputEvent* original, QInputEvent* redirected)
{
    redirected->setTimestamp(original->timestamp());
    QCoreApplication::sendEvent(window, redirected);
    original->setAccepted(redirected->isAccepted());
}

} // namespace

void RestingPointer::learnPlace()
{
    if (sinceSwitch_.isValid() && sinceSwitch_.hasExpired(switchAnimationMs)) {
        sinceSwitch_.invalidate();
    }
}

std::optional<QPointF> RestingPointer::placeInstead(const QWindow* window) const
{
    if (!sinceSwitch_.isValid()) {
        return std::nullopt;
    }
    const QVariant target = window->property("restingPointerTarget");
    return target.canConvert<QPointF>() ? std::optional(target.toPointF()) : std::nullopt;
}

bool RestingPointer::redirect(QWindow* window, QMouseEvent* event)
{
    if (event->type() == QEvent::MouseMove) {
        learnPlace();
        if (event->buttons() == Qt::NoButton) {
            // GNOME keeps the release of a press that became a window move.
            press_.reset();
        } else if (press_) {
            // The first move only shows where the pointer has been resting.
            press_->place += event->position() - press_->reported.value_or(event->position());
            press_->reported = event->position();
        }
    } else if (event->type() == QEvent::MouseButtonPress && event->buttons() == event->button()) {
        press_.reset();
        if (const auto place = placeInstead(window)) {
            press_ = Press{*place, std::nullopt};
        }
    }
    if (!press_) {
        return false;
    }

    const QPointF place = press_->place;
    if (event->buttons() == Qt::NoButton) {
        press_.reset();
    }
    QMouseEvent redirected(event->type(), place, place, window->mapToGlobal(place), event->button(),
                           event->buttons(), event->modifiers(), event->source(),
                           event->pointingDevice());
    sendInstead(window, event, &redirected);
    return true;
}

bool RestingPointer::redirect(QWindow* window, QWheelEvent* event) const
{
    const auto place = placeInstead(window);
    if (!place) {
        return false;
    }
    QWheelEvent redirected(*place, window->mapToGlobal(*place), event->pixelDelta(),
                           event->angleDelta(), event->buttons(), event->modifiers(),
                           event->phase(), event->inverted(), event->source(),
                           event->pointingDevice());
    sendInstead(window, event, &redirected);
    return true;
}

bool RestingPointer::redirect(QWindow* window, QNativeGestureEvent* event) const
{
    const auto place = placeInstead(window);
    if (!place) {
        return false;
    }
    QNativeGestureEvent redirected(event->gestureType(), event->pointingDevice(),
                                   event->fingerCount(), *place, *place,
                                   window->mapToGlobal(*place), event->value(), event->delta());
    sendInstead(window, event, &redirected);
    return true;
}

bool RestingPointer::eventFilter(QObject* watched, QEvent* event)
{
    // What is sent from here comes by again, but it is not spontaneous.
    if (!event->spontaneous()) {
        return false;
    }
    auto* window = static_cast<QWindow*>(watched);
    switch (event->type()) {
    case QEvent::WindowStateChange:
        // A window that only just appears is told the place when the pointer enters it.
        if (window->isExposed()) {
            sinceSwitch_.start();
        }
        return false;
    case QEvent::Enter:
        learnPlace();
        return false;
    case QEvent::MouseMove:
    case QEvent::MouseButtonPress:
    case QEvent::MouseButtonRelease:
    case QEvent::MouseButtonDblClick:
        return redirect(window, static_cast<QMouseEvent*>(event));
    case QEvent::Wheel:
        return redirect(window, static_cast<QWheelEvent*>(event));
    case QEvent::NativeGesture:
        return redirect(window, static_cast<QNativeGestureEvent*>(event));
    default:
        return false;
    }
}
