import QtQuick
import QtTest
import "../qml"
import "support"

// Closing and quitting while exports and saves are unfinished.
Item {
    width: 640
    height: 480

    PreloadTestCase {
        name: "ImagePreloadClose"

        function test_failedSaveAfterUndo_data() {
            return [{ tag: "direct", intent: false }, { tag: "captured-intent", intent: true }]
        }

        function test_failedSaveAfterUndo(data) {
            const main = makeMain()
            main.backgroundModeManager.enabled = true
            main.residentImageUrl = "file:///original.png"
            main.currentImageUrl = "file:///original.png"
            main.show()
            main.beginEditorInteraction()
            main.editorExposure = 0.5
            main.finishEditorInteraction()
            if (data.intent) {
                main.pendingCopyIntent = { source: String(main.residentImageUrl), revision: main.imageRevision,
                    edits: main.editorEditValues(), options: { copyOnly: true }, kind: "image",
                    hasAdjustments: main.editorHasAdjustments }
                main.undoEditorChange()
            }
            main.saveEditedImage("file:///copy.png")
            verify(main.imageSaveService.busy)
            if (!data.intent)
                main.undoEditorChange()
            compare(main.editorExposure, 0)
            main.imageSaveService.complete("Write failed")
            verify(main.failedSaveHasDraft)
            main.redoEditorChange()
            compare(main.editorExposure, 0.5)
            main.hideToBackground()
            verify(main.visible)
            verify(main.editPanelOpen)
        }

        function test_failedUneditedSaveDoesNotMarkNewDraft() {
            const main = makeMain()
            main.residentImageUrl = "file:///original.png"
            main.currentImageUrl = "file:///original.png"
            main.saveEditedImage("file:///copy.png")
            main.imageSaveService.complete("Write failed")
            verify(!main.failedSaveHasDraft)
            main.editorExposure = 0.5
            verify(!main.failedSaveHasDraft)
        }

        function test_saveDialogCapturesAdjustedDraft() {
            const main = makeMain()
            main.residentImageUrl = "file:///original.png"
            main.currentImageUrl = "file:///original.png"
            main.editorExposure = 0.5
            main.openSaveAsDialog(false)
            verify(main.pendingCopyIntent !== null)
            verify(main.pendingCopyIntent.hasAdjustments)
            compare(main.pendingCopyIntent.edits.exposure, 0.5)
        }

        function test_failedSaveUndoRedoRestoresCloseGuard() {
            const main = makeMain()
            main.backgroundModeManager.enabled = true
            main.residentImageUrl = "file:///original.png"
            main.currentImageUrl = "file:///original.png"
            main.show()
            main.beginEditorInteraction()
            main.editorExposure = 0.5
            main.finishEditorInteraction()
            main.saveEditedImage("file:///copy.png")
            main.imageSaveService.complete("Write failed")
            main.undoEditorChange()
            compare(main.editorExposure, 0)
            verify(main.failedSaveHasDraft)
            main.redoEditorChange()
            compare(main.editorExposure, 0.5)
            main.hideToBackground()
            verify(main.visible)
            verify(main.editPanelOpen)
            main.clearEditorSessionState(false, false)
            verify(!main.failedSaveHasDraft)
        }

        function test_failedSaveRecoveryClosesSettings() {
            const main = makeMain()
            main.residentImageUrl = "file:///original.png"
            main.currentImageUrl = "file:///original.png"
            main.show()
            main.editorExposure = 0.5
            main.saveEditedImage("file:///copy.png")
            main.imageSaveService.complete("Write failed")
            const settings = findChild(main, "settingsMenuButton").parent
            settings.panelOpen = true
            verify(settings.panelVisible)
            main.setEditPanelOpen(true)
            verify(!main.editPanelOpen)
            main.close()
            verify(main.visible)
            verify(!settings.panelOpen)
            verify(main.editPanelOpen)
        }

        function test_peerQuitRecoversFailedSaveOwner() {
            const main = makeMain()
            otherMainWindow = mainComponent.createObject(null)
            verify(otherMainWindow)
            otherMainWindow.windowManager = main.windowManager
            main.residentImageUrl = "file:///original.png"
            main.currentImageUrl = "file:///original.png"
            main.show()
            otherMainWindow.show()
            main.editorExposure = 0.5
            main.saveEditedImage("file:///copy.png")
            main.imageSaveService.complete("Write failed")
            main.fullScreenMode = false
            main.windowManager.quitBlocked("unsaved-edits")
            verify(main.fullScreenMode)
            verify(main.editPanelOpen)
            compare(main.editorExposure, 0.5)
            verify(!otherMainWindow.editPanelOpen)
        }

        function test_exportCloseGuard_data() {
            const rows = []
            for (const kind of ["motion", "animation"])
                for (const path of ["native", "background"])
                    for (const fullscreen of [true, false])
                        for (const failure of [false, true])
                            rows.push({tag: kind + "-" + path + "-" + fullscreen + "-" + failure,
                                       kind: kind, path: path, fullscreen: fullscreen, failure: failure})
            return rows
        }

        function test_exportCloseGuard(data) {
            const main = makeMain()
            const service = createTemporaryObject(exportServiceComponent, main)
            if (data.kind === "motion") main.motionPhotoExportService = service
            else main.animationExportService = service
            main.backgroundModeManager.enabled = true
            main.residentImageUrl = "file:///original.gif"
            main.currentImageUrl = "file:///original.gif"
            // Wait for the owner's activation before showing its transient status window.
            main.show(); main.requestActivate()
            tryCompare(main, "active", true)
            verify(!main.fileDialogVisible)
            main.fullScreenMode = data.fullscreen
            service.busy = true
            if (data.path === "native") main.close()
            else main.hideToBackground()
            wait(20)
            verify(main.visible)
            compare(String(main.residentImageUrl), "file:///original.gif")
            const dialog = findChild(main, "exportCloseWindow")
            verify(dialog.visible)
            compare(main.fullScreenMode, data.fullscreen)
            dialog.close()
            verify(dialog.visible)
            main.residentImageUrl = "file:///other.gif"
            service.complete("file:///original.gif", "file:///output.gif", data.failure ? "Write failed" : "")
            compare(main.closeExportResults.length, 1)
            compare(main.closeExportResults[0].detail, data.failure ? "Write failed" : "output.gif")
            verify(dialog.visible)
            dialog.close()
            verify(!dialog.visible)
            verify(!main.exportCloseFeedbackActive)
            main.close()
            tryCompare(main, "visible", false)
        }

        function test_closeWaitsForBothWindowExports() {
            const main = makeMain()
            const motion = createTemporaryObject(exportServiceComponent, main)
            const animation = createTemporaryObject(exportServiceComponent, main)
            main.motionPhotoExportService = motion
            main.animationExportService = animation
            main.backgroundModeManager.enabled = true
            main.show(); main.requestActivate()
            tryCompare(main, "active", true)
            motion.busy = true; animation.busy = true
            main.hideToBackground()
            verify(main.closeMotionPending && main.closeAnimationPending)
            motion.complete("file:///a", "file:///a.mp4", "")
            main.dismissCloseExportFeedback()
            verify(main.exportCloseFeedbackActive)
            animation.complete("file:///b", "file:///b.gif", "Write failed")
            compare(main.closeExportResults.length, 2)
            compare(main.closeExportResults[0].detail, "a.mp4")
            compare(main.closeExportResults[1].detail, "Write failed")
            wait(2100)
            verify(findChild(main, "exportCloseWindow").visible)
            main.dismissCloseExportFeedback()
            verify(!main.exportCloseFeedbackActive)
        }

        function test_exportFeedbackLongResultCanScrollWithKeyboard() {
            const main = makeMain()
            const service = createTemporaryObject(exportServiceComponent, main)
            main.animationExportService = service
            main.show(); main.requestActivate()
            tryCompare(main, "active", true)
            service.busy = true
            main.close()
            service.complete("file:///a", "file:///a.gif", "Long error ".repeat(150))
            const dialog = findChild(main, "exportCloseWindow")
            const results = findChild(dialog, "exportCloseResults")
            tryVerify(function() { return results.contentHeight > results.height })
            dialog.requestActivate()
            results.forceActiveFocus()
            tryVerify(function() { return results.activeFocus })
            keyClick(Qt.Key_PageDown)
            verify(results.contentY > 0)
            dialog.close()
            verify(!main.exportCloseFeedbackActive)
        }

        function test_exportAfterNavigation_data() {
            return [ { tag: "motion-success", motion: true, error: "" },
                     { tag: "motion-failure", motion: true, error: "Write failed" },
                     { tag: "animation-success", motion: false, error: "" },
                     { tag: "animation-failure", motion: false, error: "Write failed" } ]
        }

        function test_exportAfterNavigation(data) {
            const main = makeMain()
            const service = createTemporaryObject(exportServiceComponent, main)
            if (data.motion) main.motionPhotoExportService = service
            else main.animationExportService = service
            main.show()
            main.residentImageUrl = "file:///original.gif"
            main.currentImageUrl = "file:///original.gif"
            service.busy = true
            main.loadImageUrl("file:///next.png", true)
            service.complete("file:///original.gif", "file:///output.gif", data.error)
            const dialog = findChild(main, "exportCloseWindow")
            verify(dialog.visible)
            compare(main.closeExportResults.length, 1)
            compare(main.closeExportResults[0].detail, data.error || "output.gif")
            main.close()
            verify(main.visible)
            main.dismissCloseExportFeedback()
        }

        function test_saveCloseGuard_data() {
            return [ { tag: "success", error: "" }, { tag: "failure", error: "Write failed" } ]
        }

        function test_saveCloseGuard(data) {
            const main = makeMain()
            main.show()
            main.residentImageUrl = "file:///original.png"
            main.currentImageUrl = "file:///original.png"
            main.editorExposure = 0.5
            main.saveEditedImage("file:///copy.png")
            compare(main.ownedSaveKind, "image")
            main.close()
            verify(main.visible)
            const dialog = findChild(main, "exportCloseWindow")
            verify(dialog.visible)
            main.imageSaveService.complete(data.error)
            compare(main.closeExportResults.length, 1)
            compare(main.closeExportResults[0].detail, data.error || "copy.png")
            verify(dialog.visible)
            main.dismissCloseExportFeedback()
            if (data.error) {
                main.close()
                verify(main.visible)
                compare(main.editorExposure, 0.5)
                verify(main.fullScreenMode)
                verify(main.editPanelOpen)
            }
        }

        function test_multipleExportsWaitForBoth() {
            const main = makeMain()
            const motion = createTemporaryObject(exportServiceComponent, main)
            const animation = createTemporaryObject(exportServiceComponent, main)
            main.motionPhotoExportService = motion
            main.animationExportService = animation
            main.show()
            motion.busy = true
            animation.busy = true
            main.close()
            verify(main.closeMotionPending && main.closeAnimationPending)
            motion.complete("file:///a", "file:///a.mp4", "")
            main.dismissCloseExportFeedback()
            verify(main.exportCloseFeedbackActive)
            animation.complete("file:///b", "file:///b.gif", "Write failed")
            compare(main.closeExportResults.length, 2)
            main.dismissCloseExportFeedback()
            verify(!main.exportCloseFeedbackActive)
        }

        function test_sourceResetDiscardsPendingNumericEntry_data() {
            return [{ tag: "neutral", exposure: 0 }, { tag: "edited", exposure: .4 }]
        }

        function test_sourceResetDiscardsPendingNumericEntry(data) {
            const main = makeMain()
            main.fullScreenMode = true
            main.show()
            main.requestActivate()
            tryCompare(main, "active", true)
            main.editPanelOpen = true
            main.editorExposure = data.exposure
            const row = findChild(main, "editorExposureControl")
            const input = findChild(row, "adjustmentValueInput")
            verify(input)
            input.forceActiveFocus()
            compare(main.activeFocusItem, input)
            input.text = "25"
            input.dirty = true
            main.clearEditorSessionState(true)
            compare(main.editorExposure, 0)
            compare(input.text, "0")
            compare(input.dirty, false)
            input.finishEditing(true)
            compare(main.editorExposure, 0)
            main.undoEditorChange()
            compare(main.editorExposure, 0)
        }
    }
}
