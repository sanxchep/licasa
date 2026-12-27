import QtQuick
import QtTest
import "../qml/components"
import "../qml"
import "support"

// The editor's save footer, tabs and session.
Item {
    id: visualRoot
    width: 640
    height: 480

    ControlsTestCase {
        id: testCase
        name: "ControlsEditor"

        Component {
            id: editorSessionComponent
            EditorSession {}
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
