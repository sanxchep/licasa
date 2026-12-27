#include "platform/first_fullscreen_frame.h"

#include <QCoreApplication>
#include <QExposeEvent>
#include <QWindow>

#include <chrono>

namespace {

// A compositor that never confirms still gets the window drawn after this long.
constexpr std::chrono::milliseconds confirmationLimit{250};

} // namespace

FirstFullscreenFrame::FirstFullscreenFrame(QWindow* window) : QObject(window), window_(window)
{
    giveUp_.setSingleShot(true);
    giveUp_.setInterval(confirmationLimit);
    connect(&giveUp_, &QTimer::timeout, this, [this] {
        finish();
        if (window_->isExposed()) {
            QExposeEvent expose(QRegion(QRect(QPoint(), window_->size())));
            QCoreApplication::sendEvent(window_, &expose);
        }
    });
    window->installEventFilter(this);
}

void FirstFullscreenFrame::finish()
{
    giveUp_.stop();
    window_->removeEventFilter(this);
    deleteLater();
}

bool FirstFullscreenFrame::eventFilter(QObject* watched, QEvent* event)
{
    switch (event->type()) {
    case QEvent::Hide:
        finish();
        break;
    case QEvent::WindowStateChange:
        // Only the compositor's own answer is spontaneous.
        confirmed_ |= event->spontaneous() && window_->windowState() == Qt::WindowFullScreen;
        break;
    case QEvent::Expose:
        if (!window_->isExposed()) {
            break;
        }
        if (confirmed_) {
            finish();
            break;
        }
        if (!giveUp_.isActive()) {
            giveUp_.start();
        }
        return true;
    default:
        break;
    }
    return QObject::eventFilter(watched, event);
}
