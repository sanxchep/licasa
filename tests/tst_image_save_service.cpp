#include "tst_image_save_service.h"

#include "app/application_settings.h"
#include "imaging/codec_plugins.h"
#include "imaging/image_resource_policy.h"

#include <QCoreApplication>
#include <QGuiApplication>
#include <QSettings>
#include <QTest>

#include <memory>

void ImageSaveServiceTest::initTestCase()
{
    QVERIFY(settingsDirectory_.isValid());
    QCoreApplication::setOrganizationName(QStringLiteral("LicasaTests"));
    QCoreApplication::setApplicationName(QStringLiteral("ImageResourcePolicyTests"));
    QSettings::setDefaultFormat(QSettings::IniFormat);
    QSettings::setPath(QSettings::IniFormat, QSettings::UserScope, settingsDirectory_.path());
    QSettings().clear();

    preferences_ = std::make_unique<Licasa::ViewerPreferences>();
    resourcePolicy_ = std::make_unique<Licasa::ImageResourcePolicy>(*preferences_);
}

int main(int argc, char** argv)
{
    Licasa::ImageResourcePolicy::initializeDecoderEnvironment();
    QGuiApplication application(argc, argv);
    Licasa::initializeImagePlugins();
    ImageSaveServiceTest test;
    return QTest::qExec(&test, argc, argv);
}
