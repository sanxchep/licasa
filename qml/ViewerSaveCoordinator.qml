import QtQuick
import "FileUrls.js" as FileUrls

// One viewer window's file pickers, saves and exports, and the results it shows
// when asked to close while that work is still running. Main.qml keeps the
// public names (aliases and forwarding functions) used by shortcuts, tests,
// diagnostics and C++.
Item {
    id: coordinator

    required property var viewer
    required property var notifications
    required property var sidePanel
    required property var settingsMenu
    required property var viewport
    required property var statusWindow

    property bool failedSaveHasDraft: false

    property bool ownsMotionExport: false

    property bool ownsAnimationExport: false

    property int motionExportGeneration: 0

    property int animationExportGeneration: 0

    property string pendingSaveKind: ""

    property string ownedSaveKind: ""

    property bool exportCloseFeedbackActive: false

    property bool closeMotionPending: false

    property bool closeAnimationPending: false

    property bool closeSavePending: false

    property bool closeSaveParticipated: false

    property var closeExportResults: []

    property string pendingSavedEdits: ""

    property bool pendingSaveHadAdjustments: false

    property var pendingCopyIntent: null

    readonly property bool fileDialogVisible: Boolean(
        (openDialogLoader.active && !openDialogLoader.dialog && openDialogLoader.status !== Loader.Error)
        || (saveDialogLoader.active && !saveDialogLoader.dialog && saveDialogLoader.status !== Loader.Error)
        || (frameSaveDialogLoader.active && !frameSaveDialogLoader.dialog && frameSaveDialogLoader.status !== Loader.Error)
        || (temporalExportCoordinatorLoader.active && !temporalExportCoordinatorLoader.item
            && temporalExportCoordinatorLoader.status !== Loader.Error)
        || (openDialogLoader.dialog && openDialogLoader.dialog.visible)
        || (saveDialogLoader.dialog && (saveDialogLoader.dialog.visible
                                          || saveDialogLoader.dialog.confirmationPending))
        || (frameSaveDialogLoader.dialog && (frameSaveDialogLoader.dialog.visible
                                               || frameSaveDialogLoader.dialog.confirmationPending))
        || (temporalExportCoordinatorLoader.endpoint && temporalExportCoordinatorLoader.endpoint.dialogVisible))

    property var dialogFocusTarget: null

    function rememberDialogFocus() {
        dialogFocusTarget = viewer.activeFocusItem
    }

    function restoreDialogFocus() {
        const target = dialogFocusTarget
        dialogFocusTarget = null
        Qt.callLater(function() {
            if (target && target.visible && target.enabled)
                target.forceActiveFocus(Qt.OtherFocusReason)
            else if (!viewer.hasImage() && viewport.focusOpenAction())
                return
            else
                viewer.contentItem.forceActiveFocus(Qt.OtherFocusReason)
        })
    }

    function reportDialogFailure(message) {
        notifications.finish("dialog", "error", qsTr("File picker unavailable"), message)
        restoreDialogFocus()
    }

    function reportDestinationRejected(message) {
        notifications.finish("dialog", "error", qsTr("Export not started"), message)
    }

    // The save service is shared by every window. While another window's save
    // holds it, a request whose picker or confirmation has already closed cannot
    // start: report it as the failed save it is, and keep the draft protected.
    function reportSaveRefused(frame) {
        if (ownedSaveKind.length > 0)
            return
        const message = qsTranslate("ImageSaveService", "Another image is still being saved.")
        viewer.editorSaveStatus = message
        if (!frame && viewer.editorHasAdjustments)
            failedSaveHasDraft = true
        notifications.finish("save", "error",
            frame ? qsTr("Frame could not be saved") : qsTr("Image could not be saved"), message)
    }

    function connectFileDialog(dialog, chosen, openNow = true) {
        dialog.fileChosen.connect(chosen)
        dialog.openFailed.connect(coordinator.reportDialogFailure)
        if (dialog.destinationRejected !== undefined)
            dialog.destinationRejected.connect(coordinator.reportDestinationRejected)
        dialog.accepted.connect(function() {
            if (!dialog.confirmationPending)
                coordinator.restoreDialogFocus()
        })
        dialog.rejected.connect(coordinator.restoreDialogFocus)
        if (dialog.confirmation !== undefined) {
            dialog.confirmation.accepted.connect(coordinator.restoreDialogFocus)
            dialog.confirmation.rejected.connect(coordinator.restoreDialogFocus)
        }
        if (openNow)
            dialog.openSafely()
    }

    function resetFailedDialog(loader: Loader) {
        if (loader.status !== Loader.Error)
            return
        reportDialogFailure(qsTr("The file picker could not be loaded. Check the installation and try again."))
        failedDialogResetTimer.pendingLoaders = failedDialogResetTimer.pendingLoaders.concat([loader])
        failedDialogResetTimer.restart()
    }

    Timer {
        id: failedDialogResetTimer
        property var pendingLoaders: []
        interval: 0
        repeat: false
        onTriggered: {
            const failed = pendingLoaders
            pendingLoaders = []
            for (let index = 0; index < failed.length; ++index) {
                const loader = failed[index]
                if (loader && loader.status === Loader.Error) {
                    loader.active = false
                    loader.source = ""
                }
            }
        }
    }

    function openFileDialog() {
        if (fileDialogVisible)
            return
        rememberDialogFocus()
        if (openDialogLoader.dialog) {
            openDialogLoader.dialog.openSafely()
            return
        }

        if (!openDialogLoader.active) {
            openDialogLoader.setSource(
                "qrc:/Licasa/qml/OpenDialog.qml",
                { "formatSupport": viewer.formatSupport }
            )
            openDialogLoader.active = true
        }
    }

    function suggestedSaveAsUrl() {
        return FileUrls.suggestedEditedCopy(viewer.residentImageUrl, "original",
                                           viewer.formatSupport.saveNameFilters)
    }

    function suggestedFrameSaveAsUrl() {
        return FileUrls.suggestedCopy(viewer.residentImageUrl, "frame", "png")
    }

    property url frameSaveSourceAtOpen: ""

    property int frameSaveGenerationAtOpen: -1

    property var frameSaveCoordinatorAtOpen: null

    function acceptFrameDestination(destinationUrl) {
        if (String(viewer.residentImageUrl) === String(frameSaveSourceAtOpen)
                && viewer.imageSessionGeneration === frameSaveGenerationAtOpen
                && viewer.motionPhotoFrameSaveCoordinator === frameSaveCoordinatorAtOpen)
            saveCurrentMotionFrame(destinationUrl)
        else
            reportDestinationRejected(qsTr("The photo changed. Open the save dialog again. No file was saved."))
    }

    function saveCurrentMotionFrame(destinationUrl) {
        if (!viewer.editorSourceAvailable || !FileUrls.isLocal(viewer.residentImageUrl)
                || !FileUrls.isLocal(destinationUrl) || !viewer.motionPhotoFrameSaveCoordinator) {
            return
        }
        // Before canSaveFrame, which is also false while the service is busy.
        if (viewer.imageSaveService.busy) {
            reportSaveRefused(true)
            return
        }
        if (!viewer.motionPhotoFrameSaveCoordinator.canSaveFrame)
            return

        pendingSaveKind = "frame"
        ownedSaveKind = "frame"
        viewer.motionPhotoFrameSaveCoordinator.saveCurrentFrame(
            viewer.residentImageUrl,
            destinationUrl,
            { "scale": 1.0, "quality": 95 },
            viewer
        )
    }

    function openFrameSaveAsDialog() {
        if (fileDialogVisible || (frameSaveDialogLoader.active && !frameSaveDialogLoader.dialog)
                || !viewer.editorSourceAvailable
                || viewer.imageSaveService.busy
                || !viewer.motionPhotoFrameSaveCoordinator
                || !viewer.motionPhotoFrameSaveCoordinator.canSaveFrame) {
            return
        }

        if (frameSaveDialogLoader.dialog && (String(frameSaveSourceAtOpen) !== String(viewer.residentImageUrl)
                || frameSaveGenerationAtOpen !== viewer.imageSessionGeneration
                || frameSaveCoordinatorAtOpen !== viewer.motionPhotoFrameSaveCoordinator))
            frameSaveDialogLoader.dialog.retrySelection = null
        // The frame is read when the destination is accepted: hold the one on screen.
        if (viewer.motionPhotoSession && viewer.motionPhotoSession.playing)
            viewer.motionPhotoSession.pause()
        rememberDialogFocus()
        frameSaveSourceAtOpen = viewer.residentImageUrl
        frameSaveGenerationAtOpen = viewer.imageSessionGeneration
        frameSaveCoordinatorAtOpen = viewer.motionPhotoFrameSaveCoordinator
        const suggestion = suggestedFrameSaveAsUrl()
        if (frameSaveDialogLoader.dialog) {
            frameSaveDialogLoader.dialog.suggestedFile = suggestion
            frameSaveDialogLoader.dialog.openSafely()
            return
        }

        if (!frameSaveDialogLoader.active) {
            frameSaveDialogLoader.setSource(
                "qrc:/Licasa/qml/FrameSaveDialog.qml",
                {
                    "formatSupport": viewer.formatSupport,
                    "suggestedFile": suggestion
                }
            )
            frameSaveDialogLoader.active = true
        }
    }

    function startImageSave(destinationUrl, exportValues) {
        viewer.finishPendingEditorInput(true)
        if (!viewer.editorSourceIsCurrent()) return
        if (!FileUrls.isLocal(viewer.residentImageUrl) || !FileUrls.isLocal(destinationUrl)
                || viewer.editorCropMode)
            return
        if (viewer.imageSaveService.busy) {
            reportSaveRefused(false)
            return
        }

        viewer.editorSaveStatus = ""
        viewer.stopMotionPhotoPlaybackForLifecycle()
        pendingSaveKind = "image"
        ownedSaveKind = "image"
        pendingSavedEdits = JSON.stringify(viewer.editorEditValues())
        pendingSaveHadAdjustments = viewer.editorHasAdjustments
        viewer.imageSaveService.save(
            viewer.residentImageUrl,
            destinationUrl,
            viewer.editorEditValues(),
            exportValues,
            viewer, viewer.editorSourceVersion
        )
    }

    function saveEditedImage(destinationUrl) {
        if (!pendingCopyIntent) {
            startImageSave(destinationUrl, { "format": "original", "scale": 1.0, "quality": 95, "copyOnly": true })
            return
        }
        const intent = pendingCopyIntent
        pendingCopyIntent = null
        if (intent.source !== String(viewer.residentImageUrl) || intent.revision !== viewer.imageRevision) {
            viewer.editorSaveStatus = qsTr("The open image changed. Start the export again.")
            return
        }
        if (viewer.imageSaveService.busy) {
            reportSaveRefused(false)
            return
        }
        if (!viewer.editorSourceIsCurrent()) return
        viewer.stopMotionPhotoPlaybackForLifecycle()
        pendingSaveKind = intent.kind
        ownedSaveKind = intent.kind
        pendingSavedEdits = JSON.stringify(intent.edits)
        pendingSaveHadAdjustments = !!intent.hasAdjustments
        viewer.imageSaveService.save(viewer.residentImageUrl, destinationUrl, intent.edits, intent.options, viewer, intent.sourceVersion || "")
    }

    function copyDialogRequestIsCurrent() {
        const intent = saveDialogLoader.requestIntent
        return !!intent && pendingCopyIntent === intent
            && intent.source === String(viewer.residentImageUrl)
            && intent.generation === viewer.imageSessionGeneration
            && intent.revision === viewer.imageRevision && viewer.editorSourceAvailable
    }

    function acceptCopyDialogDestination(destinationUrl) {
        if (!copyDialogRequestIsCurrent()) {
            if (pendingCopyIntent === saveDialogLoader.requestIntent)
                pendingCopyIntent = null
            reportDestinationRejected(qsTr("The photo changed. Open the save dialog again. No file was saved."))
            return
        }
        saveEditedImage(destinationUrl)
    }

    function saveCurrentImage() {
        viewer.finishPendingEditorInput(true)
        if (viewer.editorHasAdjustments)
            startImageSave(viewer.residentImageUrl, {
                "format": "original",
                "scale": 1.0,
                "quality": 95
            })
    }

    function requestImageOverwrite() {
        viewer.finishPendingEditorInput(true)
        if (!viewer.editorHasAdjustments || viewer.editorCropMode || viewer.imageSaveService.busy
                || !viewer.editorSourceAvailable || settingsMenu.panelVisible)
            return
        if (!viewer.fullScreenMode)
            viewer.setFullScreenState(true)
        viewer.setEditPanelOpen(true)
        sidePanel.requestSaveConfirmation()
    }

    property string saveDialogRetryContext: ""

    function openSaveAsDialog(exporting = false) {
        viewer.finishPendingEditorInput(true)
        if (!viewer.editorSourceIsCurrent()) return
        if (fileDialogVisible || (saveDialogLoader.active && !saveDialogLoader.dialog)
                || !viewer.editorSourceAvailable || viewer.imageSaveService.busy)
            return

        rememberDialogFocus()
        const options = exporting ? viewer.editorExportValues()
            : { "format": "original", "scale": 1.0, "quality": 95, "copyOnly": true }
        const retryContext = JSON.stringify([String(viewer.residentImageUrl), viewer.imageSessionGeneration,
                                             viewer.imageRevision, exporting, options])
        if (saveDialogLoader.dialog && saveDialogRetryContext !== retryContext)
            saveDialogLoader.dialog.retrySelection = null
        saveDialogRetryContext = retryContext
        pendingCopyIntent = { "source": String(viewer.residentImageUrl), "generation": viewer.imageSessionGeneration, "revision": viewer.imageRevision,
            "edits": viewer.editorEditValues(), "options": options, "kind": exporting ? "export" : "image",
            "hasAdjustments": viewer.editorHasAdjustments,
            "sourceVersion": viewer.editorSourceVersion }
        saveDialogLoader.requestIntent = pendingCopyIntent
        const suggestion = FileUrls.suggestedEditedCopy(viewer.residentImageUrl, options.format,
            viewer.formatSupport.saveNameFilters)
        if (saveDialogLoader.dialog) {
            saveDialogLoader.dialog.title = exporting ? qsTr("Export image") : qsTr("Save as a copy")
            saveDialogLoader.dialog.fileFormat = exporting && options.format !== "original" ? options.format : ""
            saveDialogLoader.dialog.suggestedFile = suggestion
            saveDialogLoader.dialog.openSafely()
            return
        }

        if (!saveDialogLoader.active) {
            saveDialogLoader.setSource(
                "qrc:/Licasa/qml/SaveDialog.qml",
                {
                    "formatSupport": viewer.formatSupport,
                    "suggestedFile": suggestion,
                    "fileFormat": exporting && options.format !== "original" ? options.format : "",
                    "title": exporting ? qsTr("Export image") : qsTr("Save as a copy")
                }
            )
            saveDialogLoader.active = true
        }
    }

    function exportPreventsClose() {
        if (!exportCloseFeedbackActive && ownedSaveKind.length === 0
                && !(viewer.motionPhotoExportService && viewer.motionPhotoExportService.busy)
                && !(viewer.animationExportService && viewer.animationExportService.busy))
            return false
        exportCloseFeedbackActive = true
        closeMotionPending = closeMotionPending || !!(viewer.motionPhotoExportService && viewer.motionPhotoExportService.busy)
        closeAnimationPending = closeAnimationPending || !!(viewer.animationExportService && viewer.animationExportService.busy)
        if (ownedSaveKind.length > 0) {
            closeSavePending = true
            closeSaveParticipated = true
        }
        statusWindow.show()
        statusWindow.raise()
        statusWindow.requestActivate()
        return true
    }

    function recordCloseSaveResult(kind, category, title, detail) {
        if (ownedSaveKind !== kind && !(kind === "image" && ownedSaveKind === "export"))
            return false
        if (pendingSaveKind.length === 0 && !closeSavePending)
            exportPreventsClose()
        ownedSaveKind = ""
        if (exportCloseFeedbackActive && closeSavePending) {
            closeExportResults = closeExportResults.concat([{ "title": title, "detail": detail }])
            closeSavePending = false
            notifications.finish("save", category, title, detail, false)
            return true
        }
        return false
    }

    function recordCloseExportResult(kind, title, detail) {
        if (!exportCloseFeedbackActive || (kind === "motion" ? !closeMotionPending : !closeAnimationPending))
            return
        closeExportResults = closeExportResults.concat([{ "title": title, "detail": detail }])
        if (kind === "motion" && !(viewer.motionPhotoExportService && viewer.motionPhotoExportService.busy))
            closeMotionPending = false
        else if (kind === "animation" && !(viewer.animationExportService && viewer.animationExportService.busy))
            closeAnimationPending = false
    }

    function finishOwnedExport(kind, sourceUrl, category, title, detail) {
        const service = kind === "motion" ? viewer.motionPhotoExportService : viewer.animationExportService
        const key = kind === "motion" ? "motion-export" : "animation-export"
        if (service && service.busy) {
            recordCloseExportResult(kind, title, detail)
            return
        }
        const owned = kind === "motion" ? ownsMotionExport : ownsAnimationExport
        if (kind === "motion") ownsMotionExport = false
        else ownsAnimationExport = false
        if (!owned && String(sourceUrl) !== String(viewer.residentImageUrl))
            return
        const generation = kind === "motion" ? motionExportGeneration : animationExportGeneration
        if (owned && (generation !== viewer.imageSessionGeneration
                      || String(sourceUrl) !== String(viewer.residentImageUrl)) && !exportCloseFeedbackActive) {
            exportCloseFeedbackActive = true
            if (kind === "motion") closeMotionPending = true
            else closeAnimationPending = true
            exportPreventsClose()
        }
        recordCloseExportResult(kind, title, detail)
        notifications.finish(key, category, title, detail, !exportCloseFeedbackActive)
    }

    function failedDraftPreventsClose() {
        if (!failedSaveHasDraft || !viewer.editorHasAdjustments)
            return false
        if (!viewer.fullScreenMode)
            viewer.setFullScreenState(true)
        settingsMenu.panelOpen = false
        viewer.setEditPanelOpen(true, true)
        notifications.finish("save-draft", "error", qsTr("Image could not be saved"),
                                  qsTr("Save or discard your edits before closing the image."))
        return true
    }

    function dismissCloseExportFeedback() {
        if (closeMotionPending || closeAnimationPending || closeSavePending)
            return
        exportCloseFeedbackActive = false
        closeSaveParticipated = false
        closeExportResults = []
        statusWindow.visible = false
    }

    Connections {
        target: coordinator.viewer.imageSaveService

        function onBusyChanged() {
            if (!coordinator.viewer.imageSaveService.busy || coordinator.pendingSaveKind.length === 0)
                return
            if (coordinator.exportCloseFeedbackActive && coordinator.ownedSaveKind.length > 0) {
                coordinator.closeSavePending = true
                coordinator.closeSaveParticipated = true
            }
            const frame = coordinator.pendingSaveKind === "frame"
            coordinator.notifications.begin("save", frame ? qsTr("Saving frame") : qsTr("Saving image"),
                                     frame ? qsTr("Writing a PNG copy…") : qsTr("Writing your changes…"),
                                     0, true)
        }

        function onSaveCancelled(sourceUrl, requestOwner) {
            coordinator.finishCancelledSave("image", requestOwner)
        }

        function onFrameSaveCancelled(sourceUrl, requestOwner) {
            coordinator.finishCancelledSave("frame", requestOwner)
        }

        function onSaveCompleted(sourceUrl, destinationUrl, requestOwner) {
            const shownInStatus = requestOwner === coordinator.viewer
                && coordinator.recordCloseSaveResult("image", "success", qsTr("Image saved"), FileUrls.fileName(destinationUrl))
            if (requestOwner !== coordinator.viewer && String(sourceUrl) === String(coordinator.viewer.residentImageUrl)
                    && String(destinationUrl) === String(sourceUrl)) {
                coordinator.viewer.editorSourceIsCurrent()
                return
            }
            if (requestOwner !== coordinator.viewer || (coordinator.pendingSaveKind !== "image" && coordinator.pendingSaveKind !== "export"))
                return
            const exported = coordinator.pendingSaveKind === "export"
            coordinator.pendingSaveKind = ""
            if (!FileUrls.isLocal(coordinator.viewer.residentImageUrl)
                    || sourceUrl.toString() !== coordinator.viewer.residentImageUrl.toString())
                return
            if (!exported && coordinator.pendingSavedEdits === JSON.stringify(coordinator.viewer.editorEditValues()))
                coordinator.viewer.finishSavedImage(sourceUrl, destinationUrl)
            else if (String(destinationUrl) === String(sourceUrl))
                coordinator.viewer.editorSourceIsCurrent()
            if (!shownInStatus)
                coordinator.notifications.finish("save", "success", qsTr("Image saved"),
                                          FileUrls.fileName(destinationUrl))
        }

        function onSaveFailed(sourceUrl, message, requestOwner) {
            const shownInStatus = requestOwner === coordinator.viewer
                && coordinator.recordCloseSaveResult("image", "error", qsTr("Image could not be saved"), message)
            if (requestOwner !== coordinator.viewer || (coordinator.pendingSaveKind !== "image" && coordinator.pendingSaveKind !== "export"))
                return
            coordinator.pendingSaveKind = ""
            if (FileUrls.isLocal(coordinator.viewer.residentImageUrl)
                    && sourceUrl.toString() === coordinator.viewer.residentImageUrl.toString()) {
                coordinator.viewer.editorSaveStatus = message
                if (coordinator.viewer.editorHasAdjustments || coordinator.pendingSaveHadAdjustments)
                    coordinator.failedSaveHasDraft = true
                if (!shownInStatus)
                    coordinator.notifications.finish("save", "error", qsTr("Image could not be saved"), message)
            }
        }

        function onFrameSaveCompleted(sourceUrl, destinationUrl, requestOwner) {
            const shownInStatus = requestOwner === coordinator.viewer
                && coordinator.recordCloseSaveResult("frame", "success", qsTr("Frame saved"), FileUrls.fileName(destinationUrl))
            if (requestOwner !== coordinator.viewer || coordinator.pendingSaveKind !== "frame")
                return
            coordinator.pendingSaveKind = ""
            if (FileUrls.isLocal(coordinator.viewer.residentImageUrl)
                    && sourceUrl.toString() === coordinator.viewer.residentImageUrl.toString()) {
                console.info(qsTr("Saved Motion Photo frame:"), destinationUrl.toString())
                if (!shownInStatus)
                    coordinator.notifications.finish("save", "success", qsTr("Frame saved"),
                                              FileUrls.fileName(destinationUrl))
            }
        }

        function onFrameSaveFailed(sourceUrl, message, requestOwner) {
            const shownInStatus = requestOwner === coordinator.viewer
                && coordinator.recordCloseSaveResult("frame", "error", qsTr("Frame could not be saved"), message)
            if (requestOwner !== coordinator.viewer || coordinator.pendingSaveKind !== "frame")
                return
            coordinator.pendingSaveKind = ""
            if (FileUrls.isLocal(coordinator.viewer.residentImageUrl)
                    && sourceUrl.toString() === coordinator.viewer.residentImageUrl.toString()) {
                console.warn(qsTr("Motion Photo frame save failed:"), message)
                if (!shownInStatus)
                    coordinator.notifications.finish("save", "error", qsTr("Frame could not be saved"), message)
            }
        }
    }

    Connections {
        target: coordinator.viewer.motionPhotoExportService

        function onBusyChanged() {
            if (coordinator.viewer.motionPhotoExportService.busy) {
                coordinator.ownsMotionExport = true
                coordinator.motionExportGeneration = coordinator.viewer.imageSessionGeneration
                if (coordinator.exportCloseFeedbackActive)
                    coordinator.closeMotionPending = true
                coordinator.notifications.begin("motion-export", qsTr("Exporting Motion Photo"),
                                         qsTr("Copying the video…"), 0, true)
            }
        }

        function onProgressChanged() {
            const service = coordinator.viewer.motionPhotoExportService
            if (service.busy && coordinator.ownsMotionExport)
                coordinator.notifications.update("motion-export", qsTr("Exporting Motion Photo"),
                                          qsTr("Copying the video… %1%").arg(service.progress))
        }

        function onExportCancelled(sourceUrl) {
            coordinator.finishOwnedExport("motion", sourceUrl, "info", qsTr("Export cancelled"),
                                   qsTr("No file was changed."))
        }

        function onExportCompleted(sourceUrl, destinationUrl) {
            coordinator.finishOwnedExport("motion", sourceUrl, "success", qsTr("Video exported"),
                                   FileUrls.fileName(destinationUrl))
        }

        function onExportFailed(sourceUrl, message) {
            coordinator.finishOwnedExport("motion", sourceUrl, "error", qsTr("Video export failed"), message)
        }
    }

    Connections {
        target: coordinator.viewer.animationExportService

        function onBusyChanged() {
            if (coordinator.viewer.animationExportService.busy) {
                coordinator.ownsAnimationExport = true
                coordinator.animationExportGeneration = coordinator.viewer.imageSessionGeneration
                if (coordinator.exportCloseFeedbackActive)
                    coordinator.closeAnimationPending = true
                coordinator.notifications.begin("animation-export", qsTr("Exporting animation"),
                                         qsTr("Copying the animation…"), 0, true)
            }
        }

        function onProgressChanged() {
            const service = coordinator.viewer.animationExportService
            if (service.busy && coordinator.ownsAnimationExport)
                coordinator.notifications.update("animation-export", qsTr("Exporting animation"),
                                          qsTr("Copying the animation… %1%").arg(service.progress))
        }

        function onExportCancelled(sourceUrl) {
            coordinator.finishOwnedExport("animation", sourceUrl, "info", qsTr("Export cancelled"),
                                   qsTr("No file was changed."))
        }

        function onExportCompleted(sourceUrl, destinationUrl) {
            coordinator.finishOwnedExport("animation", sourceUrl, "success", qsTr("Animation exported"),
                                   FileUrls.fileName(destinationUrl))
        }

        function onExportFailed(sourceUrl, message) {
            coordinator.finishOwnedExport("animation", sourceUrl, "error", qsTr("Animation export failed"), message)
        }
    }

    Loader {
        id: openDialogLoader
        objectName: "openDialogLoader"
        onStatusChanged: coordinator.resetFailedDialog(openDialogLoader)

        readonly property var dialog: item

        active: false
        asynchronous: true

        onLoaded: {
            if (dialog) {
                coordinator.connectFileDialog(dialog, coordinator.viewer.loadImageUrl)
            }
        }
    }

    Loader {
        id: saveDialogLoader
        objectName: "saveDialogLoader"
        property var requestIntent: null
        onStatusChanged: {
            if (status === Loader.Error)
                coordinator.pendingCopyIntent = null
            coordinator.resetFailedDialog(saveDialogLoader)
        }

        readonly property var dialog: item

        active: false
        asynchronous: true

        onLoaded: {
            if (dialog) {
                if (!coordinator.copyDialogRequestIsCurrent()) {
                    coordinator.connectFileDialog(dialog, coordinator.acceptCopyDialogDestination, false)
                    if (coordinator.pendingCopyIntent === requestIntent)
                        coordinator.pendingCopyIntent = null
                    coordinator.reportDestinationRejected(qsTr("The photo changed. Open the save dialog again. No file was saved."))
                    coordinator.restoreDialogFocus()
                    return
                }
                coordinator.connectFileDialog(dialog, coordinator.acceptCopyDialogDestination)
            }
        }
    }

    Connections {
        target: saveDialogLoader.dialog
        function onRejected() { coordinator.pendingCopyIntent = null }
        function onOpenFailed() { coordinator.pendingCopyIntent = null }
        function onDestinationRejected() { coordinator.pendingCopyIntent = null }
    }

    Connections {
        target: saveDialogLoader.dialog ? saveDialogLoader.dialog.confirmation : null
        function onDeclined() { coordinator.pendingCopyIntent = null }
    }

    Loader {
        id: frameSaveDialogLoader
        objectName: "frameSaveDialogLoader"
        onStatusChanged: coordinator.resetFailedDialog(frameSaveDialogLoader)

        readonly property var dialog: item

        active: false
        asynchronous: true

        onLoaded: {
            if (dialog) {
                if (String(coordinator.viewer.residentImageUrl) !== String(coordinator.frameSaveSourceAtOpen)
                        || coordinator.viewer.imageSessionGeneration !== coordinator.frameSaveGenerationAtOpen
                        || coordinator.viewer.motionPhotoFrameSaveCoordinator !== coordinator.frameSaveCoordinatorAtOpen
                        || !coordinator.viewer.editorSourceAvailable) {
                    coordinator.connectFileDialog(dialog, coordinator.acceptFrameDestination, false)
                    coordinator.reportDestinationRejected(qsTr("The photo changed. Open the save dialog again. No file was saved."))
                    coordinator.restoreDialogFocus()
                    return
                }
                coordinator.connectFileDialog(dialog, coordinator.acceptFrameDestination)
            }
        }
    }

    Loader {
        id: temporalExportCoordinatorLoader
        objectName: "temporalExportCoordinatorLoader"

        // Keep Item 12 export presentation completely cold until the user
        // explicitly asks to export. Motion Photo capability becoming
        // available must not compete with first-frame playback startup.
        active: false
        asynchronous: true
        readonly property TemporalExportEndpoint endpoint: item as TemporalExportEndpoint
        property string pendingExportKind: ""
        property url pendingExportSource: ""
        property int pendingExportGeneration: -1

        function dispatchExport(kind) {
            if (!endpoint || coordinator.fileDialogVisible || !coordinator.viewer.editorSourceAvailable)
                return false
            if (kind === "motion")
                endpoint.motionExportRequested()
            else if (kind === "animation")
                endpoint.animationExportRequested()
            else
                return false
            return true
        }

        function requestExport(kind) {
            if (coordinator.fileDialogVisible || !coordinator.viewer.editorSourceAvailable
                    || (kind !== "motion" && kind !== "animation"))
                return
            coordinator.rememberDialogFocus()
            if (dispatchExport(kind))
                return

            if (active)
                return
            pendingExportKind = kind
            pendingExportSource = coordinator.viewer.residentImageUrl
            pendingExportGeneration = coordinator.viewer.imageSessionGeneration

            setSource(Qt.resolvedUrl("TemporalExportCoordinator.qml"), {
                    sourceUrl: Qt.binding(function() { return coordinator.viewer.residentImageUrl }),
                    sourceGeneration: Qt.binding(function() { return coordinator.viewer.imageSessionGeneration }),
                imageAnimated: Qt.binding(function() { return coordinator.viewer.currentImageAnimated }),
                motionExportService: Qt.binding(function() { return coordinator.viewer.motionPhotoExportService }),
                animationExportService: Qt.binding(function() { return coordinator.viewer.animationExportService })
            })
            active = true
        }

        onStatusChanged: {
            if (status === Loader.Error)
                pendingExportKind = ""
            coordinator.resetFailedDialog(temporalExportCoordinatorLoader)
        }

        onLoaded: {
            endpoint.dialogFailed.connect(coordinator.reportDialogFailure)
            endpoint.destinationRejected.connect(coordinator.reportDestinationRejected)
            endpoint.dialogClosed.connect(coordinator.restoreDialogFocus)
            const kind = pendingExportKind
            pendingExportKind = ""
            if (String(pendingExportSource) !== String(coordinator.viewer.residentImageUrl)
                    || pendingExportGeneration !== coordinator.viewer.imageSessionGeneration) {
                coordinator.reportDestinationRejected(qsTr("The photo changed. Open the export dialog again. No file was saved."))
                coordinator.restoreDialogFocus()
                return
            }
            dispatchExport(kind)
        }
    }

    function requestTemporalExport(kind) {
        temporalExportCoordinatorLoader.requestExport(kind)
    }

    // The notification's or status window's Cancel. Only work this window started
    // stops; a copy already in place still reports success.
    function cancelOperation(key) {
        let service = null
        if (key === "save")
            service = viewer.imageSaveService
        else if (key === "motion-export" && ownsMotionExport)
            service = viewer.motionPhotoExportService
        else if (key === "animation-export" && ownsAnimationExport)
            service = viewer.animationExportService
        if (!service || !(key === "save" ? service.cancelSave(viewer) : service.cancel()))
            return false
        notifications.markCancelling(key)
        return true
    }

    function cancelAllOwnedWork() {
        if (ownedSaveKind.length > 0)
            cancelOperation("save")
        cancelOperation("motion-export")
        cancelOperation("animation-export")
    }

    function finishCancelledSave(kind, requestOwner) {
        if (requestOwner !== viewer)
            return
        const title = qsTr("Save cancelled")
        const detail = qsTr("No file was changed.")
        const shownInStatus = recordCloseSaveResult(kind, "info", title, detail)
        if (kind === "frame" ? pendingSaveKind !== "frame"
                             : pendingSaveKind !== "image" && pendingSaveKind !== "export")
            return
        pendingSaveKind = ""
        viewer.editorSaveStatus = ""
        if (!shownInStatus)
            notifications.finish("save", "info", title, detail)
    }

    // The viewer is clearing its image: forget the previous file's work.
    function resetSaveState() {
        failedSaveHasDraft = false
        exportCloseFeedbackActive = false
        closeMotionPending = false
        closeAnimationPending = false
        closeSavePending = false
        closeSaveParticipated = false
        closeExportResults = []
        statusWindow.visible = false
        pendingSaveKind = ""
        pendingCopyIntent = null
    }

    function releaseDialogs() {
        if (openDialogLoader.active) {
            openDialogLoader.source = ""
            openDialogLoader.active = false
        }
        if (saveDialogLoader.active) {
            saveDialogLoader.source = ""
            saveDialogLoader.active = false
        }
        if (frameSaveDialogLoader.active) {
            frameSaveDialogLoader.source = ""
            frameSaveDialogLoader.active = false
        }
        if (temporalExportCoordinatorLoader.active) {
            temporalExportCoordinatorLoader.pendingExportKind = ""
            temporalExportCoordinatorLoader.source = ""
            temporalExportCoordinatorLoader.active = false
        }
    }
}
