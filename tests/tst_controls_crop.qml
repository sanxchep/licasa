import QtQuick
import QtTest
import "../qml/components"
import "../qml"
import "support"

// The crop overlay and the crop controls.
Item {
    id: visualRoot
    width: 640
    height: 480

    ControlsTestCase {
        name: "ControlsCrop"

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
    }
}
