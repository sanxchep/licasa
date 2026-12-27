#include "platform/first_fullscreen_frame.h"
#include "platform/native_window_ops.h"
#include "platform/resting_pointer.h"
#include "platform/touchpad_pinch.h"
#include "platform/wayland_resize_guard.h"

#include <QAccessible>
#include <QGuiApplication>
#include <QMouseEvent>
#include <QNativeGestureEvent>
#include <QPointingDevice>
#include <QQmlComponent>
#include <QQmlEngine>
#include <QQuickItem>
#include <QQuickWindow>
#include <QSemaphore>
#include <QSignalSpy>
#include <QThread>
#include <QWheelEvent>
#include <QtTest>
#include <atomic>
#include <memory>
#include <optional>

// Stands in for Qt's private window class, which the resize guard knows by name.
namespace QtWaylandClient {
class QWaylandWindow : public QObject {
    Q_OBJECT
};
} // namespace QtWaylandClient

// A floating window with its photo's middle at (300, 200), and the pointer as GNOME reports it.
class PointerWindow final : public QWindow {
  public:
    PointerWindow()
    {
        resize(648, 432);
        setTarget("Qt.point(300, 200)");
        installEventFilter(new RestingPointer(this));
    }
    // With the type a QML property hands over.
    void setTarget(const QByteArray& value)
    {
        QQmlEngine engine;
        QQmlComponent component(&engine);
        component.setData("import QtQuick; QtObject { property var target: " + value + " }", {});
        const std::unique_ptr<QObject> object(component.create());
        QVERIFY2(object, qPrintable(component.errorString()));
        setProperty("restingPointerTarget", object->property("target"));
    }
    void appear()
    {
        show();
        QVERIFY(QTest::qWaitForWindowExposed(this));
    }
    void switchedSize()
    {
        QWindowStateChangeEvent event(Qt::WindowFullScreen);
        send(event);
    }
    void enter(QPointF place)
    {
        QEnterEvent event(place, place, mapToGlobal(place));
        send(event);
    }
    // These return where the window itself sees the event.
    QPointF mouse(QEvent::Type type, QPointF place, Qt::MouseButtons held = Qt::LeftButton,
                  Qt::MouseButton button = Qt::LeftButton)
    {
        QMouseEvent event(type, place, mapToGlobal(place),
                          type == QEvent::MouseMove ? Qt::NoButton : button, held, Qt::NoModifier);
        return send(event);
    }
    QPointF wheel(QPointF place)
    {
        QWheelEvent event(place, mapToGlobal(place), {}, {0, 120}, Qt::NoButton, Qt::NoModifier,
                          Qt::NoScrollPhase, false);
        return send(event);
    }
    QPointF gesture(Qt::NativeGestureType type, QPointF place, qreal value = 0)
    {
        QNativeGestureEvent event(type, QPointingDevice::primaryPointingDevice(), 2, place, place,
                                  mapToGlobal(place), value, {});
        return send(event);
    }

  protected:
    bool event(QEvent* event) override
    {
        if (event->isSinglePointEvent()) {
            const auto* pointer = static_cast<QSinglePointEvent*>(event);
            seen_.append(pointer->position());
            consistent_ = consistent_ && pointer->globalPosition() == mapToGlobal(seen_.last());
        }
        return QWindow::event(event);
    }

  private:
    QPointF send(QEvent& event)
    {
        seen_.clear();
        consistent_ = true;
        QSpontaneKeyEvent::setSpontaneous(&event);
        qApp->notify(this, &event);
        return seen_.size() == 1 && consistent_ ? seen_.first() : QPointF(-1, -1);
    }
    QList<QPointF> seen_;
    bool consistent_ = true;
};

// Counts the frames it is asked to draw while it opens in full screen.
class OpeningWindow final : public QWindow {
  public:
    int frames = 0;

    void open()
    {
        new FirstFullscreenFrame(this);
        show();
        QTRY_VERIFY(isExposed());
    }
    void confirm(Qt::WindowState state)
    {
        setWindowState(state);
        QWindowStateChangeEvent event(Qt::WindowNoState);
        QSpontaneKeyEvent::setSpontaneous(&event);
        qApp->notify(this, &event);
    }
    void askForFrame()
    {
        QExposeEvent event(QRegion(0, 0, width(), height()));
        QCoreApplication::sendEvent(this, &event);
    }

  protected:
    void exposeEvent(QExposeEvent*) override { ++frames; }
};

class AccessibilityControlsTest final : public QObject {
    Q_OBJECT
  private slots:
    void sliders_data()
    {
        QTest::addColumn<QString>("file");
        QTest::addColumn<QVariantMap>("initial");
        QTest::addColumn<QByteArray>("signal");
        QTest::newRow("editor adjustment") << QString("AdjustRow")
                                           << QVariantMap{{"label", "Exposure"},
                                                          {"value", 0.25},
                                                          {"from", -1.0},
                                                          {"to", 1.0},
                                                          {"keyboardStep", 0.1}}
                                           << QByteArray(SIGNAL(valueRequested(double)));
        QTest::newRow("settings value") << QString("ValueRow")
                                        << QVariantMap{{"title", "Opacity"},
                                                       {"value", 0.25},
                                                       {"from", -1.0},
                                                       {"to", 1.0},
                                                       {"step", 0.1}}
                                        << QByteArray(SIGNAL(valueChangedByUser(double)));
    }
    void sliders()
    {
        QFETCH(QString, file);
        QFETCH(QVariantMap, initial);
        QFETCH(QByteArray, signal);
        QQmlEngine engine;
        QQmlComponent component(
            &engine, QUrl::fromLocalFile(QStringLiteral(LICASA_SOURCE_DIR "/qml/components/") +
                                         file + ".qml"));
        std::unique_ptr<QObject> control(component.createWithInitialProperties(initial));
        QVERIFY2(control, qPrintable(component.errorString()));
        auto* slider = control->findChild<QObject*>(
            file == "AdjustRow" ? "adjustmentAccessibleSlider" : "settingsAccessibleSlider");
        // Before the fix the raw model value was exposed on the control itself.
        auto* accessible = QAccessible::queryAccessibleInterface(slider ? slider : control.get());
        QVERIFY(accessible);
        QCOMPARE(accessible->role(), QAccessible::Slider);
        QVERIFY(!accessible->text(QAccessible::Name).isEmpty());
        QVERIFY(accessible->state().focusable);
        auto* values = accessible->valueInterface();
        QVERIFY(values);
        QCOMPARE(values->currentValue().toDouble(), 25.0);
        QCOMPARE(values->minimumValue().toDouble(), -100.0);
        QCOMPARE(values->maximumValue().toDouble(), 100.0);
        QCOMPARE(values->minimumStepSize().toDouble(), 10.0);
        QSignalSpy requested(control.get(), signal.constData());
        QVERIFY(requested.isValid());
        auto* actions = accessible->actionInterface();
        QVERIFY(actions);
        actions->doAction(QAccessibleActionInterface::increaseAction());
        QCOMPARE(requested.count(), 1);
        QCOMPARE(requested.last().first().toDouble(), 0.35);
        actions->doAction(QAccessibleActionInterface::decreaseAction());
        QCOMPARE(requested.count(), 2);
        QCOMPARE(requested.last().first().toDouble(), 0.15);
        // Screen-reader actions must go through the same production request
        // signal as keyboard/pointer input, preserving the parent's binding.
        QCOMPARE(control->property("value").toDouble(), 0.25);
        // A direct AT-SPI value write must use the production request signal,
        // rather than replacing the model binding on the public edit value.
        values->setCurrentValue(40);
        QCOMPARE(requested.count(), 3);
        QCOMPARE(requested.last().first().toDouble(), 0.4);
        QCOMPARE(control->property("value").toDouble(), 0.25);
        QCOMPARE(values->currentValue().toDouble(), 25.0);
        QVERIFY(control->setProperty("value", 0.65));
        QCOMPARE(values->currentValue().toDouble(), 65.0);
        QCOMPARE(requested.count(), 3);
        if (file == "ValueRow") {
            QVERIFY(control->setProperty("subtitle", "Dark backdrop behind the image"));
            QCOMPARE(accessible->text(QAccessible::Description),
                     QString("Dark backdrop behind the image. Value in percent"));
        }
    }
    void fullscreenDesktop_data()
    {
        using Platform = NativeWindowOps::FullscreenPlatform;
        QTest::addColumn<QString>("qpa");
        QTest::addColumn<QString>("desktop");
        QTest::addColumn<int>("platform");
        QTest::newRow("GNOME") << QString("wayland") << QString("GNOME")
                               << int(Platform::GnomeWayland);
        QTest::newRow("Ubuntu GNOME")
            << QString("wayland-egl") << QString("ubuntu:GNOME") << int(Platform::GnomeWayland);
        QTest::newRow("KDE") << QString("wayland") << QString("KDE")
                             << int(Platform::NativeWayland);
        QTest::newRow("missing") << QString("wayland") << QString() << int(Platform::NativeWayland);
        QTest::newRow("partial token")
            << QString("wayland") << QString("notGNOME:ubuntu") << int(Platform::NativeWayland);
        QTest::newRow("XWayland") << QString("xcb") << QString("GNOME") << int(Platform::Other);
    }

    void fullscreenDesktop()
    {
        QFETCH(QString, qpa);
        QFETCH(QString, desktop);
        QFETCH(int, platform);
        QCOMPARE(int(NativeWindowOps::fullscreenPlatform(qpa, desktop)), platform);
    }

    void waylandResizeWaitsForTheFrameBeingDrawn_data()
    {
        QTest::addColumn<bool>("finishes");
        QTest::newRow("frame finishes") << true;
        QTest::newRow("frame is stuck") << false;
    }
    void waylandResizeWaitsForTheFrameBeingDrawn()
    {
        QFETCH(bool, finishes);
        QQuickWindow window;
        WaylandResizeGuard guard;
        qApp->installEventFilter(&guard);
        QExposeEvent exposed{QRegion()};
        QCoreApplication::sendEvent(&window, &exposed);

        QSemaphore drawing;
        std::atomic<bool> finished = false;
        std::unique_ptr<QThread> renderer(QThread::create([&] {
            emit window.beforeFrameBegin();
            drawing.release();
            if (finishes) {
                QThread::msleep(20);
                finished = true;
                emit window.afterFrameEnd();
            }
        }));
        renderer->start();
        drawing.acquire();
        QtWaylandClient::QWaylandWindow surface;
        std::optional<bool> ranAfterFrame;
        QMetaObject::invokeMethod(
            &surface, [&] { ranAfterFrame = finished.load(); }, Qt::QueuedConnection);
        QCoreApplication::processEvents();
        QVERIFY(renderer->wait());
        // A stuck frame must delay the resize only briefly, never block it.
        QCOMPARE(ranAfterFrame, std::optional<bool>(finishes));
    }

    void firstFrameWaitsForFullScreen()
    {
        OpeningWindow window;
        window.open();
        window.confirm(Qt::WindowNoState);
        window.askForFrame();
        QCOMPARE(window.frames, 0);

        window.confirm(Qt::WindowFullScreen);
        window.askForFrame();
        QVERIFY(window.frames > 0);
        window.frames = 0;
        window.askForFrame();
        QCOMPARE(window.frames, 1);
    }
    void firstFrameIsDrawnWithoutConfirmation()
    {
        OpeningWindow window;
        window.open();
        QCOMPARE(window.frames, 0);
        QTRY_COMPARE(window.frames, 1);
    }
    void clicksOfARestingPointerReachThePhoto()
    {
        const QPointF photo(300, 200);
        const QPointF inOldWindow(1280, 764);
        PointerWindow window;
        window.appear();
        QCOMPARE(window.mouse(QEvent::MouseMove, inOldWindow, Qt::NoButton), inOldWindow);
        window.switchedSize();

        // A double-click, and a wheel step.
        QCOMPARE(window.mouse(QEvent::MouseButtonPress, inOldWindow), photo);
        QCOMPARE(window.mouse(QEvent::MouseButtonRelease, inOldWindow, Qt::NoButton), photo);
        QCOMPARE(window.mouse(QEvent::MouseButtonPress, inOldWindow), photo);
        QCOMPARE(window.mouse(QEvent::MouseButtonDblClick, inOldWindow), photo);
        QCOMPARE(window.mouse(QEvent::MouseButtonRelease, inOldWindow, Qt::NoButton), photo);
        QCOMPARE(window.wheel(inOldWindow), photo);

        // A drag. Its first move reveals the pointer's real place, which must not count as moving.
        QCOMPARE(window.mouse(QEvent::MouseButtonPress, inOldWindow), photo);
        QCOMPARE(window.mouse(QEvent::MouseMove, QPointF(27, 336)), photo);
        QCOMPARE(window.mouse(QEvent::MouseMove, QPointF(39, 340)), photo + QPointF(12, 4));
        QCOMPARE(window.mouse(QEvent::MouseButtonPress, QPointF(39, 340),
                              Qt::LeftButton | Qt::RightButton, Qt::RightButton),
                 photo + QPointF(12, 4));
        QCOMPARE(window.mouse(QEvent::MouseButtonRelease, QPointF(39, 340), Qt::NoButton),
                 photo + QPointF(12, 4));
        QCOMPARE(window.mouse(QEvent::MouseMove, QPointF(40, 341), Qt::NoButton), QPointF(40, 341));
    }

    void pinchFollowsTheDistanceBetweenTheFingers()
    {
        const QPointF place(120, 80);
        PointerWindow window;
        auto* pinch = new TouchpadPinch(&window);
        window.installEventFilter(pinch);
        QSignalSpy steps(pinch, &TouchpadPinch::pinched);
        // Twice, because the second pinch must not go on from the first.
        for (int round = 0; round < 2; ++round) {
            steps.clear();
            qreal zoom = 1.0;
            window.gesture(Qt::BeginNativeGesture, place);
            for (int step = 0; step < 20; ++step) {
                window.gesture(Qt::ZoomNativeGesture, place, 0.1);
                zoom *= steps.last().at(1).toReal();
                QCOMPARE(steps.last().at(2).toBool(), step == 0);
            }
            QCOMPARE(steps.size(), 20);
            QCOMPARE(steps.last().at(0).toPointF(), place);
            QVERIFY(qAbs(zoom - 3.0) < 0.0001);
            for (int step = 0; step < 25; ++step) {
                window.gesture(Qt::ZoomNativeGesture, place, -0.1);
                zoom *= steps.last().at(1).toReal();
            }
            QVERIFY(qAbs(zoom - 0.5) < 0.0001);
            window.gesture(Qt::EndNativeGesture, place);
        }
    }
    void pinchOfARestingPointerReachesThePhoto()
    {
        const QPointF inOldWindow(1280, 764);
        PointerWindow window;
        window.appear();
        QCOMPARE(window.gesture(Qt::ZoomNativeGesture, inOldWindow, 0.1), inOldWindow);
        window.switchedSize();
        QCOMPARE(window.gesture(Qt::ZoomNativeGesture, inOldWindow, 0.1), QPointF(300, 200));
    }

    void pointerPlaceIsTrustedOnceTheSizeHasSettled_data()
    {
        QTest::addColumn<bool>("enters");
        QTest::newRow("moves") << false;
        QTest::newRow("enters") << true;
    }
    void pointerPlaceIsTrustedOnceTheSizeHasSettled()
    {
        QFETCH(bool, enters);
        const QPointF photo(300, 200);
        PointerWindow window;
        window.appear();
        window.switchedSize();
        const auto report = [&](QPointF place) {
            if (enters) {
                window.enter(place);
            } else {
                window.mouse(QEvent::MouseMove, place, Qt::NoButton);
            }
        };
        // GNOME reports places in the shrinking window while it animates the change.
        report(QPointF(249, 253));
        QCOMPARE(window.wheel(QPointF(249, 253)), photo);
        QTest::qWait(260);
        QCOMPARE(window.wheel(QPointF(249, 253)), photo);
        report(QPointF(27, 336));
        QCOMPARE(window.wheel(QPointF(27, 336)), QPointF(27, 336));
        QCOMPARE(window.mouse(QEvent::MouseButtonPress, QPointF(27, 336)), QPointF(27, 336));
    }

    void pointerIsLeftAloneWhereItsPlaceIsKnown()
    {
        const QPointF place(1280, 764);
        PointerWindow window;
        // A window that appears in full screen changes its state as well.
        window.switchedSize();
        QCOMPARE(window.mouse(QEvent::MouseButtonPress, place), place);
        QCOMPARE(window.mouse(QEvent::MouseButtonRelease, place, Qt::NoButton), place);
        window.appear();
        // The press that causes the change ends where it began.
        QCOMPARE(window.mouse(QEvent::MouseButtonPress, place), place);
        window.switchedSize();
        QCOMPARE(window.mouse(QEvent::MouseButtonRelease, place, Qt::NoButton), place);
        // A question is open, which a guess must not answer.
        window.setTarget("undefined");
        QCOMPARE(window.mouse(QEvent::MouseButtonPress, place), place);
        QCOMPARE(window.wheel(place), place);
        // GNOME kept the release of the last press to move the window with it.
        window.setTarget("Qt.point(300, 200)");
        QCOMPARE(window.mouse(QEvent::MouseButtonPress, place), QPointF(300, 200));
        QCOMPARE(window.mouse(QEvent::MouseMove, QPointF(27, 336), Qt::NoButton), QPointF(27, 336));
    }

    void disabledSettingsSliderRejectsAccessibleEdits()
    {
        QQmlEngine engine;
        QQmlComponent component(&engine, QUrl::fromLocalFile(QStringLiteral(
                                             LICASA_SOURCE_DIR "/qml/components/ValueRow.qml")));
        std::unique_ptr<QObject> control(
            component.createWithInitialProperties({{"title", "Background opacity"},
                                                   {"subtitle", "Enable the top bar to adjust"},
                                                   {"value", 0.35},
                                                   {"enabled", false}}));
        QVERIFY2(control, qPrintable(component.errorString()));
        auto* slider = control->findChild<QObject*>("settingsAccessibleSlider");
        auto* accessible = QAccessible::queryAccessibleInterface(slider);
        QVERIFY(accessible);
        QVERIFY(accessible->state().readOnly);
        QVERIFY(!accessible->state().focusable);
        QCOMPARE(accessible->text(QAccessible::Description),
                 QString("Enable the top bar to adjust. Value in percent"));
        auto* actions = accessible->actionInterface();
        auto* values = accessible->valueInterface();
        QVERIFY(actions && values);
        QSignalSpy requested(control.get(), SIGNAL(valueChangedByUser(double)));
        actions->doAction(QAccessibleActionInterface::increaseAction());
        actions->doAction(QAccessibleActionInterface::decreaseAction());
        values->setCurrentValue(50);
        QCOMPARE(requested.size(), 0);
        QCOMPARE(values->currentValue().toInt(), 35);

        QVERIFY(control->setProperty("enabled", true));
        values->setCurrentValue(50);
        QCOMPARE(requested.size(), 1);
        QCOMPARE(requested.first().first().toDouble(), 0.5);
    }

    void readableValues_data()
    {
        QTest::addColumn<QString>("file");
        QTest::addColumn<double>("modelValue");
        QTest::addColumn<int>("spokenValue");
        for (const auto& file : {QString("AdjustRow"), QString("ValueRow")}) {
            for (const auto& value :
                 {std::pair(0.09999999999999999, 10), std::pair(-0.09999999999999999, -10),
                  std::pair(0.19999999999999998, 20), std::pair(-0.19999999999999998, -20),
                  std::pair(6.938893903907228e-18, 0), std::pair(-6.938893903907228e-18, 0),
                  std::pair(0.123456789, 12), std::pair(-1.0, -100), std::pair(1.0, 100)}) {
                const auto name = file + '-' + QString::number(value.first, 'g', 17);
                QTest::newRow(qPrintable(name)) << file << value.first << value.second;
            }
        }
    }
    void readableValues()
    {
        QFETCH(QString, file);
        QFETCH(double, modelValue);
        QFETCH(int, spokenValue);
        QQmlEngine engine;
        QQmlComponent component(
            &engine, QUrl::fromLocalFile(QStringLiteral(LICASA_SOURCE_DIR "/qml/components/") +
                                         file + ".qml"));
        const auto nameProperty = file == "AdjustRow" ? "label" : "title";
        std::unique_ptr<QObject> control(component.createWithInitialProperties(
            {{nameProperty, "Brightness"}, {"value", modelValue}, {"from", -1.0}, {"to", 1.0}}));
        QVERIFY2(control, qPrintable(component.errorString()));
        auto* slider = control->findChild<QObject*>(
            file == "AdjustRow" ? "adjustmentAccessibleSlider" : "settingsAccessibleSlider");
        QVERIFY(slider);
        auto* accessible = QAccessible::queryAccessibleInterface(slider);
        QVERIFY(accessible);
        QCOMPARE(accessible->valueInterface()->currentValue().toInt(), spokenValue);
        QCOMPARE(accessible->valueInterface()->currentValue().metaType().id(), QMetaType::Int);
        QCOMPARE(accessible->text(QAccessible::Description), QString("Value in percent"));
        // Pointer precision belongs to the edit model, independently of speech.
        QCOMPARE(control->property("value").toDouble(), modelValue);
    }
    void fractionalDisplayUsesWholeNamedUnits()
    {
        QQmlEngine engine;
        QQmlComponent component(&engine, QUrl::fromLocalFile(QStringLiteral(
                                             LICASA_SOURCE_DIR "/qml/components/ValueRow.qml")));
        std::unique_ptr<QObject> control(
            component.createWithInitialProperties({{"title", "Memory cache"},
                                                   {"subtitle", "Budget for decoded images"},
                                                   {"value", 8704.0},
                                                   {"from", 512.0},
                                                   {"to", 32768.0},
                                                   {"step", 128.0},
                                                   {"displayMultiplier", 1.0 / 1024},
                                                   {"displayDecimals", 2},
                                                   {"displaySuffix", " GiB"},
                                                   {"accessibleUnit", "MiB"}}));
        QVERIFY2(control, qPrintable(component.errorString()));
        auto* slider = control->findChild<QObject*>("settingsAccessibleSlider");
        QVERIFY(slider);
        auto* accessible = QAccessible::queryAccessibleInterface(slider);
        QCOMPARE(accessible->valueInterface()->currentValue().toDouble(), 8704.0);
        QCOMPARE(accessible->valueInterface()->minimumStepSize().toDouble(), 128.0);
        QCOMPARE(accessible->text(QAccessible::Description),
                 QString("Budget for decoded images. Value in MiB"));
        auto* valueText = control->findChild<QObject*>("valueRowValue");
        QVERIFY(valueText);
        QCOMPARE(valueText->property("text").toString(), QString("8.50 GiB"));
    }
    void adjustmentResetIsReachable()
    {
        QQmlEngine engine;
        QQmlComponent component(&engine, QUrl::fromLocalFile(QStringLiteral(
                                             LICASA_SOURCE_DIR "/qml/components/AdjustRow.qml")));
        std::unique_ptr<QObject> control(
            component.createWithInitialProperties({{"label", "Exposure"}, {"value", 0.25}}));
        QVERIFY2(control, qPrintable(component.errorString()));
        auto* reset = control->findChild<QQuickItem*>("adjustmentResetButton");
        QVERIFY(reset);
        QVERIFY(reset->activeFocusOnTab());
        auto* accessible = QAccessible::queryAccessibleInterface(reset);
        QCOMPARE(accessible->role(), QAccessible::Button);
        QCOMPARE(accessible->text(QAccessible::Name), QString("Reset Exposure"));
        QSignalSpy requested(control.get(), SIGNAL(valueRequested(double)));
        accessible->actionInterface()->doAction(QAccessibleActionInterface::pressAction());
        QCOMPARE(requested.count(), 1);
        QCOMPARE(requested.last().first().toDouble(), 0.0);
        QVERIFY(control->setProperty("value", 0.0));
        QVERIFY(!reset->isVisible());
    }
    void timelineUsesWholePercentWithoutChangingSeekPrecision()
    {
        QQmlEngine engine;
        QQmlComponent component(&engine, QUrl::fromLocalFile(QStringLiteral(
                                             LICASA_SOURCE_DIR "/qml/TemporalControls.qml")));
        std::unique_ptr<QObject> control(component.createWithInitialProperties(
            {{"hasTimeline", true}, {"canScrub", true}, {"position", 0.19999999999999998}}));
        QVERIFY2(control, qPrintable(component.errorString()));
        QAccessibleInterface* slider = nullptr;
        for (auto* child : control->findChildren<QQuickItem*>()) {
            auto* accessible = QAccessible::queryAccessibleInterface(child);
            if (accessible && accessible->role() == QAccessible::Slider) {
                slider = accessible;
                break;
            }
        }
        QVERIFY(slider);
        QCOMPARE(slider->valueInterface()->currentValue().toInt(), 20);
        QCOMPARE(slider->valueInterface()->minimumValue().toInt(), 0);
        QCOMPARE(slider->valueInterface()->maximumValue().toInt(), 100);
        QCOMPARE(slider->valueInterface()->minimumStepSize().toInt(), 2);
        QCOMPARE(slider->text(QAccessible::Description), QString("Position in percent"));
        QSignalSpy requested(control.get(), SIGNAL(seekRequested(double)));
        slider->actionInterface()->doAction(QAccessibleActionInterface::increaseAction());
        QCOMPARE(requested.count(), 1);
        QCOMPARE(requested.first().first().toDouble(), 0.19999999999999998 + 0.02);
        QCOMPARE(control->property("position").toDouble(), 0.19999999999999998);
    }
    void toggleStateAndAction()
    {
        QQmlEngine engine;
        QQmlComponent component(&engine, QUrl::fromLocalFile(QStringLiteral(
                                             LICASA_SOURCE_DIR "/qml/components/ToggleRow.qml")));
        std::unique_ptr<QObject> control(
            component.createWithInitialProperties({{"title", "Smooth motion"}, {"checked", true}}));
        QVERIFY2(control, qPrintable(component.errorString()));
        auto* accessible = QAccessible::queryAccessibleInterface(control.get());
        QVERIFY(accessible);
        QCOMPARE(accessible->role(), QAccessible::CheckBox);
        QVERIFY(accessible->state().checkable);
        QVERIFY(accessible->state().checked);
        QSignalSpy toggled(control.get(), SIGNAL(toggled(bool)));
        accessible->actionInterface()->doAction(QAccessibleActionInterface::toggleAction());
        QCOMPARE(toggled.count(), 1);
        QCOMPARE(toggled.first().first().toBool(), false);
        QVERIFY(control->property("checked").toBool());
    }
    void selectedButtonsExposeState()
    {
        QQmlEngine engine;
        QQmlComponent component(&engine, QUrl::fromLocalFile(QStringLiteral(
                                             LICASA_SOURCE_DIR "/qml/components/ActionChip.qml")));
        std::unique_ptr<QObject> control(component.createWithInitialProperties(
            {{"text", "PNG"}, {"checkable", true}, {"checked", true}}));
        QVERIFY2(control, qPrintable(component.errorString()));
        auto* accessible = QAccessible::queryAccessibleInterface(control.get());
        QVERIFY(accessible);
        QCOMPARE(accessible->text(QAccessible::Name), QString("PNG"));
        QVERIFY(accessible->state().checkable);
        QVERIFY(accessible->state().checked);
        QSignalSpy pressed(control.get(), SIGNAL(clicked()));
        accessible->actionInterface()->doAction(QAccessibleActionInterface::pressAction());
        QCOMPARE(pressed.count(), 1);
    }
};
int main(int argc, char** argv)
{
    QGuiApplication application(argc, argv);
    QAccessible::setActive(true);
    AccessibilityControlsTest test;
    return QTest::qExec(&test, argc, argv);
}
#include "tst_accessibility_controls.moc"
