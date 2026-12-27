#pragma once

#include <QObject>
#include <QPointF>

// Reports a touchpad pinch on a window step by step. It watches the window rather than the
// photo in it: a floating window shrinks with the photo, and the pinch has to go on when
// that leaves the pointer outside. Install on the window.
class TouchpadPinch final : public QObject {
    Q_OBJECT

  public:
    using QObject::QObject;

    bool eventFilter(QObject* watched, QEvent* event) override;

  signals:
    // How much further apart the fingers are than at the previous step.
    void pinched(QPointF position, qreal factor, bool started);

  private:
    // The distance between the fingers, as a multiple of where they began.
    qreal spread_ = 1.0;
    bool started_ = false;
};
