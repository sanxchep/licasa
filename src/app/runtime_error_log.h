#pragma once

#include <QMessageLogContext>
#include <QMutex>
#include <QString>
#include <QtGlobal>

namespace Licasa {

QString defaultRuntimeErrorLogPath();

// One per process, owned by main() and declared before the application object, so it is
// destroyed after the engine, image provider and services have joined their workers.
// handleMessage() takes no lifetime lock: destroy it only when no other thread can log.
class RuntimeErrorLog final {
  public:
    explicit RuntimeErrorLog(QString path = {});
    ~RuntimeErrorLog();

    RuntimeErrorLog(const RuntimeErrorLog&) = delete;
    RuntimeErrorLog& operator=(const RuntimeErrorLog&) = delete;

    QString path() const;

  private:
    static void handleMessage(QtMsgType type, const QMessageLogContext& context,
                              const QString& message);
    void append(QtMsgType type, const QString& message);

    QString path_;
    QMutex mutex_;
    QtMessageHandler previousHandler_ = nullptr;
    bool installed_ = false;
};

} // namespace Licasa
