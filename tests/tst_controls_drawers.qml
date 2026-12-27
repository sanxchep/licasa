import QtQuick
import QtTest
import "../qml/components"
import "../qml"
import "support"

// The two side drawers and the scroll bar.
Item {
    id: visualRoot
    width: 640
    height: 480

    ControlsTestCase {
        name: "ControlsDrawers"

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
    }
}
