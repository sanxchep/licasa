import QtQuick
import QtTest
import "../qml/components"
import "../qml"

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

    TestCase {
        id: testCase
        name: "Controls"
        when: windowShown

    Component {
        id: signalSpyComponent
        SignalSpy {}
    }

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

    Component {
        id: settingsMenuComponent
        FullscreenSideMenu {
            width: 640
            height: 480
            fullscreen: true
            maximumImageMemoryMiB: 8192
            minimumImageMemoryMiB: 384
            maximumImageMemoryLimitMiB: 32768
        }
    }

    Component {
        id: editorSidePanelComponent
        EditorSidePanel {
            width: 640
            height: 480
            hasImage: true
            panelOpen: false
        }
    }

    Component {
        id: adjustRowComponent
        AdjustRow {
            width: 300
            label: "Exposure"
            value: 0.0
        }
    }

    Component {
        id: editorNumberComponent
        EditorNumber {
            id: testNumber
            width: 100
            label: "Test number"
            value: 25
            minimum: -100
            maximum: 100
            decimals: 1
            property int shortcutsTriggered: 0
            Shortcut { sequence: "1"; onActivated: testNumber.shortcutsTriggered++ }
            onValueRequested: function(v) { value = v }
        }
    }

    Component {
        id: adjustHistoryComponent
        EditorAdjustContent {
            width: 320
            property EditorSession session: EditorSession {}
            exposure: session.exposure
            contrast: session.contrast
            highlights: session.highlights
            shadows: session.shadows
            saturation: session.saturation
            vibrance: session.vibrance
            warmth: session.warmth
            tint: session.tint
            sharpen: session.sharpen
            blur: session.blur
            vignette: session.vignette
            onInteractionStarted: session.beginInteraction()
            onInteractionFinished: session.finishInteraction()
            onExposureRequested: function(v) { session.setAdjustment("exposure", v) }
        }
    }

    Component {
        id: exportContentComponent
        EditorExportContent {
            width: 320
            exportFormat: "png"
            exportScale: 1
            exportQuality: 95
            unscaledWidth: 997
            unscaledHeight: 613
            outputWidth: Math.max(1, Math.round(unscaledWidth * exportScale))
            outputHeight: Math.max(1, Math.round(unscaledHeight * exportScale))
            saveStatus: ""
            buttonMotionDuration: 0
            onExportScaleRequested: function(v) { exportScale = v }
            onExportQualityRequested: function(v) { exportQuality = v }
            onSettingRequested: function(name, v) {
                const next = Object.assign({}, exportSettings)
                next[name] = v
                exportSettings = next
            }
        }
    }

    Component {
        id: actionChipComponent
        ActionChip { text: "Apply" }
    }

    Component {
        id: headerButtonComponent
        HeaderButton {
            width: 90
            height: 34
            text: "Reset"
        }
    }

    Component {
        id: temporalControlsComponent

        TemporalControls {
            width: 500
            height: 58
            hasTimeline: true
            playing: true
            canScrub: true
            currentFrame: 2
            frameCount: 5
            position: 0.5
        }
    }

    Component {
        id: overlayComponent
        OverlayControls {
            width: 500
            height: 360
            appVisible: true
            fullScreenMode: true
            hasImage: true
            windowedCloseButtonX: 440
            windowedCloseButtonY: 12
        }
    }

    Component {
        id: infoOverlaysComponent
        InfoOverlays {
            width: 640
            height: 480
            fullScreenMode: true
            infoOverlayEnabled: true
            compareOriginal: true
            imageReady: true
            limitedToPreview: false
            currentFileName: "photo.png"
            imageWidth: 1920
            imageHeight: 1080
            currentScale: 0.5
        }
    }

    Component {
        id: notificationCenterComponent

        NotificationCenter {
            width: 500
            height: 360
            appVisible: true
            fullScreenMode: true
        }
    }

    Component {
        id: imageViewportComponent
        ImageViewport {
            width: 320
            height: 240
            fullScreenMode: false
            fullscreenBackdropOpacity: 0.7
            transparencyCheckerboardEnabled: true
            transparencyCheckerboardOpacity: 0.6
            windowedTransparencyCheckerboardEnabled: true
            windowedTransparencyOpacity: 0.55
            hasImage: true
            imageX: 0
            imageY: 0
            imageWidth: 1240
            imageHeight: 1248
            currentScale: 0.2
            providerSource: Qt.resolvedUrl("../assets/licasa.png").toString()
            previewPhase: true
            rawFastPhase: false
            rawPreviewFirst: false
            previewSourceWidth: 320
            previewSourceHeight: 240
            fullScreenWheelSensitivity: 1.0015
            windowedWheelSensitivity: 1.0009
            maxWheelDeltaPerEvent: 120
            interactionBlocked: false
            function acceptsDroppedUrl(url: url): bool {
                return testFormatSupport.canOpen(url)
            }
        }
    }

    Component {
        id: animatedViewportComponent

        ImageViewport {
            width: 640
            height: 480
            fullScreenMode: true
            fullscreenBackdropOpacity: 0.7
            transparencyCheckerboardEnabled: false
            transparencyCheckerboardOpacity: 0.7
            windowedTransparencyCheckerboardEnabled: false
            windowedTransparencyOpacity: 0.7
            hasImage: imageStatus === Image.Ready
            imageX: 160
            imageY: 120
            imageWidth: 320
            imageHeight: 240
            currentScale: 1.0
            providerSource: Qt.resolvedUrl(
                "test-assets/animated/gif/standard-transparent-320x240.gif"
            ).toString()
            previewPhase: false
            rawFastPhase: false
            rawPreviewFirst: false
            previewSourceWidth: 640
            previewSourceHeight: 480
            animatedSource: Qt.resolvedUrl(
                "test-assets/animated/gif/standard-transparent-320x240.gif"
            )
            animatedPlaybackActive: true
            Component.onCompleted: {
                animationController = testAnimationService.createController(this)
                animationController.source = animatedSource
                animationController.active = true
            }
            animationSpeed: 1.0
            smoothScalingEnabled: true
            mipmapScalingEnabled: true
            pixelAlignedRenderingEnabled: true
            devicePixelRatio: 1.0
            fullScreenWheelSensitivity: 1.0015
            windowedWheelSensitivity: 1.0009
            maxWheelDeltaPerEvent: 120
            interactionBlocked: false
        }
    }

    function test_imageViewportFileDrop_data() {
        return [
            { tag: "supported first URL", files: ["licasa.png", "unsupported.txt"], accepted: true },
            { tag: "unsupported first URL", files: ["unsupported.txt", "licasa.png"], accepted: false },
            { tag: "plain text", files: [], accepted: false }
        ]
    }

    function test_imageViewportFileDrop(data) {
        const viewport = createTemporaryObject(imageViewportComponent, visualRoot)
        verify(viewport)
        const spy = createTemporaryObject(signalSpyComponent, viewport, {
            target: viewport, signalName: "openUrlRequested"
        })
        verify(spy.valid)

        const urls = data.files.map(name => Qt.resolvedUrl("../assets/" + name))
        compare(testDrop.send(viewport, urls), data.accepted)
        compare(spy.count, data.accepted ? 1 : 0)
        if (data.accepted)
            compare(spy.signalArguments[0][0].toString(), urls[0].toString())
    }

    Component {
        id: scrollBarCompositionComponent

        Item {
            width: 180
            height: 220

            property alias flickable: testFlickable
            property alias scrollBar: testScrollBar

            Flickable {
                id: testFlickable
                width: 150
                height: parent.height
                contentWidth: width
                contentHeight: 1000
                boundsBehavior: Flickable.StopAtBounds

                Rectangle {
                    width: testFlickable.width
                    height: testFlickable.contentHeight
                    color: "#202020"
                }
            }

            InteractiveScrollBar {
                id: testScrollBar
                anchors.right: parent.right
                height: parent.height
                flickable: testFlickable
            }
        }
    }

    Component {
        id: cropOverlayComponent
        CropOverlay {
            width: 640
            height: 480
            active: true
            imageX: 100
            imageY: 100
            imageWidth: 400
            imageHeight: 200
            cropX: 0.25
            cropY: 0.25
            cropWidth: 0.5
            cropHeight: 0.5
        }
    }

    Component {
        id: editorCropCompositionComponent

        Item {
            width: 1000
            height: 700

            property alias cropOverlay: cropOverlay
            property alias editorPanel: editorPanel

            CropOverlay {
                id: cropOverlay
                anchors.fill: parent
                z: 1050
                active: true
                imageX: 480
                imageY: 120
                imageWidth: 400
                imageHeight: 300
                cropX: 0.1
                cropY: 0.1
                cropWidth: 0.8
                cropHeight: 0.8
            }

            EditorSidePanel {
                id: editorPanel
                anchors.fill: parent
                z: 1100
                panelOpen: true
                hasImage: true
                cropMode: true
                cropOutputWidth: 320
                cropOutputHeight: 240
            }
        }
    }

    Component {
        id: editorSessionComponent
        EditorSession {}
    }

    function createSpy(target, signalName) {
        const spy = createTemporaryObject(signalSpyComponent, testCase, {
            "target": target,
            "signalName": signalName
        })
        verify(spy)
        verify(spy.valid)
        return spy
    }

    function createControl(component) {
        const control = createTemporaryObject(component, visualRoot, { "x": 12, "y": 12 })
        verify(control)
        waitForRendering(control)
        return control
    }

    function cleanup() {
        testAnimationClock.endControl()
    }

    function advanceAnimations(milliseconds) {
        // Initialize newly started animations at the current clock before stepping.
        testAnimationClock.advanceMilliseconds(0)
        testAnimationClock.advanceMilliseconds(milliseconds)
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

    function test_timelineKeyboardUsesMediaControls() {
        const timeline = createControl(temporalControlsComponent)
        const stepSpy = createSpy(timeline, "stepRequested")
        const seekSpy = createSpy(timeline, "seekRequested")
        const previous = findChild(timeline, "temporalPreviousButton")
        const scrubber = findChild(timeline, "temporalScrubberMouse").parent
        verify(previous)
        verify(scrubber)

        previous.forceActiveFocus()
        verify(timeline.keyboardFocusWithin)
        keyClick(Qt.Key_Return)
        compare(stepSpy.count, 1)
        compare(stepSpy.signalArguments[0][0], -1)

        scrubber.forceActiveFocus()
        keyClick(Qt.Key_Right)
        compare(seekSpy.count, 1)
        fuzzyCompare(seekSpy.signalArguments[0][0], 0.52, 0.000001)
    }

    function test_cropKeyboardNudgesAndResizesSelection() {
        const crop = createControl(cropOverlayComponent)
        const spy = createSpy(crop, "cropRequested")
        crop.keyboardAdjust(1, 0, false)
        compare(spy.count, 1)
        fuzzyCompare(spy.signalArguments[0][0], 0.28, 0.000001)
        fuzzyCompare(spy.signalArguments[0][2], 0.5, 0.000001)

        crop.keyboardAdjust(1, 0, true)
        compare(spy.count, 2)
        verify(spy.signalArguments[1][2] > 0.5)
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

    function test_drawerContentsAreDeferredUntilFirstOpen_data() {
        return [{ tag: "settings", editor: false }, { tag: "editor", editor: true }]
    }

    function test_drawerContentsAreDeferredUntilFirstOpen(data) {
        const drawer = createControl(data.editor ? editorSidePanelComponent : settingsMenuComponent)
        const loader = findChild(drawer, data.editor ? "editorContent" : "settingsContent")
        verify(loader)
        compare(loader.item, null)
        const name = data.editor ? "editorExposureControl" : "maximumImageMemoryControl"
        compare(findChild(drawer, name), null)
        if (data.editor) drawer.exposure = 0.75
        else drawer.maximumImageMemoryMiB = 4096
        drawer.panelOpen = true
        const control = findChild(drawer, name)
        verify(control)
        compare(control.value, data.editor ? 0.75 : 4096)
        const content = loader.item
        drawer.panelOpen = false
        if (data.editor) drawer.exposure = -0.25
        else drawer.maximumImageMemoryMiB = 2048
        drawer.panelOpen = true
        compare(loader.item, content)
        compare(control.value, data.editor ? -0.25 : 2048)
        const spy = createSpy(drawer, data.editor ? "exposureRequested" : "maximumImageMemoryMiBRequested")
        if (data.editor) control.commitValue(0.5)
        else control.valueChangedByUser(3072)
        compare(spy.count, 1)
        compare(spy.signalArguments[0][0], data.editor ? 0.5 : 3072)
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

        menu.currentImageMegapixels = 240
        menu.currentImageLimitedToPreview = true
        compare(menu.currentImageMegapixelsText(), "240 MP")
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

    function test_closedDrawersFollowFullscreenResizeWithoutSliding() {
        const menu = createControl(settingsMenuComponent)
        const settingsPanel = findChild(menu, "settingsPanel")
        verify(settingsPanel)
        compare(settingsPanel.x, 664)

        menu.anchors.fill = null
        menu.width = 960
        compare(settingsPanel.x, 984)

        menu.panelOpen = true
        tryCompare(settingsPanel, "x", menu.width - settingsPanel.width - 20, 400)
        menu.panelOpen = false
        tryCompare(settingsPanel, "x", menu.width + 24, 400)

        const editor = createControl(editorSidePanelComponent)
        const editorPanel = findChild(editor, "editorPanel")
        verify(editorPanel)
        compare(editorPanel.x, -editorPanel.width - 18)

        editor.anchors.fill = null
        editor.width = 1800
        compare(editorPanel.x, -editorPanel.width - 18)

        editor.panelOpen = true
        tryCompare(editorPanel, "x", editor.panelLeftMargin, 400)
        editor.panelOpen = false
        tryCompare(editorPanel, "x", -editorPanel.width - 18, 400)
    }

    function drawerControl(editor) {
        const control = createControl(editor ? editorSidePanelComponent : settingsMenuComponent)
        if (editor) {
            control.panelOpenChangedByUser.connect(function(open) { control.panelOpen = open })
        }
        return control
    }

    function test_oppositeDrawerLauncherSlidesAway_data() {
        return [{ tag: "edit-animated", editor: true, smooth: true },
                { tag: "settings-animated", editor: false, smooth: true },
                { tag: "edit-reduced-motion", editor: true, smooth: false },
                { tag: "settings-reduced-motion", editor: false, smooth: false }]
    }

    function test_imageInfoSlidesBelowEditor_data() {
        return [{ tag: "animated", smooth: true, filename: "photo.png" },
                { tag: "without-filename", smooth: true, filename: "" },
                { tag: "reduced-motion", smooth: false, filename: "photo.png" }]
    }

    function test_imageInfoSlidesBelowEditor(data) {
        const control = createControl(infoOverlaysComponent)
        testAnimationClock.beginControl()
        control.smoothMotionEnabled = data.smooth
        control.currentFileName = data.filename
        const details = findChild(control, "imageInfoDetails")
        const metrics = findChild(control, "imageMetrics")
        const badge = findChild(control, "originalPreviewBadge")
        const homeY = metrics.mapToItem(control, 0, 0).y
        verify(details.visible)
        control.editorPanelVisible = true
        if (data.smooth) {
            advanceAnimations(35)
            verify(details.hideProgress > 0 && details.hideProgress < 1)
            verify(metrics.mapToItem(control, 0, 0).y > homeY)
        }
        advanceAnimations(220)
        compare(details.visible, false)
        verify(metrics.mapToItem(control, 0, 0).y >= control.height)
        verify(badge.visible)
        compare(badge.mapToItem(control, 0, 0).y, 18)
        compare(control.infoOverlayEnabled, true)
        control.editorPanelVisible = false
        advanceAnimations(220)
        verify(details.hideProgress === 0)
        verify(details.visible)
        fuzzyCompare(metrics.mapToItem(control, 0, 0).y, homeY, 0.1)
    }

    function test_imageInfoSlideCanReverse() {
        const control = createControl(infoOverlaysComponent)
        testAnimationClock.beginControl()
        const details = findChild(control, "imageInfoDetails")
        control.editorPanelVisible = true
        advanceAnimations(35)
        verify(details.hideProgress > 0 && details.hideProgress < 1)
        control.editorPanelVisible = false
        advanceAnimations(220)
        verify(details.hideProgress === 0)
        verify(details.visible)
        control.infoOverlayEnabled = false
        control.editorPanelVisible = true
        advanceAnimations(220)
        verify(details.hideProgress === 1)
        control.editorPanelVisible = false
        advanceAnimations(220)
        verify(details.hideProgress === 0)
        compare(details.visible, false)
        control.infoOverlayEnabled = true
        control.fullScreenMode = false
        compare(details.visible, false)
        control.fullScreenMode = true
        control.imageReady = false
        compare(details.visible, false)
    }

    function test_oppositeDrawerLauncherSlidesAway(data) {
        const control = drawerControl(data.editor)
        testAnimationClock.beginControl()
        control.smoothMotionEnabled = data.smooth
        const button = findChild(control, data.editor ? "editorMenuButton" : "settingsMenuButton")
        verify(button)
        const homeX = button.x
        verify(button.visible)
        control.launcherBlocked = true
        compare(button.enabled, false)
        compare(button.activeFocusOnTab, false)
        compare(button.Accessible.ignored, true)
        if (data.smooth) {
            advanceAnimations(35)
            verify(button.hideProgress > 0 && button.hideProgress < 1)
            verify(data.editor ? button.x < homeX : button.x > homeX)
        }
        advanceAnimations(220)
        compare(button.visible, false)
        verify(data.editor ? button.x + button.width <= 0 : button.x >= control.width)
        control.anchors.fill = null
        control.width = 900
        verify(data.editor ? button.x + button.width <= 0 : button.x >= control.width)
        control.launcherBlocked = false
        advanceAnimations(220)
        verify(button.hideProgress === 0)
        verify(button.visible && button.enabled)
        fuzzyCompare(button.x, data.editor ? control.cornerControlMargin
            : control.width - control.cornerControlMargin - button.width, 0.1)
    }

    function test_drawersDismissUnhandledArrows_data() {
        const result = []
        for (const editor of [false, true]) {
            for (const key of [Qt.Key_Left, Qt.Key_Right, Qt.Key_Up, Qt.Key_Down])
                result.push({ tag: (editor ? "edit-" : "settings-") + key, editor: editor, key: key })
        }
        return result
    }

    function test_drawersDismissUnhandledArrows(data) {
        const control = drawerControl(data.editor)
        control.smoothMotionEnabled = false
        control.panelOpen = true
        const close = findChild(control, data.editor ? "editorCloseButton" : "settingsCloseButton")
        verify(close)
        close.forceActiveFocus()
        tryCompare(close, "activeFocus", true)
        keyClick(data.key)
        compare(control.panelOpen, false)
    }

    function test_drawersDismissOutsideClick_data() {
        return [{ tag: "edit", editor: true }, { tag: "settings", editor: false }]
    }

    function test_drawersDismissOutsideClick(data) {
        const control = drawerControl(data.editor)
        control.smoothMotionEnabled = false
        control.panelOpen = true
        const panel = findChild(control, data.editor ? "editorPanel" : "settingsPanel")
        mouseClick(control, panel.x + 6, panel.y + 50, Qt.LeftButton)
        compare(control.panelOpen, true)
        mouseClick(control, data.editor ? control.width - 50 : 50, 120, Qt.LeftButton)
        compare(control.panelOpen, false)
    }

    function test_drawerSlidersKeepArrowInteraction_data() {
        return [{ tag: "edit", editor: true }, { tag: "settings", editor: false }]
    }

    function test_drawerSlidersKeepArrowInteraction(data) {
        const control = drawerControl(data.editor)
        control.smoothMotionEnabled = false
        control.panelOpen = true
        const slider = findChild(control, data.editor ? "adjustmentAccessibleSlider" : "settingsAccessibleSlider")
        verify(slider)
        const spy = createSpy(slider.parent, data.editor ? "valueRequested" : "valueChangedByUser")
        slider.forceActiveFocus()
        tryCompare(slider, "activeFocus", true)
        keyClick(Qt.Key_Right)
        compare(spy.count, 1)
        compare(control.panelOpen, true)
    }

    function test_drawerStaysVisibleUntilClosingAnimationFinishes_data() {
        return [{ tag: "edit", editor: true }, { tag: "settings", editor: false }]
    }

    function test_drawerStaysVisibleUntilClosingAnimationFinishes(data) {
        const control = drawerControl(data.editor)
        testAnimationClock.beginControl()
        control.panelOpen = true
        const panel = findChild(control, data.editor ? "editorPanel" : "settingsPanel")
        advanceAnimations(220)
        verify(panel.revealProgress === 1)
        control.panelOpen = false
        verify(control.panelVisible)
        advanceAnimations(35)
        verify(control.panelVisible)
        advanceAnimations(220)
        compare(control.panelVisible, false)
    }

    function test_scrollBarHandleDragsTheFlickable() {
        const composition = createControl(scrollBarCompositionComponent)
        compare(composition.flickable.contentY, 0)

        mouseDrag(composition.scrollBar, 8, 20, 0, 120, Qt.LeftButton)

        verify(composition.flickable.contentY > 300)
        verify(composition.flickable.contentY
            <= composition.flickable.contentHeight - composition.flickable.height)
    }

    function typeNumber(input, text) {
        input.forceActiveFocus()
        tryCompare(input, "activeFocus", true)
        input.selectAll()
        keyClick(Qt.Key_Backspace)
        for (let i = 0; i < text.length; ++i) keyClick(text[i])
        compare(input.text, text)
    }

    function visualChild(item, name) {
        if (!item || item.children === undefined) return null
        if (item.objectName === name) return item
        for (let i = 0; i < item.children.length; ++i) {
            const found = visualChild(item.children[i], name)
            if (found) return found
        }
        return null
    }

    function test_numericEntryBoundsAndInvalidText_data() {
        return [
            { tag: "signed-decimal", text: "-12.5", expected: -12.5 },
            { tag: "positive-sign", text: "+12.5", expected: 12.5 },
            { tag: "upper-bound", text: "999", expected: 100 },
            { tag: "lower-bound", text: "-999", expected: -100 },
            { tag: "round-precision", text: "12.345", expected: 12.3 },
            { tag: "empty", text: "", expected: 25 },
            { tag: "partial", text: "-", expected: 25 },
            { tag: "not-number", text: "NaN", expected: 25 },
            { tag: "partial-number", text: "12abc", expected: 25 },
            { tag: "exponent", text: "1e3", expected: 25 }
        ]
    }

    function test_numericEntryBoundsAndInvalidText(data) {
        const input = createControl(editorNumberComponent)
        const spy = createSpy(input, "valueRequested")
        typeNumber(input, data.text)
        compare(input.value, 25)
        compare(input.shortcutsTriggered, 0)
        keyClick(Qt.Key_Return)
        compare(input.value, data.expected)
        compare(input.text, String(data.expected))
        compare(spy.count, data.expected === 25 ? 0 : 1)
        keyClick(Qt.Key_Return)
        visualRoot.forceActiveFocus()
        compare(spy.count, data.expected === 25 ? 0 : 1)
    }

    function test_numericEntryEscapeBlurAndExternalReset() {
        const input = createControl(editorNumberComponent)
        const spy = createSpy(input, "valueRequested")
        typeNumber(input, "47.5")
        keyClick(Qt.Key_Escape)
        compare(input.text, "25")
        compare(spy.count, 0)
        typeNumber(input, "37.5")
        visualRoot.forceActiveFocus()
        compare(input.value, 37.5)
        compare(spy.count, 1)
        typeNumber(input, "42")
        input.value = -20
        compare(input.text, "-20")
        visualRoot.forceActiveFocus()
        compare(spy.count, 1)
        typeNumber(input, "60")
        input.maximum = 50
        compare(input.text, "-20")
        visualRoot.forceActiveFocus()
        compare(spy.count, 1)
    }

    function test_tabAppliesEntryOnce() {
        const input = createControl(editorNumberComponent)
        const spy = createSpy(input, "valueRequested")
        typeNumber(input, "41")
        keyClick(Qt.Key_Tab)
        compare(input.value, 41)
        compare(spy.count, 1)
        compare(input.dirty, false)
    }

    function test_typedAdjustmentCreatesOneUndoStepAndTracksSliderReset() {
        const content = createControl(adjustHistoryComponent)
        const row = findChild(content, "editorExposureControl")
        const input = findChild(row, "adjustmentValueInput")
        const started = createSpy(row, "interactionStarted")
        const finished = createSpy(row, "interactionFinished")
        typeNumber(input, "37.5")
        compare(content.session.undoStack.length, 0)
        keyClick(Qt.Key_Return)
        compare(content.session.exposure, .375)
        compare(content.session.undoStack.length, 1)
        compare(started.count, 1)
        compare(finished.count, 1)
        content.session.undo()
        compare(input.text, "0")
        content.session.redo()
        compare(input.text, "+37.5")
        const slider = findChild(row, "adjustmentAccessibleSlider")
        slider.forceActiveFocus()
        keyClick(Qt.Key_Right)
        compare(input.text, "+39.5")
        const reset = findChild(row, "adjustmentResetButton")
        reset.forceActiveFocus()
        keyClick(Qt.Key_Return)
        compare(input.text, "0")
    }

    function test_everyAdjustmentHasEditableBoundedValue_data() {
        const result = []
        for (const name of ["Exposure", "Contrast", "Highlights", "Shadows", "Saturation", "Vibrance", "Warmth", "Tint"])
            result.push({ tag: name, name: name, minimum: -100, maximum: 100 })
        for (const name of ["Sharpen", "Soften", "Vignette"])
            result.push({ tag: name, name: name, minimum: 0, maximum: name === "Soften" ? 35 : 100 })
        return result
    }

    function test_everyAdjustmentHasEditableBoundedValue(data) {
        const content = createControl(adjustHistoryComponent)
        const row = findChild(content, "editor" + data.name + "Control")
        const input = findChild(row, "adjustmentValueInput")
        verify(input)
        compare(input.minimum, data.minimum)
        compare(input.maximum, data.maximum)
        const spy = createSpy(row, "valueRequested")
        typeNumber(input, "999")
        keyClick(Qt.Key_Return)
        compare(spy.count, 1)
        compare(spy.signalArguments[0][0], data.maximum / 100)
    }

    function test_numericEntryDoesNotDismissDrawerOrTriggerShortcuts() {
        const editor = drawerControl(true)
        editor.smoothMotionEnabled = false
        editor.panelOpen = true
        const input = findChild(findChild(editor, "editorExposureControl"), "adjustmentValueInput")
        const requested = createSpy(editor, "exposureRequested")
        typeNumber(input, "12")
        keyClick(Qt.Key_Left)
        keyClick(Qt.Key_Right)
        keyClick(Qt.Key_Up)
        keyClick(Qt.Key_Down)
        compare(editor.panelOpen, true)
        compare(requested.count, 0)
        keyClick(Qt.Key_Escape)
        compare(editor.panelOpen, true)
        compare(input.text, "0")
        typeNumber(input, "20")
        const panel = findChild(editor, "editorPanel")
        mouseClick(panel, 8, panel.height / 2)
        compare(requested.count, 1)
        compare(requested.signalArguments[0][0], .2)
    }

    function test_exportNumericRangesForEveryFormat_data() {
        return ["png", "jpeg", "webp", "tiff", "bmp", "ico", "cur", "icns", "pbm", "pgm", "ppm", "wbmp", "xbm", "xpm"].map(function(f) { return { tag: f, format: f } })
    }

    function test_exportNumericRangesForEveryFormat(data) {
        const content = createControl(exportContentComponent)
        content.exportFormat = data.format
        wait(0)
        if (!content.icon) {
            const scale = findChild(content, "editorExportScaleControl")
            const input = findChild(scale, "adjustmentValueInput")
            compare(input.minimum, 1)
            compare(input.maximum, 200)
            typeNumber(input, "0")
            keyClick(Qt.Key_Return)
            compare(content.exportScale, .01)
            compare(content.outputWidth, 10)
            compare(content.outputHeight, 6)
            typeNumber(input, "999")
            keyClick(Qt.Key_Return)
            compare(content.exportScale, 2)
            const width = findChild(content, "editorExportWidth")
            compare(width.minimum, 10)
            compare(width.maximum, 1994)
            typeNumber(width, "333")
            keyClick(Qt.Key_Return)
            compare(content.outputWidth, 333)
            typeNumber(width, "10")
            keyClick(Qt.Key_Return)
            compare(content.outputWidth, 10)
            typeNumber(width, "333")
            keyClick(Qt.Key_Return)
            compare(content.outputWidth, 333)
        }
        if (["jpeg", "webp"].indexOf(data.format) >= 0) {
            const quality = visualChild(content, "editorExport_qualitySlider")
            verify(quality)
            const input = findChild(quality, "adjustmentValueInput")
            compare(input.minimum, 1)
            compare(input.maximum, data.format === "webp" ? 99 : 100)
            typeNumber(input, "0")
            keyClick(Qt.Key_Return)
            compare(content.exportQuality, 1)
            typeNumber(input, "999")
            keyClick(Qt.Key_Return)
            compare(content.exportQuality, data.format === "webp" ? 99 : 100)
        }
        if (content.mono || data.format === "xpm") {
            const threshold = visualChild(content, "editorExport_thresholdSlider")
            verify(threshold)
            const input = findChild(threshold, "adjustmentValueInput")
            compare(input.minimum, 0)
            compare(input.maximum, 255)
            compare(input.suffix, "")
            compare(input.text, "128")
            typeNumber(input, "255")
            keyClick(Qt.Key_Return)
            compare(content.exportSettings.threshold, 255)
        }
        if (data.format === "cur") {
            const hotspot = visualChild(content, "editorExport_hotspotXNumber")
            compare(hotspot.minimum, 0)
            compare(hotspot.maximum, 63)
            typeNumber(hotspot, "999")
            keyClick(Qt.Key_Return)
            compare(content.exportSettings.hotspotX, 63)
        }
        if (["png", "jpeg", "tiff", "bmp"].indexOf(data.format) >= 0) {
            content.advancedOpen = true
            const dpi = findChild(content, "editorExportDpi")
            compare(dpi.minimum, 0)
            compare(dpi.maximum, 2400)
            typeNumber(dpi, "9999")
            keyClick(Qt.Key_Return)
            compare(content.exportSettings.dpi, 2400)
            typeNumber(dpi, "0")
            keyClick(Qt.Key_Return)
            compare(content.exportSettings.dpi, 0)
        }
    }

    function test_adjustmentSliderHasAUsableHitTarget() {
        const control = createControl(adjustRowComponent)
        const spy = createSpy(control, "valueRequested")
        const startedSpy = createSpy(control, "interactionStarted")
        const finishedSpy = createSpy(control, "interactionFinished")
        verify(spy)

        mouseClick(control, control.width * 0.75, control.height - 8, Qt.LeftButton)
        compare(spy.count, 1)
        compare(startedSpy.count, 1)
        compare(finishedSpy.count, 1)
        fuzzyCompare(spy.signalArguments[0][0], 0.5, 0.02)
    }

    function test_cropShieldPreservesCropInteraction() {
        const control = createControl(cropOverlayComponent)
        const spy = createSpy(control, "cropRequested")

        compare(control.shieldOpacity, 0.7)
        const topShield = findChild(control, "cropShieldTop")
        verify(topShield)
        fuzzyCompare(topShield.height, 50, 0.01)

        mouseDrag(control, 300, 200, 40, 20, Qt.LeftButton)
        verify(spy.count > 0)
        const values = spy.signalArguments[spy.count - 1]
        fuzzyCompare(values[0], 0.35, 0.02)
        fuzzyCompare(values[1], 0.35, 0.02)
        fuzzyCompare(values[2], 0.5, 0.001)
        fuzzyCompare(values[3], 0.5, 0.001)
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

    function test_cropCornerHasALargeResizeTarget() {
        const control = createControl(cropOverlayComponent)
        const spy = createSpy(control, "cropRequested")

        mouseDrag(control, 200, 150, -40, -20, Qt.LeftButton)
        verify(spy.count > 0)
        const values = spy.signalArguments[spy.count - 1]
        fuzzyCompare(values[0], 0.15, 0.02)
        fuzzyCompare(values[1], 0.15, 0.02)
        fuzzyCompare(values[2], 0.60, 0.02)
        fuzzyCompare(values[3], 0.60, 0.02)
    }

    function test_cropCompleteEdgeIsDraggable() {
        const control = createControl(cropOverlayComponent)
        const spy = createSpy(control, "cropRequested")

        // Drag the right border away from its small midpoint grip.
        mouseDrag(control, 400, 170, 40, 0, Qt.LeftButton)
        verify(spy.count > 0)
        const values = spy.signalArguments[spy.count - 1]
        fuzzyCompare(values[0], 0.25, 0.001)
        fuzzyCompare(values[1], 0.25, 0.001)
        fuzzyCompare(values[2], 0.60, 0.02)
        fuzzyCompare(values[3], 0.50, 0.001)
    }

    function test_cropCanBeDrawnDirectlyOnThePhoto() {
        const control = createControl(cropOverlayComponent)
        const spy = createSpy(control, "cropRequested")

        mouseDrag(control, 110, 110, 70, 30, Qt.LeftButton)
        verify(spy.count > 0)
        const values = spy.signalArguments[spy.count - 1]
        fuzzyCompare(values[0], 0.025, 0.02)
        fuzzyCompare(values[1], 0.05, 0.02)
        fuzzyCompare(values[2], 0.175, 0.02)
        fuzzyCompare(values[3], 0.18, 0.02)
    }

    function test_cropAspectLockSurvivesCornerDragging() {
        const control = createControl(cropOverlayComponent)
        control.aspectRatio = 1.0
        const spy = createSpy(control, "cropRequested")

        mouseDrag(control, 200, 150, -40, -20, Qt.LeftButton)
        verify(spy.count > 0)
        const values = spy.signalArguments[spy.count - 1]
        const pixelRatio = values[2] * control.imageWidth
            / (values[3] * control.imageHeight)
        fuzzyCompare(pixelRatio, 1.0, 0.02)
    }

    function test_cropCanvasDoesNotCloseTheEditorPanel() {
        const composition = createControl(editorCropCompositionComponent)
        const cropSpy = createSpy(composition.cropOverlay, "cropRequested")
        const closeSpy = createSpy(composition.editorPanel, "panelOpenChangedByUser")

        mouseDrag(composition, 520, 150, 35, 25, Qt.LeftButton)
        verify(cropSpy.count > 0)
        compare(closeSpy.count, 0)
        compare(composition.editorPanel.panelOpen, true)
    }

    function test_customCropAspectRatioEmitsOnlyValidValues() {
        const composition = createControl(editorCropCompositionComponent)
        const ratioSpy = createSpy(
            composition.editorPanel,
            "customCropAspectRatioRequested"
        )

        const customChip = findChild(composition.editorPanel, "editorCustomAspectChip")
        verify(customChip)
        customChip.clicked()
        compare(composition.editorPanel.customAspectEditorOpen, true)
        const widthInput = findChild(composition.editorPanel, "customAspectWidthInput")
        verify(widthInput)
        tryVerify(function() { return widthInput.activeFocus })
        const applyChip = findChild(composition.editorPanel, "editorApplyCustomAspectChip")
        verify(applyChip)

        composition.editorPanel.customAspectWidthText = "7"
        composition.editorPanel.customAspectHeightText = "5"
        applyChip.clicked()
        compare(ratioSpy.count, 1)
        fuzzyCompare(ratioSpy.signalArguments[0][0], 1.4, 0.000001)
        compare(composition.editorPanel.cropAspectPreset, "free")

        composition.editorPanel.customAspectHeightText = "0"
        compare(applyChip.enabled, false)
        applyChip.clicked()
        compare(ratioSpy.count, 1)
    }

    function test_editorModeContentKeepsLiveValuesAndRequests() {
        const composition = createControl(editorCropCompositionComponent)
        const editor = composition.editorPanel
        editor.cropMode = false
        editor.activeTool = "adjust"
        editor.exposure = 0.3
        wait(0)

        const exposure = findChild(editor, "editorExposureControl")
        verify(exposure)
        fuzzyCompare(exposure.value, 0.3, 0.000001)
        const exposureSpy = createSpy(editor, "exposureRequested")
        exposure.commitValue(0.6)
        compare(exposureSpy.count, 1)
        fuzzyCompare(exposureSpy.signalArguments[0][0], 0.6, 0.000001)

        editor.activeTool = "export"
        editor.exportScale = 1.5
        wait(0)
        const scale = findChild(editor, "editorExportScaleControl")
        verify(scale)
        fuzzyCompare(scale.value, 1.5, 0.000001)
        const scaleSpy = createSpy(editor, "exportScaleRequested")
        scale.commitValue(1.8)
        compare(scaleSpy.count, 1)
        fuzzyCompare(scaleSpy.signalArguments[0][0], 1.8, 0.000001)

        editor.exportFormats = [{ "key": "jpeg", "label": "JPEG", "suffix": "jpg" }]
        wait(0)
        const formats = findChild(editor, "editorExportFormat")
        verify(formats)
        const formatSpy = createSpy(editor, "exportFormatRequested")
        formats.currentIndex = 1
        formats.activated(1)
        compare(formatSpy.count, 1)
        compare(formatSpy.signalArguments[0][0], "jpeg")
    }

    function test_editorSaveNeedsConfirmation_data() {
        return [{ tag: "animated", smooth: true }, { tag: "reduced-motion", smooth: false }]
    }

    function test_editorSaveNeedsConfirmation(data) {
        const editor = createControl(editorSidePanelComponent)
        testAnimationClock.beginControl()
        editor.smoothMotionEnabled = data.smooth
        editor.panelOpen = true
        editor.hasAdjustments = true
        const saved = createSpy(editor, "saveRequested")
        const save = findChild(editor, "editorSaveButton")
        const popup = findChild(editor, "editorOverwriteConfirmation")
        verify(!findChild(editor, "editorOriginalCompareButton"))
        save.clicked()
        compare(saved.count, 0)
        compare(editor.overwriteConfirmationOpen, true)
        if (data.smooth) {
            advanceAnimations(35)
            verify(popup.revealProgress > 0 && popup.revealProgress < 1, "progress=" + popup.revealProgress)
        }
        advanceAnimations(180)
        verify(popup.revealProgress === 1)
        verify(popup.y + popup.height <= findChild(editor, "editorFooter").y)
        findChild(editor, "editorOverwriteYesButton").clicked()
        compare(editor.overwriteConfirmationOpen, false)
        compare(saved.count, 1)
        findChild(editor, "editorOverwriteYesButton").clicked()
        compare(saved.count, 1)
    }

    function test_editorOverwriteCanBeDeclined_data() {
        return [{ tag: "no", action: "no" }, { tag: "escape", action: "escape" },
                { tag: "outside", action: "outside" }]
    }

    function test_editorOverwriteCanBeDeclined(data) {
        const editor = createControl(editorSidePanelComponent)
        editor.smoothMotionEnabled = false
        editor.panelOpen = true
        editor.hasAdjustments = true
        const saved = createSpy(editor, "saveRequested")
        editor.requestSaveConfirmation()
        const no = findChild(editor, "editorOverwriteNoButton")
        tryCompare(no, "activeFocus", true)
        if (data.action === "no")
            no.clicked()
        else if (data.action === "escape")
            keyClick(Qt.Key_Escape)
        else {
            const outside = findChild(editor, "editorOverwriteDismissArea")
            mouseClick(outside, outside.width / 2, 35, Qt.LeftButton)
        }
        compare(editor.overwriteConfirmationOpen, false)
        compare(saved.count, 0)
        compare(editor.panelOpen, true)
    }

    function test_editorOverwriteInvalidatesWithContext_data() {
        return [{ tag: "closed", field: "panelOpen", value: false },
                { tag: "busy", field: "saveBusy", value: true },
                { tag: "unchanged", field: "hasAdjustments", value: false },
                { tag: "crop", field: "cropMode", value: true },
                { tag: "another-image", field: "imageSource", value: "file:///another.png" }]
    }

    function test_editorOverwriteInvalidatesWithContext(data) {
        const editor = createControl(editorSidePanelComponent)
        editor.smoothMotionEnabled = false
        editor.panelOpen = true
        editor.hasAdjustments = true
        const saved = createSpy(editor, "saveRequested")
        editor.requestSaveConfirmation()
        verify(editor.overwriteConfirmationOpen)
        editor[data.field] = data.value
        compare(editor.overwriteConfirmationOpen, false)
        editor.confirmOverwrite()
        compare(saved.count, 0)
    }

    function test_saveCopyOpensDirectly_data() {
        return [{ tag: "adjust", tool: "adjust" }, { tag: "looks", tool: "looks" }]
    }

    function test_saveCopyOpensDirectly(data) {
        const editor = createControl(editorSidePanelComponent)
        editor.smoothMotionEnabled = false
        editor.panelOpen = true
        editor.hasAdjustments = true
        editor.activeTool = data.tool
        const copied = createSpy(editor, "saveAsRequested")
        const saved = createSpy(editor, "saveRequested")
        editor.requestSaveConfirmation()
        const copy = findChild(editor, "editorSaveCopyButton")
        compare(copy.text, "Save as a copy")
        copy.clicked()
        compare(copied.count, 1)
        compare(saved.count, 0)
        compare(editor.overwriteConfirmationOpen, false)
        compare(editor.activeTool, data.tool)
    }

    function test_exportHidesFooterAndKeepsDedicatedAction_data() {
        return [{ tag: "motion", smooth: true }, { tag: "reduced-motion", smooth: false }]
    }

    function test_exportHidesFooterAndKeepsDedicatedAction(data) {
        const editor = createControl(editorSidePanelComponent)
        testAnimationClock.beginControl()
        editor.panelOpen = true
        editor.hasAdjustments = true
        editor.smoothMotionEnabled = data.smooth
        editor.exportFormats = [{ "key": "png", "label": "PNG", "suffix": "png" },
                                { "key": "cur", "label": "CUR", "suffix": "cur" }]
        editor.exportFormat = "png"
        editor.estimatedSize = "~2.4 MB"
        const footer = findChild(editor, "editorFooter")
        const copy = findChild(editor, "editorSaveCopyButton")
        const action = findChild(editor, "editorExportButton")
        editor.requestSaveConfirmation()
        editor.activateTool("export")
        compare(editor.overwriteConfirmationOpen, false)
        compare(footer.enabled, false)
        compare(copy.enabled, false)
        advanceAnimations(180)
        compare(footer.visible, false)
        verify(action.sectionStyle)
        verify(action.text.indexOf("~2.4 MB") >= 0)
        const exported = createSpy(editor, "exportRequested")
        action.clicked()
        compare(exported.count, 1)
        editor.activateTool("adjust")
        advanceAnimations(180)
        verify(footer.revealProgress === 1)
        compare(copy.enabled, true)
        editor.activateTool("export")
        editor.activateTool("looks")
        advanceAnimations(180)
        verify(footer.revealProgress === 1)
    }

    function test_cropFooterTransition_data() {
        return [{ tag: "motion", smooth: true }, { tag: "reduced-motion", smooth: false }]
    }

    function test_cropFooterTransition(data) {
        const editor = createControl(editorSidePanelComponent)
        testAnimationClock.beginControl()
        editor.panelOpen = true
        editor.hasAdjustments = true
        editor.smoothMotionEnabled = data.smooth
        editor.activateTool("crop")
        const footer = findChild(editor, "editorFooter")
        const saves = findChild(editor, "editorSaveActions")
        const crops = findChild(editor, "editorCropActions")
        const save = findChild(editor, "editorSaveButton")
        const copy = findChild(editor, "editorSaveCopyButton")
        const cancel = findChild(editor, "editorCancelCropButton")
        const apply = findChild(editor, "editorApplyCropButton")
        const copied = createSpy(editor, "saveAsRequested")
        const canceled = createSpy(editor, "cropCanceled")
        const applied = createSpy(editor, "cropApplied")
        const scroll = findChild(editor, "editorScrollArea")
        const viewportHeight = scroll.height
        compare(cancel.sectionStyle, save.sectionStyle)
        compare(apply.sectionStyle, copy.sectionStyle)
        compare(cancel.height, save.height)
        compare(apply.height, copy.height)
        compare(apply.textAlignment, copy.textAlignment)
        verify(apply.affirmative)
        copy.forceActiveFocus()
        editor.cropMode = true
        compare(copy.enabled, false)
        compare(copy.activeFocusOnTab, false)
        compare(copy.Accessible.ignored, true)
        compare(cancel.activeFocus, true)
        copy.activate()
        compare(copied.count, 0)
        if (data.smooth) {
            advanceAnimations(35)
            verify(footer.cropProgress > 0 && footer.cropProgress < 1, "progress=" + footer.cropProgress)
            verify(saves.visible && crops.visible)
            verify(saves.y < 0 && crops.y > 0)
        }
        advanceAnimations(180)
        verify(footer.cropProgress === 1)
        compare(saves.visible, false)
        compare(crops.y, 0)
        compare(scroll.height, viewportHeight)
        keyClick(Qt.Key_Space)
        compare(canceled.count, 1)
        apply.forceActiveFocus()
        keyClick(Qt.Key_Return)
        compare(applied.count, 1)

        editor.cropMode = false
        compare(apply.enabled, false)
        compare(apply.activeFocusOnTab, false)
        compare(apply.Accessible.ignored, true)
        compare(copy.activeFocus, true)
        apply.activate()
        compare(applied.count, 1)
        if (data.smooth) {
            advanceAnimations(35)
            verify(footer.cropProgress > 0 && footer.cropProgress < 1)
            verify(saves.visible && crops.visible)
        }
        advanceAnimations(180)
        verify(footer.cropProgress === 0)
        compare(crops.visible, false)
        compare(saves.y, 0)
        compare(scroll.height, viewportHeight)
        keyClick(Qt.Key_Return)
        compare(copied.count, 1)

        // Reversing before a slide completes must leave only the current actions usable.
        editor.cropMode = true
        if (data.smooth) {
            advanceAnimations(35)
            verify(footer.cropProgress > 0 && footer.cropProgress < 1)
        }
        editor.cropMode = false
        advanceAnimations(180)
        verify(footer.cropProgress === 0)
        compare(crops.visible, false)
        compare(copy.enabled, true)
        editor.cropMode = true
        advanceAnimations(180)
        verify(footer.cropProgress === 1)
        editor.cropMode = false
        if (data.smooth) {
            advanceAnimations(35)
            verify(footer.cropProgress > 0 && footer.cropProgress < 1)
        }
        editor.cropMode = true
        advanceAnimations(180)
        verify(footer.cropProgress === 1)
        compare(saves.visible, false)
        compare(cancel.enabled, true)
        editor.smoothMotionEnabled = false
        editor.cropMode = false
        compare(footer.cropProgress, 0)
    }

    function test_cropFooterRequiresExactAnimationEndpoint() {
        const editor = createControl(editorSidePanelComponent)
        testAnimationClock.beginControl()
        editor.panelOpen = true
        editor.activateTool("crop")
        const footer = findChild(editor, "editorFooter")
        const saves = findChild(editor, "editorSaveActions")
        const crops = findChild(editor, "editorCropActions")

        findChild(editor, "editorSaveCopyButton").forceActiveFocus()
        editor.cropMode = true
        advanceAnimations(179)
        verify(footer.cropProgress < 1 && footer.cropProgress > 0.99999, "progress=" + footer.cropProgress)
        verify(saves.visible)
        advanceAnimations(1)
        verify(footer.cropProgress === 1)
        compare(saves.visible, false)

        editor.cropMode = false
        advanceAnimations(179)
        verify(footer.cropProgress > 0 && footer.cropProgress < 0.00001)
        verify(crops.visible)
        advanceAnimations(1)
        verify(footer.cropProgress === 0)
        compare(crops.visible, false)
    }

    function test_animationClockIgnoresWallTimeAndRestoresLiveAnimations() {
        const editor = createControl(editorSidePanelComponent)
        testAnimationClock.beginControl()
        editor.panelOpen = true
        editor.hasAdjustments = true
        editor.requestSaveConfirmation()
        const popup = findChild(editor, "editorOverwriteConfirmation")
        advanceAnimations(35)
        const heldProgress = popup.revealProgress
        verify(heldProgress > 0 && heldProgress < 1)

        // Deliberately exceed the full 180 ms animation in real time. This must
        // not skip the controlled frame, even while the event loop keeps running.
        wait(250)
        verify(popup.revealProgress === heldProgress)
        advanceAnimations(145)
        verify(popup.revealProgress === 1)

        // Cleanup must restore ordinary animation timing for subsequent tests.
        testAnimationClock.endControl()
        editor.cancelSaveConfirmation()
        tryVerify(function() { return popup.revealProgress === 0 && !popup.visible })
    }

    function test_exportDropdownHandlesKeyboardWithoutDismissingEditor() {
        const editor = createControl(editorSidePanelComponent)
        editor.smoothMotionEnabled = false
        editor.panelOpen = true
        editor.exportFormats = [{ "key": "png", "label": "PNG", "suffix": "png" },
                                { "key": "cur", "label": "CUR", "suffix": "cur" }]
        editor.activeTool = "export"
        const formats = findChild(editor, "editorExportFormat")
        const requested = createSpy(editor, "exportFormatRequested")
        formats.forceActiveFocus()
        keyClick(Qt.Key_Down)
        compare(requested.count, 1)
        compare(editor.panelOpen, true)
        keyClick(Qt.Key_Space)
        tryCompare(formats.popup, "visible", true)
        keyClick(Qt.Key_Escape)
        tryCompare(formats.popup, "visible", false)
        compare(editor.panelOpen, true)
    }

    function test_editorTabsRequestWorkspaceRefit() {
        const composition = createControl(editorCropCompositionComponent)
        const editor = composition.editorPanel
        editor.cropMode = false
        const spy = createSpy(editor, "toolActivated")

        for (const tool of ["adjust", "crop", "looks", "export"]) {
            editor.activateTool(tool)
            compare(editor.activeTool, tool)
            compare(spy.signalArguments[spy.count - 1][0], tool)
        }
        compare(spy.count, 4)

        editor.cropMode = true
        compare(editor.activeTool, "crop")
        compare(spy.count, 5)
        editor.activateTool("looks")
        compare(editor.activeTool, "crop")
        compare(spy.count, 5)
    }

    function test_editorReopenFocusesSelectedTool() {
        const composition = createControl(editorCropCompositionComponent)
        const editor = composition.editorPanel
        editor.cropMode = false
        editor.panelOpen = false
        editor.activeTool = "export"
        editor.panelOpen = true
        const exportTab = findChild(editor, "editorToolTab_export")
        verify(exportTab)
        tryVerify(function() { return exportTab.activeFocus })
    }

    function test_nullViewportHasNoWelcomePanel() {
        const viewport = createTemporaryObject(imageViewportComponent, visualRoot, {
            "providerSource": "", "hasImage": false, "width": 460, "height": 220
        })
        verify(viewport)
        compare(viewport.imageStatus, Image.Null)
        compare(findChild(viewport, "emptyImageState").visible, false)
        compare(findChild(viewport, "welcomeLogo"), null)
        compare(findChild(viewport, "welcomeSettingsButton"), null)
        compare(viewport.focusOpenAction(), false)
    }

    function test_failedImageRetryFitsAndOpensWithKeyboard() {
        const viewport = createTemporaryObject(imageViewportComponent, visualRoot, {
            "providerSource": "", "hasImage": false, "width": 190, "height": 130,
            "externalOpenFailed": true
        })
        verify(viewport)
        const card = findChild(viewport, "emptyImageState")
        const button = findChild(viewport, "emptyStateOpenButton")
        compare(viewport.imageStatus, Image.Error)
        verify(card.visible)
        verify(card.width <= viewport.width - 24)
        verify(card.height <= viewport.height - 24)
        const position = button.mapToItem(card, 0, 0)
        verify(position.y >= 0)
        verify(position.y + button.height <= card.height)
        const requested = createSpy(viewport, "openDialogRequested")
        compare(viewport.focusOpenAction(), true)
        compare(button.activeFocus, true)
        keyClick(Qt.Key_Return)
        compare(requested.count, 1)
        viewport.width = 100
        compare(card.visible, false)
        compare(viewport.focusOpenAction(), false)
    }

    function test_loadingFailureAndRealImageStayDistinct() {
        const viewport = createTemporaryObject(imageViewportComponent, visualRoot, {
            "providerSource": "", "hasImage": false, "width": 460, "height": 220
        })
        verify(viewport)
        const card = findChild(viewport, "emptyImageState")
        const title = findChild(viewport, "emptyStateTitle")
        const button = findChild(viewport, "emptyStateOpenButton")
        compare(card.visible, false)
        viewport.externalOpenFailed = true
        wait(20)
        compare(viewport.imageStatus, Image.Error)
        verify(card.visible)
        verify(button.visible)
        viewport.externalOpenFailed = false
        compare(card.visible, false)
        viewport.providerSource = Qt.resolvedUrl("test-assets/broken/empty.png").toString()
        compare(viewport.imageStatus, Image.Loading)
        compare(title.text, "Opening image…")
        compare(button.visible, false)
        tryCompare(viewport, "imageStatus", Image.Error)
        compare(title.text, "That image could not be opened")
        compare(button.visible, true)
        compare(viewport.focusOpenAction(), true)
        viewport.providerSource = Qt.resolvedUrl("../assets/licasa.png").toString()
        tryCompare(viewport, "imageStatus", Image.Ready)
        compare(card.visible, false)
    }

    function test_buttonsEmitClicks() {
        const chip = createControl(actionChipComponent)
        const chipSpy = createSpy(chip, "clicked")
        mouseClick(chip, chip.width / 2, chip.height / 2, Qt.LeftButton)
        compare(chipSpy.count, 1)

        chip.forceActiveFocus()
        keyClick(Qt.Key_Space)
        compare(chipSpy.count, 2)

        const header = createControl(headerButtonComponent)
        const headerSpy = createSpy(header, "clicked")
        mouseClick(header, header.width / 2, header.height / 2, Qt.LeftButton)
        compare(headerSpy.count, 1)

        header.forceActiveFocus()
        keyClick(Qt.Key_Return)
        compare(headerSpy.count, 2)
    }

    function test_temporalControlsHideForStillAndExposeFrameState() {
        const control = createControl(temporalControlsComponent)
        compare(control.visible, true)
        compare(control.timeLabel, "3 / 5")
        fuzzyCompare(control.clampedPosition, 0.5, 0.000001)

        control.hasTimeline = false
        compare(control.visible, false)
    }

    function test_temporalControlsEmitTransportAndBoundedSeekIntent() {
        const control = createControl(temporalControlsComponent)
        const toggleSpy = createSpy(control, "togglePlaybackRequested")
        const seekSpy = createSpy(control, "seekRequested")
        const stepSpy = createSpy(control, "stepRequested")

        const play = findChild(control, "temporalPlayButton")
        const scrubber = findChild(control, "temporalScrubberMouse")
        const previous = findChild(control, "temporalPreviousButton")
        const next = findChild(control, "temporalNextButton")
        verify(play)
        verify(scrubber)
        verify(previous)
        verify(next)

        mouseClick(play, play.width / 2, play.height / 2, Qt.LeftButton)
        compare(toggleSpy.count, 1)

        mouseClick(previous, previous.width / 2, previous.height / 2, Qt.LeftButton)
        mouseClick(next, next.width / 2, next.height / 2, Qt.LeftButton)
        compare(stepSpy.count, 2)
        compare(stepSpy.signalArguments[0][0], -1)
        compare(stepSpy.signalArguments[1][0], 1)

        mouseClick(scrubber, scrubber.width * 0.75, scrubber.height / 2, Qt.LeftButton)
        verify(seekSpy.count >= 1)
        const value = seekSpy.signalArguments[seekSpy.count - 1][0]
        fuzzyCompare(value, 0.75, 0.03)

        control.canScrub = false
        const before = seekSpy.count
        mouseClick(scrubber, scrubber.width * 0.25, scrubber.height / 2, Qt.LeftButton)
        compare(seekSpy.count, before)
    }

    function test_overlayButtonsAreConnected() {
        const overlay = createControl(overlayComponent)
        const fullscreenSpy = createSpy(overlay, "toggleFullScreenRequested")
        const closeSpy = createSpy(overlay, "closeRequested")

        mouseClick(overlay, 39, 39, Qt.LeftButton)
        compare(fullscreenSpy.count, 1)

        mouseClick(overlay, overlay.width - 31, 31, Qt.LeftButton)
        compare(closeSpy.count, 1)

        overlay.fullScreenMode = false
        mouseClick(overlay, 30, 30, Qt.LeftButton)
        compare(fullscreenSpy.count, 1)
    }

    function test_notificationCategoriesHistoryAndAutoHide() {
        const center = createControl(notificationCenterComponent)
        center.begin("image", "Opening image", "large-photo.dng")
        compare(center.toastCategory, "warning")
        compare(center.anyLoading, true)
        compare(center.toastVisible, true)
        compare(center.notificationCount, 1)
        wait(1000)
        compare(center.toastVisible, true)
        tryCompare(center, "toastVisible", false, 2500)

        center.finish("image", "success", "Image ready", "large-photo.dng")
        compare(center.toastCategory, "success")
        compare(center.anyLoading, false)
        compare(center.notificationCount, 1)
        compare(center.notifications[0].category, "success")
        compare(center.notifications[0].title, "Image ready")
        compare(center.toastVisible, false)

        const button = findChild(center, "notificationHistoryButton")
        verify(button)
        compare(button.accessibleName, "Notifications")
        const indicator = findChild(center, "notificationIndicator")
        verify(indicator)
        compare(indicator.visible, true)
        compare(indicator.width, 11)
        mouseClick(button, button.width / 2, button.height / 2, Qt.LeftButton)
        compare(center.historyOpen, true)
        compare(center.notificationCount, 1)

        center.finish("save", "error", "Image could not be saved", "Disk is full")
        compare(center.toastCategory, "error")
        compare(center.toastVisible, true)
        compare(center.notificationCount, 2)
        compare(center.historyOpen, true)
        center.historyOpen = false
        tryCompare(center, "toastVisible", false, 2500)

        center.endSession()
        compare(center.sessionActive, false)
        compare(center.notificationCount, 0)
        compare(center.anyLoading, false)
        compare(center.historyOpen, false)
        compare(center.toastVisible, false)
        compare(indicator.visible, false)
        center.finish("save", "success", "Late save", "")
        compare(center.notificationCount, 0)

        center.startSession()
        center.begin("image", "Opening another image", "next.jpg")
        compare(center.notificationCount, 1)
        compare(center.anyLoading, true)
        center.clear()
        compare(center.notificationCount, 0)
        compare(center.toastVisible, false)
    }

    function test_notificationsReplaceToastsAndDelayImageOpening() {
        const center = createControl(notificationCenterComponent)

        center.begin("image", "Opening image", "small.jpg", 300)
        compare(center.toastVisible, false)
        center.finish("image", "success", "Image ready", "small.jpg · 40 ms")
        wait(350)
        compare(center.toastVisible, false)
        compare(center.notificationCount, 1)
        compare(center.notifications[0].category, "success")
        compare(center.notifications[0].detail, "small.jpg · 40 ms")

        center.begin("image", "Opening image", "large.dng", 100)
        compare(center.toastVisible, false)
        tryCompare(center, "toastVisible", true, 500)
        compare(center.toastCategory, "warning")
        center.update("image", "Opening image", "large.dng · Loading full resolution…")
        compare(center.toastDetail, "large.dng · Loading full resolution…")
        compare(center.notificationCount, 2)

        center.finish("image", "success", "Image ready", "large.dng · 980 ms")
        compare(center.toastVisible, false)
        compare(center.notificationCount, 2)
        compare(center.notifications[0].category, "success")
        compare(center.notifications[0].detail, "large.dng · 980 ms")

        center.begin("save", "Saving image", "large.dng")
        compare(center.toastVisible, true)
        center.finish("background", "error", "Background process error", "Failed")
        compare(center.toastCategory, "error")
        compare(center.toastTitle, "Background process error")
        compare(center.toastVisible, true)
        center.stop("save")
        compare(center.toastVisible, true)
        center.begin("image", "Opening image", "next.jpg", 300)
        compare(center.toastVisible, false)
        center.finish("settings", "success", "Settings saved", "")
        compare(center.toastVisible, false)
        wait(350)
        compare(center.toastVisible, false)
    }

    function test_notificationWithCancelStaysUntilTheWorkEnds() {
        const center = createControl(notificationCenterComponent)
        const requested = []
        center.cancelRequested.connect(function(key) { requested.push(key) })
        center.begin("save", "Saving image", "large.dng", 0, true)
        const chip = findChild(center, "notificationCancel")
        verify(chip)
        compare(chip.visible, true)
        wait(2300)
        compare(center.toastVisible, true)
        mouseClick(chip)
        compare(requested.length, 1)
        compare(requested[0], "save")
        center.markCancelling("save")
        compare(center.toastTitle, "Cancelling…")
        compare(chip.visible, false)
        center.update("save", "Saving image", "Still writing")
        compare(center.toastTitle, "Cancelling…")
        center.finish("save", "info", "Save cancelled", "No file was changed.")
        compare(center.toastCategory, "info")
        compare(center.anyLoading, false)
        tryCompare(center, "toastVisible", false, 3000)
    }

    function test_notificationHistoryIsBounded() {
        const center = createControl(notificationCenterComponent)
        center.begin("save", "Saving image", "large.dng")
        for (let index = 0; index < 120; ++index)
            center.finish("event" + index, "success", "Event " + index, "")

        compare(center.notificationCount, 101)
        compare(center.notifications[0].title, "Event 119")
        compare(center.notifications[100].operationKey, "save")
        center.stop("save")
        compare(center.notificationCount, 100)
        compare(center.notifications[99].title, "Event 20")
    }

    function test_failedFullResolutionRequestKeepsReadyPreview() {
        const viewport = createControl(imageViewportComponent)
        tryCompare(viewport, "imageStatus", Image.Ready, 5000)
        const failureSpy = createSpy(viewport, "imageRequestFailed")

        viewport.providerSource = "file:///no-such-licasa-image.png"
        tryCompare(failureSpy, "count", 1, 5000)
        compare(viewport.imageStatus, Image.Ready)
        compare(viewport.decodePending, false)
    }

    function test_floatingImageFillsNativeBoundsDuringResize() {
        const viewport = createControl(imageViewportComponent)
        const imageStage = findChild(viewport, "imageStage")
        verify(imageStage)

        viewport.width = 401
        viewport.height = 301
        viewport.currentScale = 0.5
        compare(imageStage.x, 0)
        compare(imageStage.y, 0)
        compare(imageStage.width, 401)
        compare(imageStage.height, 301)
        compare(imageStage.scale, 1)
        compare(viewport.inputRegion.width, 401)
        compare(viewport.inputRegion.height, 301)
        compare(viewport.pointHitsImage(400, 300), true)
        compare(viewport.pointHitsImage(402, 300), false)

        viewport.fullScreenMode = true
        compare(imageStage.width, 1240)
        compare(imageStage.height, 1248)
        compare(imageStage.scale, 0.5)
    }

    function test_pixelGridFollowsTheDisplayedRaster() {
        const viewport = createControl(imageViewportComponent)
        tryCompare(viewport, "imageStatus", Image.Ready, 5000)
        viewport.rasterPixelZoomEnabled = true
        viewport.fullScreenMode = true
        viewport.imageX = -35
        viewport.imageY = -15

        const grid = findChild(viewport, "pixelGrid")
        verify(grid)
        const thresholdScale = Math.max(
            24 * viewport.inspectedRasterWidth / viewport.imageWidth,
            24 * viewport.inspectedRasterHeight / viewport.imageHeight)
        viewport.currentScale = thresholdScale * 0.9
        compare(viewport.pixelGridVisible, false)
        viewport.currentScale = thresholdScale * 1.1
        tryCompare(viewport, "pixelGridVisible", true, 5000)
        compare(grid.visible, true)
        verify(viewport.rasterCellWidth * viewport.devicePixelRatio >= 24)
        verify(viewport.rasterCellHeight * viewport.devicePixelRatio >= 24)

        const sampleSpy = createSpy(viewport, "pixelSampleRequested")
        mouseMove(viewport, 40, 40)
        mouseMove(viewport, 41, 41)
        const pointer = findChild(viewport, "imagePointerLayer")
        verify(pointer)
        verify(viewport.hoveredPixelX >= 0)
        verify(viewport.hoveredPixelY >= 0)
        tryCompare(sampleSpy, "count", 1, 5000)
        verify(sampleSpy.signalArguments[0][0] >= 0)
        verify(sampleSpy.signalArguments[0][0] < viewport.width)
        verify(sampleSpy.signalArguments[0][1] >= 0)
        verify(sampleSpy.signalArguments[0][1] < viewport.height)
        compare(sampleSpy.signalArguments[0][2], viewport.hoveredPixelX)
        compare(sampleSpy.signalArguments[0][3], viewport.hoveredPixelY)

        const readout = findChild(viewport, "pixelCoordinateText")
        verify(readout)
        viewport.sampledPixelX = viewport.hoveredPixelX
        viewport.sampledPixelY = viewport.hoveredPixelY
        viewport.sampledPixelColor = { red: 12, green: 34, blue: 56, alpha: 255 }
        compare(readout.text, "Preview pixel (" + viewport.hoveredPixelX + ", "
                + viewport.hoveredPixelY + ")  RGB(12, 34, 56)")
        viewport.sampledPixelColor = { red: 12, green: 34, blue: 56, alpha: 128 }
        compare(readout.text, "Preview pixel (" + viewport.hoveredPixelX + ", "
                + viewport.hoveredPixelY + ")  RGBA(12, 34, 56, 128)")

        mouseMove(viewport, 80, 40)
        tryCompare(sampleSpy, "count", 2, 5000)
        compare(sampleSpy.signalArguments[1][2], viewport.hoveredPixelX)
        compare(sampleSpy.signalArguments[1][3], viewport.hoveredPixelY)

        viewport.fullScreenMode = false
        viewport.windowedInspectionMode = true
        compare(viewport.renderedImageX, -35)
        compare(viewport.renderedImageY, -15)
        compare(findChild(viewport, "imageStage").scale, thresholdScale * 1.1)
        tryCompare(viewport, "imageStatus", Image.Ready, 5000)
        const panSpy = createSpy(viewport, "panRequested")
        mouseDrag(viewport, 80, 80, 40, 20, Qt.LeftButton)
        verify(panSpy.count > 0)
    }

    function test_pixelGridTracksPreviewToFullResolution() {
        const viewport = createControl(imageViewportComponent)
        tryCompare(viewport, "imageStatus", Image.Ready, 5000)
        viewport.rasterPixelZoomEnabled = true
        viewport.fullScreenMode = true
        const previewWidth = viewport.inspectedRasterWidth
        compare(viewport.inspectedPixelKind, "Preview pixel")

        viewport.previewPhase = false
        tryVerify(function() {
            return viewport.imageStatus === Image.Ready
                && viewport.activeRequestKey.indexOf("licasa_stage=full") >= 0
        }, 5000)
        compare(viewport.inspectedPixelKind, "Pixel")
        verify(viewport.inspectedRasterWidth >= previewWidth)
        viewport.currentScale = Math.max(
            24 * viewport.inspectedRasterWidth / viewport.imageWidth,
            24 * viewport.inspectedRasterHeight / viewport.imageHeight) * 1.1
        tryCompare(viewport, "pixelGridVisible", true, 5000)
    }

    function test_pixelGridThresholdKeepsTheCurrentImageVisible() {
        const viewport = createControl(imageViewportComponent)
        tryCompare(viewport, "imageStatus", Image.Ready, 5000)
        viewport.rasterPixelZoomEnabled = true
        viewport.fullScreenMode = true
        const thresholdScale = Math.max(
            24 * viewport.inspectedRasterWidth / viewport.imageWidth,
            24 * viewport.inspectedRasterHeight / viewport.imageHeight)
        viewport.currentScale = thresholdScale * 0.9
        tryCompare(viewport, "imageStatus", Image.Ready, 5000)
        const statusSpy = createSpy(viewport, "imageStatusChanged")
        const emptyState = findChild(viewport, "emptyImageState")
        const imageStage = findChild(viewport, "imageStage")
        const displayedImage = viewport.activeImage
        const displayedSource = viewport.activeRequestKey
        const initialMipmap = displayedImage.mipmap

        viewport.currentScale = thresholdScale * 1.1
        compare(viewport.imageStatus, Image.Ready)
        compare(imageStage.visible, true)
        compare(emptyState.visible, false)
        compare(viewport.activeImage, displayedImage)
        compare(viewport.activeRequestKey, displayedSource)
        compare(displayedImage.mipmap, initialMipmap)
        compare(displayedImage.smooth, false)
        wait(100)
        compare(statusSpy.count, 0)
        compare(viewport.pixelGridVisible, true)

        viewport.currentScale = thresholdScale * 0.9
        compare(viewport.imageStatus, Image.Ready)
        compare(imageStage.visible, true)
        compare(emptyState.visible, false)
        compare(viewport.activeImage, displayedImage)
        compare(viewport.activeRequestKey, displayedSource)
        compare(displayedImage.mipmap, initialMipmap)
        compare(displayedImage.smooth, viewport.smoothScalingEnabled)
        wait(100)
        compare(statusSpy.count, 0)
    }

    function test_imageLoaderRetainsReadyFrameDuringFullResolutionSwap() {
        const viewport = createControl(imageViewportComponent)
        tryCompare(viewport, "imageStatus", Image.Ready, 5000)
        const previewSlot = viewport.activeImageSlot
        verify(previewSlot >= 0)

        viewport.previewPhase = false

        // The ready preview remains active while the other slot decodes.
        compare(viewport.imageStatus, Image.Ready)
        compare(viewport.activeImageSlot, previewSlot)
        tryVerify(function() {
            return viewport.activeImageSlot !== previewSlot
        }, 5000)
        compare(viewport.imageStatus, Image.Ready)
    }

    function test_readyReplacementFadesOldImageOverFullyDrawnNewImage() {
        const viewport = createTemporaryObject(imageViewportComponent, visualRoot, {
            "providerSource": ""
        })
        verify(viewport)
        const oldImage = findChild(viewport, "staticImageA")
        const newImage = findChild(viewport, "staticImageB")
        verify(oldImage)
        verify(newImage)

        wait(0)
        const source = Qt.resolvedUrl("../assets/licasa.png")
        oldImage.source = source
        newImage.source = source
        tryCompare(oldImage, "status", Image.Ready, 5000)
        tryCompare(newImage, "status", Image.Ready, 5000)

        viewport.activeImageSlot = 0
        viewport.pendingImageSlot = 1
        viewport.completeImageRequest(1)
        compare(viewport.imageStatus, Image.Ready)
        compare(viewport.activeImageSlot, 1)
        compare(viewport.fadingImageSlot, 0)
        compare(oldImage.visible, true)
        compare(newImage.visible, true)
        compare(newImage.opacity, 1)
        verify(oldImage.z > newImage.z)

        wait(40)
        verify(oldImage.opacity > 0 && oldImage.opacity < 1)
        compare(newImage.opacity, 1)
        tryCompare(viewport, "fadingImageSlot", -1, 500)
        compare(oldImage.visible, false)
        compare(String(oldImage.source), "")
    }

    function test_outgoingImageKeepsItsBoundsWhenNextPhotoHasAnotherFit() {
        const viewport = createTemporaryObject(imageViewportComponent, visualRoot, {
            "providerSource": "",
            "fullScreenMode": true,
            "imageX": 80,
            "imageY": 40,
            "imageWidth": 1000,
            "imageHeight": 600,
            "currentScale": 0.2
        })
        verify(viewport)
        const oldImage = findChild(viewport, "staticImageA")
        const newImage = findChild(viewport, "staticImageB")
        wait(0)
        const source = Qt.resolvedUrl("../assets/licasa.png")
        oldImage.source = source
        newImage.source = source
        tryCompare(oldImage, "status", Image.Ready, 5000)
        tryCompare(newImage, "status", Image.Ready, 5000)

        viewport.activeImageSlot = 0
        viewport.pendingImageSlot = 1
        viewport.completeImageRequest(1)
        viewport.imageX = 40
        viewport.imageY = 30
        viewport.imageWidth = 3000
        viewport.imageHeight = 1000
        viewport.currentScale = 0.08

        const oldPosition = oldImage.mapToItem(viewport, 0, 0)
        const newPosition = newImage.mapToItem(viewport, 0, 0)
        fuzzyCompare(oldPosition.x, 80, 0.01)
        fuzzyCompare(oldPosition.y, 40, 0.01)
        fuzzyCompare(oldImage.width * viewport.currentScale, 200, 0.01)
        fuzzyCompare(oldImage.height * viewport.currentScale, 120, 0.01)
        fuzzyCompare(newPosition.x, 40, 0.01)
        fuzzyCompare(newPosition.y, 30, 0.01)
        fuzzyCompare(newImage.width * viewport.currentScale, 240, 0.01)
        fuzzyCompare(newImage.height * viewport.currentScale, 80, 0.01)
    }

    function test_outgoingRasterOfTheSameFrameMovesWithTheStage_data() {
        return [
            { tag: "warm-up reload", revision: 1, query: "r=0&cw=1.000000&ew=1", moves: true },
            { tag: "full detail", revision: 1, query: "r=0&cw=1.000000&ew=0&licasa_stage=full",
              moves: true },
            { tag: "another crop", revision: 1, query: "r=0&cw=0.500000&ew=0", moves: false },
            { tag: "rotated", revision: 1, query: "r=1&cw=1.000000&ew=0", moves: false },
            { tag: "reloaded file", revision: 2, query: "r=0&cw=1.000000&ew=0", moves: false }
        ]
    }

    // A panel opening or a zoom moves the stage while a reload fades in.
    // The same picture in the same frame must not stay behind as a double.
    function test_outgoingRasterOfTheSameFrameMovesWithTheStage(data) {
        const viewport = createTemporaryObject(imageViewportComponent, visualRoot, {
            "providerSource": "",
            "fullScreenMode": true,
            "imageX": 80,
            "imageY": 40,
            "imageWidth": 1000,
            "imageHeight": 600,
            "currentScale": 0.2
        })
        verify(viewport)
        const oldImage = findChild(viewport, "staticImageA")
        const newImage = findChild(viewport, "staticImageB")
        wait(0)
        const file = String(Qt.resolvedUrl("../assets/licasa.png")).replace("file://", "")
        const path = "/" + encodeURIComponent(file) + "?"
        oldImage.source = "image://licasa/1" + path + "r=0&cw=1.000000&ew=0"
        newImage.source = "image://licasa/" + data.revision + path + data.query
        tryCompare(oldImage, "status", Image.Ready, 5000)
        tryCompare(newImage, "status", Image.Ready, 5000)

        viewport.activeImageSlot = 0
        viewport.pendingImageSlot = 1
        viewport.completeImageRequest(1)
        compare(viewport.fadingImageSlot, 0)
        viewport.imageX = 200
        viewport.imageY = 90
        viewport.currentScale = 0.15

        const oldPosition = oldImage.mapToItem(viewport, 0, 0)
        fuzzyCompare(oldPosition.x, data.moves ? 200 : 80, 0.01)
        fuzzyCompare(oldPosition.y, data.moves ? 90 : 40, 0.01)
        fuzzyCompare(oldImage.width * viewport.currentScale, data.moves ? 150 : 200, 0.01)
        fuzzyCompare(oldImage.height * viewport.currentScale, data.moves ? 90 : 120, 0.01)
    }

    function test_rapidReplacementKeepsTheCurrentImageVisible() {
        const viewport = createTemporaryObject(imageViewportComponent, visualRoot, {
            "providerSource": ""
        })
        verify(viewport)
        const firstImage = findChild(viewport, "staticImageA")
        const secondImage = findChild(viewport, "staticImageB")
        wait(0)
        const source = Qt.resolvedUrl("../assets/licasa.png")
        firstImage.source = source
        secondImage.source = source
        tryCompare(firstImage, "status", Image.Ready, 5000)
        tryCompare(secondImage, "status", Image.Ready, 5000)

        viewport.activeImageSlot = 0
        viewport.pendingImageSlot = 1
        viewport.completeImageRequest(1)
        compare(viewport.fadingImageSlot, 0)

        viewport.sourceOverride = source
        viewport.requestCurrentImage()
        compare(viewport.fadingImageSlot, -1)
        compare(viewport.activeImageSlot, 1)
        compare(secondImage.visible, true)
        compare(secondImage.opacity, 1)
        compare(String(firstImage.source), String(source))
    }

    function test_oldDecodeCannotReplacePhotoAfterNavigation() {
        const viewport = createTemporaryObject(imageViewportComponent, visualRoot, {
            "providerSource": ""
        })
        verify(viewport)
        const oldImage = findChild(viewport, "staticImageA")
        wait(0)
        oldImage.source = Qt.resolvedUrl("../assets/licasa.png")
        tryCompare(oldImage, "status", Image.Ready, 5000)
        viewport.activeImageSlot = 0
        viewport.pendingImageSlot = 1
        viewport.pendingRequestKey = "image://licasa/previous-photo"

        viewport.sourceOverride = Qt.resolvedUrl("../assets/licasa-128x128.png")
        viewport.completeImageRequest(1)

        compare(viewport.activeImageSlot, 0)
        compare(viewport.pendingImageSlot, -1)
        compare(viewport.imageStatus, Image.Ready)
        compare(oldImage.visible, true)
    }

    function test_alreadyDecodedReplacementCompletesWithoutStatusChange() {
        const viewport = createTemporaryObject(imageViewportComponent, visualRoot, {
            "providerSource": ""
        })
        verify(viewport)
        const image = findChild(viewport, "staticImageA")
        wait(0)
        const source = Qt.resolvedUrl("../assets/licasa.png")
        image.source = source
        tryCompare(image, "status", Image.Ready, 5000)

        viewport.sourceOverride = source
        viewport.requestCurrentImage()
        compare(viewport.activeImageSlot, 0)
        compare(viewport.imageStatus, Image.Ready)
        compare(viewport.pendingImageSlot, -1)
    }

    function test_alreadyFailedPreviewStartsFallbackWithoutErrorFrame() {
        const viewport = createTemporaryObject(imageViewportComponent, visualRoot, {
            "providerSource": ""
        })
        verify(viewport)
        const image = findChild(viewport, "staticImageA")
        const unavailable = "file:///no-such-licasa-preview.png"
        const fallback = Qt.resolvedUrl("../assets/licasa.png")
        wait(0)
        image.source = unavailable
        tryCompare(image, "status", Image.Error, 5000)

        const failureSpy = createSpy(viewport, "imageRequestFailed")
        viewport.imageRequestFailed.connect(function() { viewport.sourceOverride = fallback })
        viewport.providerSource = unavailable
        viewport.sourceOverride = unavailable
        viewport.requestCurrentImage()

        compare(failureSpy.count, 1)
        compare(viewport.pendingImageSlot, -1)
        compare(viewport.imageStatus, Image.Loading)
        tryCompare(viewport, "imageStatus", Image.Ready, 5000)
    }

    function test_failedPreviewGeometryChangeEndsLoading() {
        const viewport = createTemporaryObject(imageViewportComponent, visualRoot, {
            "providerSource": "",
            "previewPhase": true
        })
        verify(viewport)
        wait(0)
        const failureSpy = createSpy(viewport, "imageRequestFailed")
        // Revealing a failed opening can change its viewport geometry without
        // scheduling another image. A changed key alone is not replacement work.
        viewport.imageRequestFailed.connect(function() {
            viewport.previewSourceWidth += 1
        })
        viewport.providerSource = "file:///no-such-licasa-preview-geometry.png"
        tryCompare(failureSpy, "count", 1, 5000)
        compare(viewport.pendingImageSlot, -1)
        compare(viewport.decodePending, false)
        compare(viewport.imageStatus, Image.Error)
    }

    function test_parallelFullImageWaitsForPreviewThenPromotes() {
        const viewport = createTemporaryObject(imageViewportComponent, visualRoot, {
            "parallelFullResolutionEnabled": true
        })
        verify(viewport)
        tryCompare(viewport, "imageStatus", Image.Ready, 5000)
        verify(viewport.speculativeFullKey.indexOf("licasa_parallel=full") >= 0)
        verify(viewport.activeImageSlot !== 2)

        viewport.previewPhase = false
        tryCompare(viewport, "activeImageSlot", 2, 5000)
        compare(viewport.imageStatus, Image.Ready)
        verify(viewport.activeRequestKey.indexOf("licasa_parallel=full") >= 0)
        viewport.releaseStaticImages()
        compare(viewport.speculativeFullKey, "")
    }

    function test_floatingPlaybackSingleAndDoubleClicks() {
        const viewport = createControl(imageViewportComponent)
        viewport.floatingPlaybackEnabled = true
        tryCompare(viewport, "imageStatus", Image.Ready, 5000)
        const toggle = createSpy(viewport, "playbackToggleRequested")
        const fullscreen = createSpy(viewport, "enterFullscreenRequested")
        mouseClick(viewport, 100, 100, Qt.LeftButton)
        compare(toggle.count, 0)
        tryCompare(toggle, "count", 1, Qt.styleHints.mouseDoubleClickInterval + 500)
        mouseClick(viewport, 100, 100, Qt.LeftButton)
        tryCompare(toggle, "count", 2, Qt.styleHints.mouseDoubleClickInterval + 500)
        mouseDoubleClickSequence(viewport, 100, 100, Qt.LeftButton)
        compare(fullscreen.count, 1)
        wait(Qt.styleHints.mouseDoubleClickInterval + 50)
        compare(toggle.count, 2)
    }

    function test_floatingPlaybackIgnoresDragAndCancelledIntent() {
        const viewport = createControl(imageViewportComponent)
        viewport.floatingPlaybackEnabled = true
        tryCompare(viewport, "imageStatus", Image.Ready, 5000)
        const toggle = createSpy(viewport, "playbackToggleRequested")
        const move = createSpy(viewport, "windowMoveStarted")
        mouseDrag(viewport, 80, 80, 60, 20, Qt.LeftButton)
        compare(move.count, 1)
        wait(Qt.styleHints.mouseDoubleClickInterval + 50)
        compare(toggle.count, 0)
        mouseClick(viewport, 100, 100, Qt.LeftButton)
        viewport.playbackInteractionEnabled = false
        wait(Qt.styleHints.mouseDoubleClickInterval + 50)
        compare(toggle.count, 0)
        viewport.playbackInteractionEnabled = true
        mouseClick(viewport, 100, 100, Qt.LeftButton)
        viewport.fullScreenMode = true
        wait(Qt.styleHints.mouseDoubleClickInterval + 50)
        compare(toggle.count, 0)
        viewport.fullScreenMode = false
        viewport.floatingPlaybackEnabled = false
        mouseClick(viewport, 100, 100, Qt.LeftButton)
        wait(Qt.styleHints.mouseDoubleClickInterval + 50)
        compare(toggle.count, 0)
    }

    function test_windowMoveStartsOnlyOnceThePictureIsDragged() {
        const viewport = createControl(imageViewportComponent)
        tryCompare(viewport, "imageStatus", Image.Ready, 5000)
        const move = createSpy(viewport, "windowMoveStarted")
        const fullscreen = createSpy(viewport, "enterFullscreenRequested")
        // Where the release comes back, the move still starts with the press.
        mousePress(viewport, 80, 80, Qt.LeftButton)
        compare(move.count, 1)
        mouseRelease(viewport, 80, 80, Qt.LeftButton)

        // Wayland keeps the release, so only a real drag may start one there.
        viewport.windowMoveStartsOnDrag = true
        move.clear()
        wait(Qt.styleHints.mouseDoubleClickInterval + 50)
        mouseClick(viewport, 100, 100, Qt.LeftButton)
        wait(Qt.styleHints.mouseDoubleClickInterval + 50)
        mouseDoubleClickSequence(viewport, 100, 100, Qt.LeftButton)
        compare(fullscreen.count, 1)
        compare(move.count, 0)
        mouseDrag(viewport, 80, 80, 60, 20, Qt.LeftButton)
        compare(move.count, 1)

        // Pixel inspection pans the picture, motion photos included.
        viewport.windowedInspectionMode = true
        viewport.floatingPlaybackEnabled = true
        mouseDrag(viewport, 80, 80, 60, 20, Qt.LeftButton)
        compare(move.count, 1)
    }

    // A hand is never quite still, so a click or double-click may travel a little.
    function test_fittedPhotoMovesOnlyOnceItIsDragged() {
        const viewport = createControl(imageViewportComponent)
        tryCompare(viewport, "imageStatus", Image.Ready, 5000)
        viewport.fullScreenMode = true
        viewport.viewFitted = true
        const unfitted = createSpy(viewport, "disableFitModeRequested")
        const pan = createSpy(viewport, "panRequested")
        const distance = viewport.pointerStyleHints.startDragDistance
        mousePress(viewport, 100, 100, Qt.LeftButton)
        mouseMove(viewport, 100 + distance - 1, 101, -1, Qt.LeftButton)
        mouseRelease(viewport, 100 + distance - 1, 101, Qt.LeftButton)
        compare(unfitted.count, 0)
        compare(pan.count, 0)

        // A real drag takes the photo along from there, without a jump.
        mousePress(viewport, 100, 100, Qt.LeftButton)
        mouseMove(viewport, 100 + distance - 1, 100, -1, Qt.LeftButton)
        mouseMove(viewport, 100 + distance + 2, 100, -1, Qt.LeftButton)
        mouseRelease(viewport, 100 + distance + 2, 100, Qt.LeftButton)
        compare(unfitted.count, 1)
        compare(pan.count, 1)
        compare(pan.signalArguments[0][0], 3)

        // One that was zoomed or moved before follows at once.
        viewport.viewFitted = false
        pan.clear()
        mousePress(viewport, 100, 100, Qt.LeftButton)
        mouseMove(viewport, 101, 100, -1, Qt.LeftButton)
        mouseRelease(viewport, 101, 100, Qt.LeftButton)
        compare(pan.count, 1)
        compare(pan.signalArguments[0][0], 1)
    }

    // A double-click changes the view while its button is still down, and the window moves
    // under the pointer. The rest of that press must not pan the photo or drag the window.
    function test_pressEndsWhenFullScreenChanges() {
        const viewport = createControl(imageViewportComponent)
        tryCompare(viewport, "imageStatus", Image.Ready, 5000)
        viewport.windowMoveStartsOnDrag = true
        const pan = createSpy(viewport, "panRequested")
        const move = createSpy(viewport, "windowMoveStarted")
        mousePress(viewport, 100, 100, Qt.LeftButton)
        viewport.fullScreenMode = true
        mouseMove(viewport, 160, 130, -1, Qt.LeftButton)
        compare(pan.count, 0)
        mouseRelease(viewport, 160, 130, Qt.LeftButton)

        mousePress(viewport, 100, 100, Qt.LeftButton)
        viewport.fullScreenMode = false
        mouseMove(viewport, 160, 130, -1, Qt.LeftButton)
        compare(move.count, 0)
        mouseRelease(viewport, 160, 130, Qt.LeftButton)

        // The next press counts again.
        mouseDrag(viewport, 80, 80, 60, 20, Qt.LeftButton)
        compare(move.count, 1)
        viewport.fullScreenMode = true
        mouseDrag(viewport, 80, 80, 60, 20, Qt.LeftButton)
        verify(pan.count > 0)
    }

    // Zooming in a floating window can start pixel inspection while the button is down.
    function test_panStartsAtItsOwnPress() {
        const viewport = createControl(imageViewportComponent)
        tryCompare(viewport, "imageStatus", Image.Ready, 5000)
        viewport.windowMoveStartsOnDrag = true
        const pan = createSpy(viewport, "panRequested")
        mousePress(viewport, 100, 100, Qt.LeftButton)
        viewport.windowedInspectionMode = true
        mouseMove(viewport, 103, 102, -1, Qt.LeftButton)
        mouseRelease(viewport, 103, 102, Qt.LeftButton)
        compare(pan.count, 1)
        compare(pan.signalArguments[0][0], 3)
        compare(pan.signalArguments[0][1], 2)
    }

    function test_rawFastStageUsesBoundedProgressiveRequest() {
        const viewport = createControl(imageViewportComponent)
        viewport.previewPhase = false
        viewport.rawFastPhase = true
        const key = viewport.requestKey()
        verify(key.indexOf("licasa_stage=raw-fast") >= 0)
        verify(key.indexOf("licasa_width=320") >= 0)
        verify(key.indexOf("licasa_height=240") >= 0)
    }

    function test_rawFullDetailUsesInteractiveDevelopmentStage() {
        const viewport = createControl(imageViewportComponent)
        viewport.previewPhase = false
        viewport.rawFastPhase = false
        viewport.rawPreviewFirst = true
        const key = viewport.requestKey()
        verify(key.indexOf("licasa_stage=raw-interactive") >= 0)
        verify(key.indexOf("licasa_width=0") >= 0)
        verify(key.indexOf("licasa_height=0") >= 0)
    }

    function test_imageBackdropTracksPixelAlignedImageEdge() {
        const viewport = createControl(imageViewportComponent)
        viewport.fullScreenMode = true
        // DSC00326.dng is upright 4024 x 6048. At the default 70% fit in a
        // 1920 x 1080 view, the original backing began at 708.5 while the
        // photo was rounded to 709, exposing a thin transparent left strip.
        viewport.width = 1920
        viewport.height = 1080
        viewport.imageX = 708.5
        viewport.imageY = 162
        viewport.imageWidth = 4024
        viewport.imageHeight = 6048
        viewport.currentScale = 0.125
        compare(viewport.renderedImageX, 709)
        compare(viewport.visibleImageLeft, 709)
        compare(viewport.visibleImageRight, 1212)

        viewport.width = 320
        viewport.height = 240
        viewport.devicePixelRatio = 2.0
        viewport.imageX = 40.3
        viewport.imageY = 30.3
        viewport.imageWidth = 100
        viewport.imageHeight = 80
        viewport.currentScale = 0.8

        compare(viewport.renderedImageX, 40.5)
        compare(viewport.renderedImageY, 30.5)
        compare(viewport.visibleImageLeft, viewport.renderedImageX)
        compare(viewport.visibleImageTop, viewport.renderedImageY)
        compare(viewport.visibleImageRight, viewport.renderedImageRight)
        compare(viewport.visibleImageBottom, viewport.renderedImageBottom)
        verify(!viewport.pointHitsImage(40.4, 50))
        verify(viewport.pointHitsImage(40.5, 50))

        // A zoom may move the fit position; the backing still follows it.
        viewport.currentScale = 0.9
        viewport.imageX = 35.2
        compare(viewport.visibleImageLeft, viewport.renderedImageX)
        compare(viewport.visibleImageRight, viewport.renderedImageRight)
    }

    function test_rawFullDetailHasNoManualAction() {
        const viewport = createControl(imageViewportComponent)
        tryCompare(viewport, "imageStatus", Image.Ready, 5000)
        verify(!findChild(viewport, "loadRawFullDetail"))
    }

    function test_imageWheelZoomWorksInWindowedAndFullscreenModes() {
        const viewport = createControl(imageViewportComponent)
        tryCompare(viewport, "imageStatus", Image.Ready, 5000)
        const zoomSpy = createSpy(viewport, "zoomRequested")

        mouseMove(viewport, 100, 100)
        mouseWheel(viewport, 100, 100, 0, 120, Qt.NoButton)
        tryCompare(zoomSpy, "count", 1)
        verify(zoomSpy.signalArguments[0][0] > 1.0)
        fuzzyCompare(zoomSpy.signalArguments[0][1], 100, 0.01)
        fuzzyCompare(zoomSpy.signalArguments[0][2], 100, 0.01)

        viewport.fullScreenMode = true
        mouseWheel(viewport, 100, 100, 0, -120, Qt.NoButton)
        tryCompare(zoomSpy, "count", 2)
        verify(zoomSpy.signalArguments[1][0] < 1.0)

        // The wheel handler follows the displayed photo rather than claiming
        // the empty fullscreen backdrop.
        mouseWheel(viewport, 300, 100, 0, 120, Qt.NoButton)
        wait(20)
        compare(zoomSpy.count, 2)
    }

    function test_imageWheelUsesPrecisionPixelDeltaWhenAvailable() {
        const viewport = createControl(imageViewportComponent)
        compare(viewport.normalizedWheelDelta({
            "angleDelta": { "y": 1 },
            "pixelDelta": { "y": 2 }
        }), 12)
    }

    function test_imageWheelHonorsInteractionBlocking() {
        const viewport = createControl(imageViewportComponent)
        tryCompare(viewport, "imageStatus", Image.Ready, 5000)
        const zoomSpy = createSpy(viewport, "zoomRequested")
        viewport.interactionBlocked = true

        mouseMove(viewport, 100, 100)
        mouseWheel(viewport, 100, 100, 0, 120, Qt.NoButton)
        wait(20)
        compare(zoomSpy.count, 0)
    }

    function test_animatedImageAdvancesBeyondTheFirstFrame() {
        const viewport = createControl(animatedViewportComponent)
        tryCompare(viewport, "imageStatus", Image.Ready, 5000)
        tryVerify(function() { return viewport.animationFrameCount > 1 }, 5000)
        tryCompare(viewport, "activeImageSlot", -1, 5000)
        compare(viewport.pendingImageSlot, -1)

        const firstFrame = viewport.animationCurrentFrame
        tryVerify(function() {
            return viewport.animationCurrentFrame !== firstFrame
        }, 3000)
    }

    function test_editorSessionGroupsSliderChangesIntoOneUndoStep() {
        const session = createTemporaryObject(editorSessionComponent, testCase)
        verify(session)

        session.beginInteraction()
        session.setAdjustment("exposure", 0.2)
        session.setAdjustment("exposure", 0.6)
        session.finishInteraction()

        fuzzyCompare(session.exposure, 0.6, 0.000001)
        compare(session.undoStack.length, 1)
        session.undo()
        fuzzyCompare(session.exposure, 0.0, 0.000001)
        verify(session.canRedo)
        session.redo()
        fuzzyCompare(session.exposure, 0.6, 0.000001)
    }

    function test_editorSessionRejectsUnknownAndNonFiniteAdjustments() {
        const session = createTemporaryObject(editorSessionComponent, testCase)
        verify(session)
        const editSpy = createSpy(session, "editsChanged")

        session.setAdjustment("exposure", 0.4)
        fuzzyCompare(session.exposure, 0.4, 0.000001)
        session.setAdjustment("exposure", NaN)
        compare(session.exposure, 0.0)
        verify(Number.isFinite(session.exposure))

        const signalCount = editSpy.count
        session.setAdjustment("unexpectedProperty", 1.0)
        compare(editSpy.count, signalCount)
        compare(session.unexpectedProperty, undefined)

        session.updateDraftCrop(NaN, Infinity, -Infinity, NaN)
        verify(Number.isFinite(session.draftCropX))
        verify(Number.isFinite(session.draftCropY))
        verify(Number.isFinite(session.draftCropWidth))
        verify(Number.isFinite(session.draftCropHeight))
    }

    function test_editorSessionCropPresetIsAppliedAndUndoable() {
        const session = createTemporaryObject(editorSessionComponent, testCase)
        verify(session)

        session.beginCrop()
        session.applyCropPreset("16:9", 1200, 800)
        fuzzyCompare(session.draftCropX, 0.0, 0.000001)
        fuzzyCompare(session.draftCropY, 0.078125, 0.000001)
        fuzzyCompare(session.draftCropWidth, 1.0, 0.000001)
        fuzzyCompare(session.draftCropHeight, 0.84375, 0.000001)

        session.applyDraftCrop()
        compare(session.cropMode, false)
        fuzzyCompare(session.cropHeight, 0.84375, 0.000001)
        session.undo()
        fuzzyCompare(session.cropY, 0.0, 0.000001)
        fuzzyCompare(session.cropHeight, 1.0, 0.000001)
    }

    function test_editorSessionSupportsPortraitCropPreset() {
        const session = createTemporaryObject(editorSessionComponent, testCase)
        verify(session)

        session.beginCrop()
        session.applyCropPreset("4:5", 1200, 800)
        const pixelRatio = session.draftCropWidth * 1200
            / (session.draftCropHeight * 800)
        fuzzyCompare(pixelRatio, 4.0 / 5.0, 0.000001)
    }

    function test_editorSessionRotationPreservesCropCoordinates() {
        const session = createTemporaryObject(editorSessionComponent, testCase)
        verify(session)
        session.cropX = 0.1
        session.cropY = 0.2
        session.cropWidth = 0.5
        session.cropHeight = 0.4

        session.rotateRight()
        compare(session.quarterTurns, 1)
        fuzzyCompare(session.cropX, 0.4, 0.000001)
        fuzzyCompare(session.cropY, 0.1, 0.000001)
        fuzzyCompare(session.cropWidth, 0.4, 0.000001)
        fuzzyCompare(session.cropHeight, 0.5, 0.000001)

        session.undo()
        compare(session.quarterTurns, 0)
        fuzzyCompare(session.cropX, 0.1, 0.000001)
        fuzzyCompare(session.cropY, 0.2, 0.000001)
        fuzzyCompare(session.cropWidth, 0.5, 0.000001)
        fuzzyCompare(session.cropHeight, 0.4, 0.000001)
    }
    }
}
