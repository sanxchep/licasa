#pragma once

#include <QElapsedTimer>
#include <QJsonObject>
#include <QObject>
#include <QString>
#include <QTimer>

#include <memory>

namespace Licasa {

class BackgroundModeManager;
class WindowManager;

// A visible window always keeps the process. A hidden one leaves when background mode is off, or
// when an update or removal has replaced the Snap revision it runs from.
constexpr bool hiddenInstanceShouldExit(int visibleWindows, bool backgroundEnabled, bool superseded)
{
    return visibleWindows == 0 && (!backgroundEnabled || superseded);
}

class ApplicationLifecycle final : public QObject {
    Q_OBJECT
    Q_PROPERTY(bool prepared READ prepared NOTIFY stateChanged)

  public:
    // Without a background mode manager the process leaves as soon as it has no visible window.
    ApplicationLifecycle(BackgroundModeManager* backgroundModeManager, WindowManager* windowManager,
                         QObject* parent = nullptr);
    ~ApplicationLifecycle() override;

    QJsonObject status() const;
    QJsonObject command(const QString& operation);
    bool launchAllowed() const;
    bool prepared() const;

  signals:
    void stateChanged();
    void exitRequested();

  private:
    void observeState();
    void requestQuit();
    void beginExit();
    void installTerminationBridge();
    struct TerminationBridge;

    BackgroundModeManager* backgroundModeManager_ = nullptr;
    WindowManager* windowManager_ = nullptr;
    QElapsedTimer clock_;
    QTimer hiddenTimer_;
    QTimer prepareTimer_;
    std::unique_ptr<TerminationBridge> terminationBridge_;
    QString snapDirectory_;
    bool prepared_ = false;
    bool stopping_ = false;
    qint64 prepareDeadlineMs_ = -1;
};

} // namespace Licasa
