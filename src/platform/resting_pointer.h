#pragma once

#include <QElapsedTimer>
#include <QObject>
#include <QPointF>

#include <optional>

class QMouseEvent;
class QNativeGestureEvent;
class QWheelEvent;
class QWindow;

// GNOME does not say where a resting pointer is after the window changed between full
// screen and floating. Clicks, wheel steps and pinches still carry their place in the old
// window, so they miss the photo or hit a button. Until the pointer moves again they go to
// the window's restingPointerTarget, if it has one. Install on the window.
class RestingPointer final : public QObject {
  public:
    using QObject::QObject;

    bool eventFilter(QObject* watched, QEvent* event) override;

  private:
    // A press that was sent to the target. Moves take it along from there.
    struct Press {
        QPointF place;
        std::optional<QPointF> reported;
    };

    void learnPlace();
    std::optional<QPointF> placeInstead(const QWindow* window) const;
    bool redirect(QWindow* window, QMouseEvent* event);
    bool redirect(QWindow* window, QWheelEvent* event) const;
    bool redirect(QWindow* window, QNativeGestureEvent* event) const;

    // Runs while the pointer's place is unknown.
    QElapsedTimer sinceSwitch_;
    std::optional<Press> press_;
};
