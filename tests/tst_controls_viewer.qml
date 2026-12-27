import QtQuick
import QtTest
import "../qml/components"
import "../qml"
import "support"

// Viewer chrome: playback, buttons and notices.
Item {
    id: visualRoot
    width: 640
    height: 480

    ControlsTestCase {
        name: "ControlsViewer"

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
            id: notificationCenterComponent

            NotificationCenter {
                width: 500
                height: 360
                appVisible: true
                fullScreenMode: true
            }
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
    }
}
