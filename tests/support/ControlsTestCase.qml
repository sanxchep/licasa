import QtQuick
import QtTest
import "../../qml/components"
import "../../qml"

// The fixtures and helpers which the tst_controls*.qml files share. Controls are made
// in the item around the test case.
TestCase {
    id: testCase

    when: windowShown

    readonly property Component signalSpyComponent: Component {
        SignalSpy {}
    }

    readonly property Component settingsMenuComponent: Component {
        FullscreenSideMenu {
            width: 640
            height: 480
            fullscreen: true
            maximumImageMemoryMiB: 8192
            minimumImageMemoryMiB: 384
            maximumImageMemoryLimitMiB: 32768
        }
    }

    readonly property Component editorSidePanelComponent: Component {
        EditorSidePanel {
            width: 640
            height: 480
            hasImage: true
            panelOpen: false
        }
    }

    readonly property Component imageViewportComponent: Component {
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
            providerSource: Qt.resolvedUrl("../../assets/licasa.png").toString()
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

    readonly property Component editorCropCompositionComponent: Component {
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
        const control = createTemporaryObject(component, testCase.parent, { "x": 12, "y": 12 })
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

    function drawerControl(editor) {
        const control = createControl(editor ? editorSidePanelComponent : settingsMenuComponent)
        if (editor) {
            control.panelOpenChangedByUser.connect(function(open) { control.panelOpen = open })
        }
        return control
    }
}
