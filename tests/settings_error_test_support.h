#pragma once

#include "app/application_settings.h"
#include "app/runtime_error_log.h"

#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QTemporaryDir>

#include <memory>

// Gives a test its own viewer and background settings with one path blocked, and
// a real error log, so it can count what a failed save leaves on disk.
class SettingsErrorTestSupport final : public QObject {
    Q_OBJECT

  public:
    ~SettingsErrorTestSupport() override { end(); }

    Q_INVOKABLE bool begin(const QString& operation)
    {
        end();
        preferences_.reset();
        background_.reset();
        directory_ = std::make_unique<QTemporaryDir>();
        if (!directory_->isValid()) {
            return false;
        }

        const auto format = QSettings::defaultFormat();
        const QSettings settingsRootProbe(format, QSettings::UserScope,
                                          QStringLiteral("SettingsRootProbe"));
        const QString previousSettingsRoot = QFileInfo(settingsRootProbe.fileName()).absolutePath();
        const QString previousOrganization = QCoreApplication::organizationName();
        config_ = qgetenv("XDG_CONFIG_HOME");
        snap_ = qgetenv("SNAP_NAME");
        const QString configRoot = directory_->filePath(QStringLiteral("config"));
        qputenv("XDG_CONFIG_HOME", configRoot.toUtf8());
        qunsetenv("SNAP_NAME");
        isolated_ = true;

        QCoreApplication::setOrganizationName(QStringLiteral("LicasaSettingsErrors"));
        QSettings::setPath(format, QSettings::UserScope, configRoot);
        settingsPath_ = QSettings().fileName();
        preferences_ = std::make_unique<Licasa::ViewerPreferences>(this);
        background_ = std::make_unique<Licasa::BackgroundModeManager>(this);
        QSettings::setPath(format, QSettings::UserScope, previousSettingsRoot);
        QCoreApplication::setOrganizationName(previousOrganization);

        blocker_ = operation == QStringLiteral("background")
                       ? QDir(configRoot).filePath(QStringLiteral("autostart"))
                       : settingsPath_;
        if (operation == QStringLiteral("background")) {
            if (!QDir().mkpath(configRoot)) {
                return false;
            }
            QFile file(blocker_);
            if (!file.open(QIODevice::WriteOnly) ||
                file.write(startupSentinel) != startupSentinel.size()) {
                return false;
            }
        } else if (!QDir().mkpath(blocker_)) {
            // A directory in place of the settings file makes the write fail
            // even when running the tests as root.
            return false;
        }

        log_ = std::make_unique<Licasa::RuntimeErrorLog>(
            directory_->filePath(QStringLiteral("state/errors.log")));
        return !log_->path().isEmpty();
    }

    Q_INVOKABLE void end()
    {
        log_.reset();
        if (isolated_) {
            restoreEnvironment("XDG_CONFIG_HOME", config_);
            restoreEnvironment("SNAP_NAME", snap_);
            isolated_ = false;
        }
    }

    Q_INVOKABLE QObject* preferences() const { return preferences_.get(); }
    Q_INVOKABLE QObject* background() const { return background_.get(); }

    Q_INVOKABLE bool blockerIntact() const
    {
        if (blocker_ == settingsPath_) {
            return QFileInfo(blocker_).isDir();
        }
        QFile file(blocker_);
        return file.open(QIODevice::ReadOnly) && file.readAll() == startupSentinel;
    }

    Q_INVOKABLE QStringList diagnostics(const QString& message) const
    {
        QFile file(log_->path());
        QStringList matches;
        if (file.open(QIODevice::ReadOnly)) {
            const QString suffix = QStringLiteral(" WARNING ") + message;
            for (const auto& line : QString::fromUtf8(file.readAll()).split(QLatin1Char('\n'))) {
                if (line.endsWith(suffix)) {
                    matches.append(line);
                }
            }
        }
        return matches;
    }

  private:
    inline static const QByteArray startupSentinel{"startup sentinel"};

    static void restoreEnvironment(const char* name, const QByteArray& value)
    {
        if (value.isNull()) {
            qunsetenv(name);
        } else {
            qputenv(name, value);
        }
    }

    bool isolated_ = false;
    QByteArray config_;
    QByteArray snap_;
    std::unique_ptr<QTemporaryDir> directory_;
    QString settingsPath_;
    QString blocker_;
    std::unique_ptr<Licasa::ViewerPreferences> preferences_;
    std::unique_ptr<Licasa::BackgroundModeManager> background_;
    std::unique_ptr<Licasa::RuntimeErrorLog> log_;
};
