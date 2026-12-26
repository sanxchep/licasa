#pragma once

#include <QJsonObject>
#include <QList>
#include <QLocalServer>
#include <QObject>
#include <QStringList>
#include <QUrl>

namespace Licasa {

class WindowManager;
class ApplicationLifecycle;

struct LaunchOptions {
    QUrl initialUrl;
    bool background = false;
    QList<QUrl> additionalUrls; // Further files of the same launch; each gets its own window.
};

LaunchOptions parseLaunchOptions(const QStringList& arguments);
// Standalone: the running copy could not take a Snap launch, so this process shows the file in a
// window of its own and does not take over the background role.
enum class ForwardLaunchResult { NoInstance, Forwarded, Blocked, Standalone };
enum class LaunchPhase { Gui, BeforeGui };
// handedOver receives how many of the files the running copy took.
ForwardLaunchResult forwardLaunchToExistingInstance(const LaunchOptions& options,
                                                    LaunchPhase phase = LaunchPhase::Gui,
                                                    qsizetype* handedOver = nullptr);

class SingleInstanceServer final : public QObject {
    Q_OBJECT

  public:
    explicit SingleInstanceServer(WindowManager* windowManager, ApplicationLifecycle* lifecycle,
                                  QObject* parent = nullptr);

    bool start();
    void stop();

  private slots:
    void acceptPendingConnections();

  private:
    QJsonObject processPayload(const QByteArray& payload);

    WindowManager* windowManager_ = nullptr;
    ApplicationLifecycle* lifecycle_ = nullptr;
    QLocalServer server_;
};

} // namespace Licasa
