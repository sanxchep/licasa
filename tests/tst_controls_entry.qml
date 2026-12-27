import QtQuick
import QtTest
import "../qml/components"
import "../qml"
import "support"

// Typed numbers, export ranges and sliders.
Item {
    id: visualRoot
    width: 640
    height: 480

    ControlsTestCase {
        name: "ControlsEntry"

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
    }
}
