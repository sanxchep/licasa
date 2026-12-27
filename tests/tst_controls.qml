import QtQuick
import QtTest
import "../qml/components"
import "../qml"
import "support"

// Settings rows, the settings menu and HDR settings.
Item {
    id: visualRoot
    width: 640
    height: 480

    QtObject {
        id: fakeBackgroundService
        property bool supported: true
        property bool enabled: false
        function setEnabled(value) { enabled = value }
    }

    ControlsTestCase {
        name: "Controls"

        Component {
            id: toggleComponent
            ToggleRow {
                width: 320
                title: "Toggle"
                subtitle: "The complete row is interactive"
                checked: false
            }
        }

        Component {
            id: valueRowComponent
            ValueRow {
                width: 320
                title: "Opacity"
                value: 0.5
                step: 0.1
            }
        }

        function test_toggleRespondsAcrossTheWholeRow() {
            const control = createControl(toggleComponent)
            const spy = createSpy(control, "toggled")
            verify(spy)

            mouseClick(control, 24, control.height / 2, Qt.LeftButton)
            compare(spy.count, 1)
            compare(spy.signalArguments[0][0], true)

            mouseClick(control, control.width - 20, control.height / 2, Qt.LeftButton)
            compare(spy.count, 2)
        }

        function test_settingsRowsKeepTextAndControlsInsideTheFocusBorder() {
            const toggle = createControl(toggleComponent)
            toggle.width = 260
            toggle.subtitle = "A longer description that wraps to another line"
            waitForRendering(toggle)
            const toggleFrame = findChild(toggle, "toggleRowFocusFrame")
            const toggleTitle = findChild(toggle, "toggleRowTitle")
            const toggleSubtitle = findChild(toggle, "toggleRowSubtitle")
            const toggleSwitch = findChild(toggle, "toggleRowSwitch")
            verify(toggleFrame && toggleTitle && toggleSubtitle && toggleSwitch)
            const titlePosition = toggleTitle.mapToItem(toggle, 0, 0)
            const subtitlePosition = toggleSubtitle.mapToItem(toggle, 0, 0)
            verify(titlePosition.y >= 8)
            verify(titlePosition.x >= 8)
            verify(subtitlePosition.y + toggleSubtitle.height <= toggleFrame.height - 8)
            verify(toggleSwitch.x + toggleSwitch.width <= toggleFrame.width - 8)

            const value = createControl(valueRowComponent)
            value.width = 260
            value.title = "Maximum working memory per image"
            value.subtitle = "Estimated per-image budget: 8.00 GiB"
            waitForRendering(value)
            const valueFrame = findChild(value, "valueRowFocusFrame")
            const valueTitle = findChild(value, "valueRowTitle")
            const valueSubtitle = findChild(value, "valueRowSubtitle")
            const valueControls = findChild(value, "valueRowControls")
            verify(valueFrame && valueTitle && valueSubtitle && valueControls)
            verify(valueTitle.y >= 8)
            verify(valueTitle.x >= 8)
            verify(valueTitle.lineCount >= 2)
            verify(!valueTitle.truncated)
            verify(valueSubtitle.y + valueSubtitle.height + 8 <= valueControls.y)
            verify(valueControls.y + valueControls.height <= valueFrame.height - 8)
        }

        function test_gnomeFullscreenOpacitySetting() {
            const menu = createControl(settingsMenuComponent)
            menu.smoothMotionEnabled = false
            menu.gnomeWayland = true
            menu.fullscreenOpacityEditable = false
            menu.fullscreenBackgroundOpacity = 0.35
            menu.panelOpen = true
            const toggle = findChild(menu, "gnomeTopBarRow")
            const row = findChild(menu, "fullscreenBackgroundOpacityRow")
            verify(toggle && row)
            verify(toggle.visible && !toggle.checked && !row.enabled)
            compare(row.subtitle, "Turn on Show GNOME top bar to adjust background opacity.")
            compare(row.formattedValue(), "35%")
            verify(toggle.y < row.y)
            const requested = createSpy(menu, "fullscreenBackgroundOpacityRequested")
            const choice = createSpy(menu, "showGnomeTopBarRequested")
            toggle.forceActiveFocus()
            keyClick(Qt.Key_Space)
            compare(choice.count, 1)
            compare(choice.signalArguments[0][0], true)
            menu.showGnomeTopBar = true
            verify(!row.enabled)
            menu.fullscreenOpacityEditable = true
            row.forceActiveFocus()
            keyClick(Qt.Key_Right)
            keyClick(Qt.Key_Home)
            keyClick(Qt.Key_End)
            compare(requested.count, 3)
            fuzzyCompare(requested.signalArguments[0][0], 0.40, 0.000001)
            compare(requested.signalArguments[1][0], 0)
            compare(requested.signalArguments[2][0], 1)
            menu.fullscreenOpacityEditable = false
            verify(toggle.activeFocus)
            keyClick(Qt.Key_Left)
            keyClick(Qt.Key_Home)
            keyClick(Qt.Key_End)
            compare(requested.count, 3)
            compare(row.formattedValue(), "35%")

            menu.panelOpen = true
            menu.gnomeWayland = false
            verify(!toggle.visible && !row.enabled)
            compare(row.subtitle, "Background opacity is unavailable in native Wayland fullscreen.")
            menu.fullscreenOpacityEditable = true
            verify(!toggle.visible && row.enabled)
        }

        function test_settingsRowsRespondToKeyboard() {
            const toggle = createControl(toggleComponent)
            const toggleSpy = createSpy(toggle, "toggled")
            toggle.forceActiveFocus()
            keyClick(Qt.Key_Space)
            compare(toggleSpy.count, 1)
            compare(toggleSpy.signalArguments[0][0], true)

            const value = createControl(valueRowComponent)
            const valueSpy = createSpy(value, "valueChangedByUser")
            value.forceActiveFocus()
            keyClick(Qt.Key_Right)
            compare(valueSpy.count, 1)
            fuzzyCompare(valueSpy.signalArguments[0][0], 0.6, 0.000001)
            keyClick(Qt.Key_Home)
            compare(valueSpy.signalArguments[1][0], 0)
        }

        function test_valueRowButtonsAndTrackEmitValues() {
            const control = createControl(valueRowComponent)
            const spy = createSpy(control, "valueChangedByUser")
            verify(spy)

            mouseClick(control, 21, control.height - 17, Qt.LeftButton)
            fuzzyCompare(spy.signalArguments[0][0], 0.4, 0.000001)

            mouseClick(control, control.width - 21, control.height - 17, Qt.LeftButton)
            fuzzyCompare(spy.signalArguments[1][0], 0.6, 0.000001)

            mouseClick(control, control.width / 2, control.height - 17, Qt.LeftButton)
            fuzzyCompare(spy.signalArguments[2][0], 0.5, 0.02)
        }

        function test_valueRowSupportsAdvancedNonUnitRanges() {
            const control = createControl(valueRowComponent)
            control.from = 0.25
            control.to = 2.0
            control.value = 1.0
            control.step = 0.25
            const spy = createSpy(control, "valueChangedByUser")

            mouseClick(control, control.width - 21, control.height - 17, Qt.LeftButton)
            fuzzyCompare(spy.signalArguments[0][0], 1.25, 0.000001)

            mouseClick(control, control.width / 2, control.height - 17, Qt.LeftButton)
            fuzzyCompare(spy.signalArguments[1][0], 1.125, 0.03)
        }

        function test_largeImageSettingUsesMemoryStepsAndGuidance() {
            const menu = createControl(settingsMenuComponent)
            menu.panelOpen = true
            menu.advancedOpen = true
            wait(0)

            const control = findChild(menu, "maximumImageMemoryControl")
            verify(control)
            const spy = createSpy(menu, "maximumImageMemoryMiBRequested")
            verify(spy)

            control.valueChangedByUser(2075)
            compare(spy.count, 1)
            compare(spy.signalArguments[0][0], 2048)
            verify(menu.estimatedLargeImageMemoryText().indexOf("GiB") >= 0)

            control.valueChangedByUser(384)
            compare(spy.signalArguments[1][0], 384)
            control.valueChangedByUser(32768)
            compare(spy.signalArguments[2][0], 32768)
        }

        function test_backgroundModeCanBeEnabledInSettings() {
            const menu = createControl(settingsMenuComponent)
            menu.panelOpen = true
            const row = findChild(menu, "backgroundServiceRow")
            verify(row)
            verify(!row.visible)

            fakeBackgroundService.enabled = false
            menu.backgroundModeManager = fakeBackgroundService
            menu.panelOpen = true
            verify(row.visible)
            verify(!row.checked)
            row.toggled(true)
            verify(fakeBackgroundService.enabled)
            verify(row.checked)
            row.toggled(false)
            verify(!fakeBackgroundService.enabled)
        }

        function test_aboutSectionShowsInstalledBuild() {
            const menu = createControl(settingsMenuComponent)
            menu.panelOpen = true
            const about = findChild(menu, "aboutSection")
            const releaseDate = findChild(menu, "aboutReleaseDate")
            verify(about)
            verify(releaseDate)

            menu.appVersion = "0.2.1"
            menu.releaseDate = "1 October 2026"
            compare(about.subtitle, "Version 0.2.1")
            compare(releaseDate.text, "Released 1 October 2026")
            compare(about.contentTopSpacing, 4)
        }

        function test_settingsFooterActionsUseSourceAndIssueLinks() {
            const menu = createControl(settingsMenuComponent)
            menu.panelOpen = true
            const about = findChild(menu, "aboutSection")
            const quit = findChild(menu, "quitLicasaButton")
            const source = findChild(menu, "viewSourceButton")
            const issue = findChild(menu, "reportIssueButton")
            verify(about && quit && source && issue)
            compare(quit.text, "Fully Quit Licasa")
            compare(quit.subtitle, "Closes the viewer and all Licasa background processes.")
            verify(quit.destructive)
            compare(source.text, "View Source")
            compare(issue.text, "Report a Bug / Fix / Suggestion")
            menu.smoothMotionEnabled = false
            menu.panelOpen = true
            const advanced = findChild(menu, "advancedSettingsButton")
            for (const expanded of [false, true]) {
                menu.advancedOpen = expanded
                wait(0)
                for (const action of [source, issue, quit]) {
                    compare(action.parent, about.parent)
                    compare(action.width, about.width)
                    verify(action.sectionStyle)
                    verify(action.visible)
                }
                verify(quit.y >= advanced.y + advanced.height)
                verify(source.y >= quit.y + quit.height)
                verify(issue.y >= source.y + source.height)
                verify(about.y >= issue.y + issue.height)
            }

            const quitSpy = createSpy(menu, "quitRequested")
            const linkSpy = createSpy(menu, "externalUrlRequested")
            quit.clicked()
            compare(quitSpy.count, 1)
            source.clicked()
            issue.clicked()
            compare(linkSpy.count, 2)
            compare(linkSpy.signalArguments[0][0].toString(),
                    "https://github.com/sanxchep/licasa")
            compare(linkSpy.signalArguments[1][0].toString(),
                    "https://github.com/sanxchep/licasa/issues/new")
        }

        function test_settingsBackdropFadesOutWithPanel() {
            const menu = createControl(settingsMenuComponent)
            const scrim = findChild(menu, "settingsScrim")
            verify(scrim)
            menu.panelOpen = true
            tryCompare(scrim, "opacity", 1, 400)
            menu.panelOpen = false
            wait(20)
            verify(scrim.visible)
            verify(scrim.opacity > 0)
            tryCompare(scrim, "visible", false, 400)

            menu.smoothMotionEnabled = false
            menu.panelOpen = true
            menu.panelOpen = false
            compare(scrim.visible, false)
        }

        function test_settingsPanelHasCloseControlAndFitsNarrowScreens() {
            const menu = createControl(settingsMenuComponent)
            const panel = findChild(menu, "settingsPanel")
            const closeButton = findChild(menu, "settingsCloseButton")
            const menuButton = findChild(menu, "settingsMenuButton")
            verify(panel && closeButton && menuButton)
            menu.panelOpen = true
            verify(closeButton.visible)
            verify(!menuButton.visible)
            mouseClick(closeButton, closeButton.width / 2, closeButton.height / 2,
                       Qt.LeftButton)
            compare(menu.panelOpen, false)
            tryCompare(panel, "visible", false, 400)

            menu.anchors.fill = null
            menu.width = 320
            menu.height = 480
            menu.panelOpen = true
            tryCompare(panel, "x", menu.width - panel.width - 20, 400)
            verify(panel.x >= 0)
            verify(panel.x + panel.width <= menu.width)
        }

        function test_longDescriptionsWrapAndGrowTheirRows() {
            const toggle = createControl(toggleComponent)
            toggle.width = 190
            toggle.subtitle = "This longer explanation must continue on a second line instead of being clipped."
            tryVerify(function() { return toggle.height > 58 })

            const valueRow = createControl(valueRowComponent)
            valueRow.width = 190
            valueRow.subtitle = "This longer slider explanation must wrap cleanly onto another line."
            tryVerify(function() { return valueRow.height > 72 })
        }
    }
}
