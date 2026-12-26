#pragma once

#include <QObject>
#include <QTimer>

class QWindow;

// Holds the first frame of a window that opens in full screen until the compositor
// has confirmed that state. GNOME first configures such a window at its floating size
// and places a window only once: drawing for that size spends the placement, and the
// window later leaves full screen into the monitor's corner instead of its middle.
// Deletes itself once the first frame may be drawn.
class FirstFullscreenFrame final : public QObject {
  public:
    explicit FirstFullscreenFrame(QWindow* window);

  private:
    bool eventFilter(QObject* watched, QEvent* event) override;
    void finish();

    QWindow* const window_;
    QTimer giveUp_;
    bool confirmed_ = false;
};
