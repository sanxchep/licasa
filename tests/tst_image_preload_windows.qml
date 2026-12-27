import QtQuick
import QtTest
import "../qml"
import "support"

// Editor and frame saves with two windows.
Item {
    width: 640
    height: 480

    Component {
        id: frameCoordinatorStub
        QtObject {
            property bool canSaveFrame: true
            property var service
            function saveCurrentFrame(source, destination, options, owner) {
                return service.saveFrame(source, destination, owner)
            }
        }
    }

    PreloadTestCase {
        name: "ImagePreloadWindows"

        function test_ownedSaveNavigation_data() {
            const rows = []
            for (const kind of ["image", "frame"])
                for (const error of ["", "Write failed"])
                    rows.push({ tag: kind + (error ? "-failure" : "-success"), kind: kind, error: error })
            return rows
        }

        function test_ownedSaveNavigation(data) {
            const windows = makeSaveWindows()
            const owner = windows[0]
            const peer = windows[1]
            owner.show()
            if (data.kind === "image") owner.saveEditedImage("file:///saved-copy.png")
            else {
                owner.motionPhotoFrameSaveCoordinator = createTemporaryObject(frameCoordinatorStub, owner,
                                                                               { service: owner.imageSaveService })
                owner.saveCurrentMotionFrame("file:///saved-copy.png")
            }
            compare(owner.ownedSaveKind, data.kind)
            owner.loadImageUrl("file:///new-photo.png", true)
            compare(owner.pendingSaveKind, "")
            owner.imageSaveService.complete(data.error)
            const dialog = findChild(owner, "exportCloseWindow")
            verify(dialog.visible)
            compare(owner.closeExportResults.length, 1)
            compare(owner.closeExportResults[0].detail, data.error || "saved-copy.png")
            verify(!findChild(peer, "exportCloseWindow").visible)
            const center = findChild(owner, "notificationCenter")
            verify(!center.toastVisible || center.toastOperationKey !== "save")
            owner.close()
            verify(owner.visible)
            owner.dismissCloseExportFeedback()
        }

        // Exercise the production Main and shared-service signals without writing photos.
        function makeSaveWindows() {
            const first = makeMain()
            const second = makeMain()
            mainWindow = first
            otherMainWindow = second
            second.imageSaveService = first.imageSaveService
            const windows = [first, second]
            for (let index = 0; index < windows.length; ++index) {
                const main = windows[index]
                main.viewerPreferences.fullResolutionRenderingEnabled = false
                const image = findChild(main, "imageViewport")
                image.sourceOverride = "image://previewtest/save-window-" + index + "?licasa_stage=full"
                main.loadImageUrl("file:///shared.png", true)
            }
            tryVerify(function() { return testPreviewRequests.requests().length === 2 }, 5000)
            for (const request of testPreviewRequests.requests())
                verify(testPreviewRequests.release(request.id, false))
            for (const main of windows)
                tryCompare(findChild(main, "imageViewport"), "imageStatus", Image.Ready, 5000)
            first.beginEditorInteraction()
            first.editorExposure = 0.1
            first.finishEditorInteraction()
            second.beginEditorInteraction()
            second.editorExposure = 0.7
            second.finishEditorInteraction()
            second.beginEditorInteraction()
            second.editorContrast = 0.3
            second.finishEditorInteraction()
            second.undoEditorChange()
            return windows
        }

        function verifyPeerEdits(peer, previewKey, revision) {
            compare(String(peer.residentImageUrl), "file:///shared.png")
            compare(String(peer.currentImageUrl), "file:///shared.png")
            compare(peer.editorExposure, 0.7)
            compare(peer.editorContrast, 0)
            compare(peer.editorHasAdjustments, true)
            compare(peer.imageRevision, revision)
            compare(findChild(peer, "imageViewport").activeRequestKey, previewKey)
            compare(peer.editorSaveStatus, "")
            compare(peer.pendingSaveKind, "")
            const notices = findChild(peer, "notificationHistoryButton").parent
            compare(notices.notifications.filter(function(entry) {
                return entry.operationKey === "save"
            }).length, 0)
            peer.redoEditorChange()
            compare(peer.editorContrast, 0.3)
            peer.undoEditorChange()
            peer.undoEditorChange()
            compare(peer.editorExposure, 0)
            peer.redoEditorChange()
            compare(peer.editorExposure, 0.7)
        }

        function test_cancelledWorkSaysNothingChanged_data() {
            return [{ tag: "image", kind: "image" }, { tag: "frame", kind: "frame" },
                    { tag: "motion", kind: "motion" }, { tag: "animation", kind: "animation" }]
        }

        // The toast's Cancel reaches the service this window started, and the result
        // says that nothing was changed. A cancelled save keeps the edits.
        function test_cancelledWorkSaysNothingChanged(data) {
            const saving = data.kind === "image" || data.kind === "frame"
            const main = saving ? makeSaveWindows()[0] : makeMain()
            const service = saving ? main.imageSaveService
                                   : createTemporaryObject(exportServiceComponent, main)
            if (data.kind === "motion")
                main.motionPhotoExportService = service
            else if (data.kind === "animation")
                main.animationExportService = service
            if (!saving) {
                main.residentImageUrl = "file:///original.gif"
                main.currentImageUrl = "file:///original.gif"
            }
            main.fullScreenMode = true
            main.show()
            if (data.kind === "image") {
                main.saveEditedImage("file:///saved-copy.png")
            } else if (data.kind === "frame") {
                main.motionPhotoFrameSaveCoordinator = createTemporaryObject(frameCoordinatorStub, main,
                                                                             { service: service })
                main.saveCurrentMotionFrame("file:///saved-copy.png")
            } else {
                service.busy = true
            }
            const key = saving ? "save" : data.kind + "-export"
            const center = findChild(main, "notificationCenter")
            verify(center.isLoading(key))
            const chip = findChild(center, "notificationCancel")
            tryCompare(chip, "visible", true)
            mouseClick(chip)
            compare(service.cancelRequests, 1)
            compare(center.toastTitle, "Cancelling…")
            verify(!chip.visible)
            if (saving)
                service.cancelled()
            else
                service.cancelled("file:///original.gif")
            verify(!center.isLoading(key))
            const entries = center.notifications.filter(function(entry) { return entry.operationKey === key })
            compare(entries.length, 1)
            compare(entries[0].category, "info")
            compare(entries[0].title, saving ? "Save cancelled" : "Export cancelled")
            compare(entries[0].detail, "No file was changed.")
            if (saving) {
                compare(main.pendingSaveKind, "")
                compare(main.ownedSaveKind, "")
                compare(main.editorExposure, 0.1)
                compare(main.editorSaveStatus, "")
            }
        }

        function test_multiwindowSavePreservesPeerEdits_data() {
            return [ { tag: "overwrite", destination: "file:///shared.png" },
                     { tag: "save-as", destination: "file:///saved-copy.png" } ]
        }

        function test_overwriteShortcutWaitsForConsent() {
            const windows = makeSaveWindows()
            const main = windows[0]
            const service = main.imageSaveService
            const editor = findChild(main, "editorMenuButton").parent
            const shortcut = findChild(main, "overwriteSaveShortcut")
            shortcut.activated()
            compare(main.editPanelOpen, true)
            compare(editor.overwriteConfirmationOpen, true)
            compare(service.pending, null)
            findChild(main, "editorOverwriteNoButton").clicked()
            compare(service.pending, null)
            shortcut.activated()
            findChild(main, "editorOverwriteYesButton").clicked()
            verify(service.pending)
            compare(String(service.pending.destination), String(main.residentImageUrl))
            compare(service.pending.owner, main)
            service.complete("")
        }

        function test_exportAndLateSaveResultsPreserveNewerEdits() {
            const windows = makeSaveWindows()
            const main = windows[0]
            const peer = windows[1]
            const peerExposure = peer.editorExposure
            main.editorExposure = .2
            main.saveEditedImage("file:///copy.png")
            main.editorExposure = .8
            main.imageSaveService.complete("")
            compare(main.editorExposure, .8)
            compare(String(main.residentImageUrl), "file:///shared.png")
            main.pendingCopyIntent = { source: String(main.residentImageUrl), revision: main.imageRevision,
                edits: main.editorEditValues(), options: { format: "webp", scale: .5, copyOnly: true }, kind: "export" }
            main.saveEditedImage("file:///export.webp")
            compare(main.imageSaveService.pending.options.format, "webp")
            main.imageSaveService.complete("")
            compare(String(main.residentImageUrl), "file:///shared.png")
            compare(main.editorExposure, .8)
            compare(peer.editorExposure, peerExposure)
        }

        function test_copyIgnoresCustomExportOptions() {
            const windows = makeSaveWindows()
            const main = windows[0]
            main.editorExportFormat = "webp"
            main.editorExportScale = .5
            main.saveEditedImage("file:///copy.png")
            compare(main.imageSaveService.pending.options.format, "original")
            compare(main.imageSaveService.pending.options.scale, 1)
            main.imageSaveService.complete("")
        }

        function test_saveCopyDefaultsKeepFormatAndFullResolution() {
            const windows = makeSaveWindows()
            const main = windows[0]
            compare(main.editorExportFormat, "original")
            compare(main.editorExportScale, 1)
            compare(String(main.suggestedSaveAsUrl()), "file:///shared-edited.png")
            main.saveEditedImage("file:///shared-edited.png")
            const request = main.imageSaveService.pending
            compare(String(request.source), "file:///shared.png")
            compare(String(request.destination), "file:///shared-edited.png")
            compare(request.options.format, "original")
            compare(request.options.scale, 1)
            main.imageSaveService.complete("")
        }

        function test_multiwindowSavePreservesPeerEdits(data) {
            const windows = makeSaveWindows()
            const owner = windows[0]
            const peer = windows[1]
            const key = findChild(peer, "imageViewport").activeRequestKey
            const revision = peer.imageRevision
            if (data.tag === "overwrite")
                owner.saveCurrentImage()
            else
                owner.saveEditedImage(data.destination)
            compare(owner.pendingSaveKind, "image")
            compare(owner.imageSaveService.pending.edits.exposure, 0.1)
            owner.imageSaveService.complete("")
            compare(owner.editorHasAdjustments, false)
            compare(String(owner.residentImageUrl), data.destination)
            compare(owner.pendingSaveKind, "")
            verify(owner.editorSaveStatus.indexOf("Saved ") === 0)
            verifyPeerEdits(peer, key, revision)
        }

        function test_multiwindowSaveFailurePreservesBothEditors_data() {
            return [ { tag: "synchronous", synchronous: true },
                     { tag: "asynchronous", synchronous: false } ]
        }

        function test_multiwindowSaveFailurePreservesBothEditors(data) {
            const windows = makeSaveWindows()
            const owner = windows[0]
            const peer = windows[1]
            const key = findChild(peer, "imageViewport").activeRequestKey
            const revision = peer.imageRevision
            owner.imageSaveService.rejectImmediately = data.synchronous
            owner.saveCurrentImage()
            if (!data.synchronous)
                owner.imageSaveService.complete("Save refused")
            compare(owner.editorSaveStatus, "Save refused")
            compare(owner.pendingSaveKind, "")
            compare(owner.editorExposure, 0.1)
            compare(owner.editorHasAdjustments, true)
            owner.undoEditorChange()
            compare(owner.editorExposure, 0)
            verifyPeerEdits(peer, key, revision)
        }

        function test_multiwindowBusyRejectionDoesNotStealSave() {
            const windows = makeSaveWindows()
            const owner = windows[0]
            const peer = windows[1]
            owner.saveCurrentImage()
            peer.saveCurrentImage()
            compare(peer.pendingSaveKind, "")
            // A direct competing caller is rejected synchronously by the shared service.
            compare(owner.imageSaveService.save("file:///shared.png", "file:///other.png",
                                                {}, {}, peer), false)
            compare(owner.pendingSaveKind, "image")
            compare(owner.editorSaveStatus, "")
            compare(owner.imageSaveService.pending.owner, owner)
            owner.imageSaveService.complete("")
            compare(owner.editorHasAdjustments, false)
            compare(peer.editorExposure, 0.7)
            compare(peer.editorHasAdjustments, true)
        }

        function test_saveCompletionAfterNavigationDoesNotResetNewSession() {
            const windows = makeSaveWindows()
            const owner = windows[0]
            owner.saveCurrentImage()
            owner.loadImageUrl("file:///another.png", true)
            owner.loadImageUrl("file:///shared.png", true)
            owner.editorExposure = 0.9
            owner.imageSaveService.complete("")
            compare(owner.editorExposure, 0.9)
            compare(owner.editorHasAdjustments, true)
            compare(owner.editorSaveStatus, "")
            compare(String(owner.residentImageUrl), "file:///shared.png")
            compare(owner.pendingSaveKind, "")
        }

        function test_unownedOrStaleResultCannotResetEditor() {
            const windows = makeSaveWindows()
            const owner = windows[0]
            const peer = windows[1]
            const service = owner.imageSaveService
            // A matching window alone is insufficient without a pending image save.
            service.saveCompleted("file:///shared.png", "file:///stale.png", peer)
            compare(peer.editorExposure, 0.7)
            compare(String(peer.residentImageUrl), "file:///shared.png")
            owner.saveCurrentImage()
            service.saveCompleted("file:///shared.png", "file:///foreign.png", null)
            service.frameSaveCompleted("file:///shared.png", "file:///frame.png", owner)
            service.frameSaveFailed("file:///shared.png", "Foreign frame failure", peer)
            compare(owner.pendingSaveKind, "image")
            compare(owner.editorHasAdjustments, true)
            service.complete("")
            compare(owner.editorHasAdjustments, false)
            compare(peer.editorHasAdjustments, true)
        }

        function test_frameSaveNotificationsBelongToInitiator_data() {
            return [ { tag: "success", error: "" }, { tag: "failure", error: "Frame refused" } ]
        }

        function test_frameSaveNotificationsBelongToInitiator(data) {
            const windows = makeSaveWindows()
            const owner = windows[0]
            const peer = windows[1]
            owner.pendingSaveKind = "frame"
            const service = owner.imageSaveService
            if (data.error)
                service.frameSaveFailed("file:///shared.png", data.error, owner)
            else
                service.frameSaveCompleted("file:///shared.png", "file:///frame.png", owner)
            compare(owner.pendingSaveKind, "")
            compare(owner.editorExposure, 0.1)
            compare(peer.editorExposure, 0.7)
            const notices = findChild(peer, "notificationHistoryButton").parent
            compare(notices.notifications.filter(function(entry) {
                return entry.operationKey === "save"
            }).length, 0)
            const ownNotices = findChild(owner, "notificationHistoryButton").parent
            const results = ownNotices.notifications.filter(function(entry) {
                return entry.operationKey === "save"
            })
            compare(results.length, 1)
            compare(results[0].title, data.error ? "Frame could not be saved" : "Frame saved")
        }
    }
}
