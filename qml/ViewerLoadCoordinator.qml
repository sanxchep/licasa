import QtQuick
import "FileUrls.js" as FileUrls
import "ImageRequestPolicy.js" as ImageRequestPolicy

// Which picture one viewer window shows, at which stage, and what it prepares next:
// opening, progressive loading, browsing and the neighbours' previews. Main.qml keeps the
// view and the public names (aliases and forwarding functions) used by shortcuts, tests,
// diagnostics and C++.
Item {
    id: coordinator

    required property var viewer
    required property var notifications
    required property var viewport
    required property var settingsMenu
    // Main.qml's fullResUpgradeDelayMs, which also depends on the editor.
    required property int fullResDelayMs

    property bool awaitingReplacementRaster: false
    property var currentImageUrl: null
    property var residentImageUrl: null
    property size naturalImageSize: Qt.size(0, 0)
    property int imageRevision: 0
    property int lastBrowseDirection: 0
    property double lastBrowseAtMs: 0
    property bool browseBurstActive: false
    // Repeated shortcuts may arrive faster than a decoder can supply images.
    // Hold at most one further step until the current preview is painted.
    property bool browseAwaitingFrame: false
    property bool browseImageReadyForFrame: false
    property int browsePendingDirection: 0
    property int browseScheduledDirection: 0
    property int browseInputGeneration: 0
    // Next was pressed while the folder was still being scanned. The scan's own
    // result answers it; scanning here as well would stall this thread.
    property int browseIndexDirection: 0
    property bool nearbyPreviewsAwaitingFrame: false
    property bool nearbyPreviewsReadyForFrame: false
    property bool nearbyPreviewsRefreshPending: false
    property string currentFileName: ""
    property bool currentImageAnimated: false
    property string motionProbeRequestedUrl: ""
    property string renderedProviderSource: ""
    // The edited picture last asked for, so that the next refresh can wait for it.
    property string editRefreshSource: ""
    property bool editRefreshPreviewPhase: false
    property string lastPresentedParallelPairId: ""
    property double imageOpenStartedMs: -1
    property int imageSessionGeneration: 0
    property bool previewPhase: false
    property bool imageLimitedToPreview: false
    property bool rawPreviewFirst: false
    property size rawEmbeddedPreviewSize: Qt.size(0, 0)
    property bool rawFastPhase: false
    property bool rawFullDetailRequested: false
    property bool rawMetadataProbePending: false
    property url rawMetadataProbeUrl: ""
    property bool reusableWebpBase: false
    property bool decodedFullBaseReady: false
    // Decided when a photo is selected, so that its requests keep one identity.
    // Photos passed while an arrow is held do not hold a full raster each.
    property bool keepsDecodedRaster: true

    readonly property bool promotionScheduled: fullResTimer.running

    function loadImageUrl(u, replaceCurrent) {
        if (!FileUrls.isLocal(u))
            return
        u = FileUrls.withoutLocalhost(u)
        if (!viewer.formatSupport.canOpen(u)) {
            notifications.startSession()
            notifications.finish("image", "error", qsTr("Image could not be opened"),
                                 qsTr("Choose a supported local image file."))
            if (!viewer.hasAssignedImage()) {
                viewport.externalOpenFailed = true
                // A hidden background window has to appear to report it.
                if (viewer.pendingImageReveal || !viewer.visible)
                    viewer.revealLoadedImage()
                viewer.scheduleOpenActionFocus()
            }
            return
        }
        viewport.externalOpenFailed = false

        if (replaceCurrent !== true) {
            browseAwaitingFrame = false
            browseImageReadyForFrame = false
            browsePendingDirection = 0
            browseScheduledDirection = 0
            browseInputGeneration += 1
            lastBrowseDirection = 0
            lastBrowseAtMs = 0
            browseIdleTimer.stop()
            browseBurstActive = false
        }

        if (!replaceCurrent && viewer.openRequiresNewWindow) {
            viewer.windowManager.openInNewWindow(u)
            return
        }

        // A result for the previous image session must not reset this editor,
        // even if navigation returns to the same source before saving finishes.
        imageSessionGeneration += 1
        viewer.pendingSaveKind = ""

        // Scan the containing folder while the image decoder is working.
        // The nearby-preview request waits for this index instead of scanning
        // a large folder on the UI thread after the first frame appears.
        nearbyPreviewsAwaitingFrame = true
        nearbyPreviewsReadyForFrame = false
        nearbyPreviewsRefreshPending = false
        viewer.formatSupport.prepareDirectoryIndex(u)

        const previousImageReady = viewport.imageStatus === Image.Ready
        awaitingReplacementRaster = previousImageReady
        const replacingLoadingImage = replaceCurrent === true
            && notifications.isLoading("image")
        nearbyPreviewTimer.stop()
        rawMetadataProbeTimer.stop()
        const preserveVisibleView = replaceCurrent === true && viewer.fullScreenMode && previousImageReady
        viewer.pendingNavigationFit = preserveVisibleView

        if (viewer.hasAssignedImage()) {
            viewer.stopMotionPhotoPlaybackForLifecycle()
            if (replaceCurrent === true)
                viewer.windowManager.releasePictureResourcesForNavigation(u, viewer)
            else
                viewer.windowManager.releasePictureResources(viewer)
        }

        notifications.startSession()
        imageOpenStartedMs = Date.now()
        // If the previous photo is still showing its loading notice, update
        // that notice immediately so a second Next press has visible feedback.
        notifications.begin("image", qsTr("Opening image"), FileUrls.fileName(u),
                            replacingLoadingImage ? 0 : 300)
        if (!replaceCurrent)
            viewer.prepareForImageOpen()

        residentImageUrl = u
        browseIndexDirection = 0
        decodedFullBaseReady = false
        keepsDecodedRaster = !browseBurstActive
        if (looksLikeRaw(u)) {
            // Do not synchronously probe LibRaw before the asynchronous preview
            // provider starts. Prime a conservative preview-first state and
            // collect sensor metadata after Image.Ready/first paint.
            naturalImageSize = Qt.size(0, 0)
            rawPreviewFirst = true
            rawEmbeddedPreviewSize = Qt.size(0, 0)
            rawFastPhase = false
            rawFullDetailRequested = false
            imageLimitedToPreview = false
            currentImageAnimated = false
            rawMetadataProbePending = true
            rawMetadataProbeUrl = u
        } else {
            rawMetadataProbePending = false
            rawMetadataProbeUrl = ""
            readImageMetadata(u, false)
        }
        previewPhase = imageLimitedToPreview
            || (rawPreviewFirst && !rawFastPhase)
            || currentImageAnimated
            || (replaceCurrent === true && browseAwaitingFrame)
            || replacingLoadingImage
            || ImageRequestPolicy.shouldUsePreview(viewer)
        fullResTimer.stop()

        viewer.resetViewForOpen(preserveVisibleView, previousImageReady)

        currentImageUrl = residentImageUrl
        currentFileName = FileUrls.fileName(residentImageUrl)
        motionProbeRequestedUrl = ""
        viewer.photoAssetProbe.cancel()
        imageRevision += 1
        refreshEditedPreviewSource()
    }

    function readImageMetadata(url, preserveRawStage) {
        if (!preserveRawStage) {
            viewer.editorSourceVersion = typeof viewer.imageSaveService.sourceVersion === "function"
                ? viewer.imageSaveService.sourceVersion(url) : ""
            viewer.editorSourceChanged = false
        }
        const info = viewer.imageProbe.inspect(url)
        naturalImageSize = info.size || Qt.size(0, 0)
        reusableWebpBase = info.reusableWebpBase === true
        rawPreviewFirst = info.previewFirst === true || (preserveRawStage && rawPreviewFirst)
        rawEmbeddedPreviewSize = info.previewSize || Qt.size(0, 0)
        if (!preserveRawStage) {
            rawFastPhase = false
            rawFullDetailRequested = false
        }
        imageLimitedToPreview = info.withinBudget !== true
        currentImageAnimated = info.animated === true && !imageLimitedToPreview
        // RAW metadata is advisory. Always try the embedded preview first;
        // only a failed decode promotes it to the bounded raw-fast fallback.
    }

    function looksLikeRaw(url) {
        const name = FileUrls.fileName(url).toLowerCase()
        const dot = name.lastIndexOf(".")
        if (dot < 0 || dot === name.length - 1)
            return false

        const extension = name.substring(dot + 1)
        return ["dng", "raw", "cr2", "cr3", "nef", "nrw", "arw",
                "srw", "rw2", "pef", "orf", "raf"].indexOf(extension) >= 0
    }

    function finishDeferredRawMetadataProbe() {
        if (!rawMetadataProbePending)
            return

        const probeUrl = rawMetadataProbeUrl
        rawMetadataProbePending = false
        rawMetadataProbeUrl = ""
        if (!FileUrls.isLocal(probeUrl)
                || String(probeUrl) !== String(residentImageUrl))
            return

        // First pixels have already reached ImageViewport. Metadata can now do
        // LibRaw camera/thumbnail discovery without holding the initial grey
        // loading surface hostage. Preserve whichever RAW stage is currently
        // visible while applying dimensions and policy information.
        readImageMetadata(probeUrl, true)

        if (imageLimitedToPreview && viewport.imageStatus === Image.Ready) {
            const openingDurationMs = imageOpenStartedMs >= 0
                ? Math.max(0, Date.now() - imageOpenStartedMs) : -1
            imageOpenStartedMs = -1
            notifications.finish("image", "success", qsTr("Preview ready"),
                                 currentFileName + (openingDurationMs >= 0
                                     ? " · " + openingDurationMs + " ms" : "")
                                     + qsTr(" · Full resolution exceeds the image memory limit"))
        }

        viewer.refitForImageSize()
    }

    function finishSavedImage(sourceUrl, destinationUrl) {
        if (!FileUrls.isLocal(residentImageUrl)
                || sourceUrl.toString() !== residentImageUrl.toString()) {
            return
        }

        viewer.stopMotionPhotoPlaybackForLifecycle()
        fullResTimer.stop()
        viewer.windowManager.releasePictureResources(viewer)
        residentImageUrl = destinationUrl
        currentImageUrl = destinationUrl
        readImageMetadata(destinationUrl, false)
        currentFileName = FileUrls.fileName(destinationUrl)
        motionProbeRequestedUrl = ""
        viewer.photoAssetProbe.cancel()

        viewer.clearEditorSessionState(false, viewport.imageStatus === Image.Ready)
        editorPreviewTimer.stop()

        previewPhase = imageLimitedToPreview
            || (rawPreviewFirst && !rawFastPhase)
            || currentImageAnimated
            || ImageRequestPolicy.shouldUsePreview(viewer)
        imageRevision += 1
        refreshEditedPreviewSource()
        viewer.editorSaveStatus = qsTr("Saved %1").arg(currentFileName)
    }

    function syncCurrentImageResourceLimit() {
        if (!FileUrls.isLocal(residentImageUrl))
            return

        const rawInfo = viewer.imageProbe.inspect(residentImageUrl)
        rawEmbeddedPreviewSize = rawInfo.previewSize || Qt.size(0, 0)
        reusableWebpBase = rawInfo.reusableWebpBase === true
        const limited = rawInfo.withinBudget !== true
        if (limited === imageLimitedToPreview)
            return

        imageLimitedToPreview = limited
        currentImageAnimated = rawInfo.animated === true && !limited
        fullResTimer.stop()

        if (rawPreviewFirst && !rawFullDetailRequested)
            previewPhase = true
        else if (currentImageAnimated)
            previewPhase = true
        else if (limited)
            previewPhase = true
        else
            previewPhase = viewer.fullResolutionRenderingEnabled ? false : ImageRequestPolicy.shouldUsePreview(viewer)

        imageRevision += 1
        refreshEditedPreviewSource()
    }

    function followMemoryLimit() {
        syncCurrentImageResourceLimit()
        nearbyPreviewTimer.restart()
    }

    function promoteFullRes() {
        // The initial RAW preview is intentionally allowed to start before the
        // synchronous LibRaw metadata probe. Resolve that deferred probe before
        // any full-detail request so the resource-policy limit is known before
        // sensor development can begin. Opening a RAW always schedules this
        // promotion after first paint; zoom is no longer the trigger.
        if (rawMetadataProbePending)
            finishDeferredRawMetadataProbe()

        if ((!previewPhase && !rawFastPhase) || imageLimitedToPreview || viewer.animatedPlaybackActive)
            return

        if (rawPreviewFirst && !rawFullDetailRequested)
            rawFullDetailRequested = true

        fullResTimer.stop()
        rawFastPhase = false
        previewPhase = false
    }

    function requestRawFastFallback() {
        if (!rawPreviewFirst || rawFastPhase || rawFullDetailRequested
                || imageLimitedToPreview || viewer.animatedPlaybackActive)
            return

        fullResTimer.stop()
        previewPhase = false
        rawFastPhase = true
    }

    function refreshEditedPreviewSource() {
        renderedProviderSource = ImageRequestPolicy.providerUrl(viewer)
    }

    function scheduleEditedPreview() {
        // Keep an edit refresh on whichever RAW base is already decoded. The
        // open-time promotion will resume after that preview refresh becomes
        // ready; never restart sensor development separately for every slider.
        fullResTimer.stop()
        // A slider drag keeps changing the edit. Restarting the wait for every
        // change would show nothing until the pointer rests.
        if (!editorPreviewTimer.running)
            editorPreviewTimer.start()
    }

    function stopEditedPreview() {
        editorPreviewTimer.stop()
    }

    // The viewport has a decoded picture for the current request.
    function handleImageReady() {
        awaitingReplacementRaster = false
        if (nearbyPreviewsAwaitingFrame)
            nearbyPreviewsReadyForFrame = true
        decodedFullBaseReady = previewPhase
            && viewer.windowManager.hasDecodedFullBase(residentImageUrl)
        if (browseAwaitingFrame)
            browseImageReadyForFrame = true
        if (!viewer.animatedPlaybackActive)
            nearbyPreviewTimer.restart()
        const shouldReveal = viewer.pendingImageReveal
        viewer.fitReadyImage(shouldReveal)

        // Progressive loading keeps the currently ready raster visible
        // while the next stage decodes in the spare image slot. After the
        // first preview paint, automatically request full detail for every
        // eligible still image, including RAW. Zoom only changes the view;
        // it no longer controls whether the full sensor raster is loaded.
        if ((previewPhase || rawFastPhase)
                && !imageLimitedToPreview
                && !viewer.animatedPlaybackActive
                && viewer.fullResolutionRenderingEnabled
                && !browseBurstActive && !browseAwaitingFrame)
            fullResTimer.restart()

        if (imageOpenStartedMs >= 0 && notifications.isLoading("image")) {
            if (rawMetadataProbePending
                    || ((previewPhase || rawFastPhase)
                        && !imageLimitedToPreview
                        && !viewer.animatedPlaybackActive
                        && viewer.fullResolutionRenderingEnabled)) {
                notifications.update("image", qsTr("Opening image"),
                                     currentFileName + qsTr(" · Loading full resolution…"))
            } else {
                const openingDurationMs = Math.max(0, Date.now() - imageOpenStartedMs)
                imageOpenStartedMs = -1
                const detail = currentFileName + " · " + openingDurationMs + " ms"
                    + (imageLimitedToPreview
                        ? qsTr(" · Full resolution exceeds the image memory limit") : "")
                notifications.finish("image", "success",
                                     imageLimitedToPreview
                                         ? qsTr("Preview ready") : qsTr("Image ready"),
                                     detail)
            }
        }

        viewer.presentReadyImage(shouldReveal)

        if (rawMetadataProbePending)
            rawMetadataProbeTimer.restart()

        // Defer one event-loop turn after Image.Ready so first-paint and
        // first-preview telemetry are never competing with metadata I/O.
        Qt.callLater(coordinator.requestPhotoAssetProbeIfNeeded)
    }

    // The viewport could not decode the current request.
    function handleImageRequestFailed() {
        // If the embedded preview cannot be decoded, the already-running
        // full reader is the shortest route to pixels. Avoid queueing a
        // half-size RAW development behind that full reader's memory gate.
        if (!viewer.hasImage() && viewport.speculativeFullAvailable
                && (previewPhase || rawFastPhase)
                && !imageLimitedToPreview) {
            promoteFullRes()
            return
        }
        // If LibRaw cannot expose a usable embedded thumbnail (common with
        // some CR2/other camera RAWs), do a bounded half-size development
        // first. That replaces the grey loading card with real image pixels
        // before the expensive final development starts.
        if (rawPreviewFirst
                && previewPhase
                && !imageLimitedToPreview
                && !rawFullDetailRequested) {
            notifications.update("image", qsTr("Loading RAW preview"),
                                 qsTr("Trying a compatible preview…"))
            requestRawFastFallback()
            return
        }
        // The fast stage is opportunistic. If a backend cannot produce it,
        // continue to the normal full-detail path rather than getting stuck.
        if (rawPreviewFirst
                && rawFastPhase
                && !imageLimitedToPreview
                && !rawFullDetailRequested) {
            notifications.update("image", qsTr("Loading RAW image"),
                                 qsTr("Developing the full image…"))
            promoteFullRes()
            return
        }
        if (browseAwaitingFrame && previewPhase
                && !imageLimitedToPreview) {
            promoteFullRes()
            return
        }
        if (browseAwaitingFrame)
            finishBrowseStep()
        viewer.pendingNavigationFit = false
        const previewAvailable = viewer.hasImage()
        const openingImage = imageOpenStartedMs >= 0
            && notifications.isLoading("image")
        imageOpenStartedMs = -1
        const retainedPrevious = awaitingReplacementRaster && previewAvailable
        const title = retainedPrevious || (openingImage && !previewAvailable)
            ? qsTr("Image could not be opened")
            : openingImage ? qsTr("Full resolution could not load")
                           : qsTr("Image update failed")
        const detail = retainedPrevious
            ? currentFileName + " · " + qsTr("The current image is still available.")
            : !previewAvailable ? currentFileName
            : openingImage ? qsTr("The preview is still available.")
                           : qsTr("The current image is still available.")
        notifications.finish("image", "error", title, detail)
        if (viewer.pendingImageReveal)
            viewer.revealLoadedImage()
        if (!previewAvailable)
            viewer.scheduleOpenActionFocus()
    }

    // A frame reached the window: what waited for the picture to be seen can start.
    function handleFrameSwapped() {
        const presentedPairId = viewport.activeParallelPairId
        if (presentedPairId.length > 0
                && presentedPairId !== lastPresentedParallelPairId) {
            lastPresentedParallelPairId = presentedPairId
            viewer.windowManager.markParallelPreviewPresented(lastPresentedParallelPairId)
        }
        if (nearbyPreviewsAwaitingFrame && nearbyPreviewsReadyForFrame
                && viewport.imageStatus === Image.Ready
                && viewer.displayedFileName === currentFileName) {
            nearbyPreviewsAwaitingFrame = false
            nearbyPreviewsReadyForFrame = false
            if (nearbyPreviewsRefreshPending) {
                nearbyPreviewsRefreshPending = false
                nearbyPreviewTimer.restart()
            }
        }
        if (browseAwaitingFrame && browseImageReadyForFrame
                && viewer.displayedFileName === currentFileName) {
            if (!finishBrowseStep() && !browseBurstActive && (previewPhase || rawFastPhase)
                    && !imageLimitedToPreview && viewer.fullResolutionRenderingEnabled)
                fullResTimer.restart()
        }
    }

    function browseImage(direction) {
        if (browseScheduledDirection !== 0) {
            browseScheduledDirection = 0
            browseInputGeneration += 1
        }
        if (!viewer.fullScreenMode || viewer.editPanelOpen || settingsMenu.panelOpen
                || !FileUrls.isLocal(residentImageUrl) || viewer.imageSaveService.busy)
            return
        if (viewer.editorHasAdjustments) {
            viewer.setEditPanelOpen(true)
            notifications.finish("navigation", "warning", qsTr("Unsaved changes"),
                                 qsTr("Save or discard your edits before browsing to another image."))
            return
        }
        if (browseAwaitingFrame) {
            browsePendingDirection = direction > 0 ? 1 : -1
            browseBurstActive = true
            fullResTimer.stop()
            browseIdleTimer.restart()
            return
        }
        if (viewer.formatSupport.directoryIndexPending(residentImageUrl)) {
            browseIndexDirection = direction > 0 ? 1 : -1
            return
        }
        const adjacent = viewer.formatSupport.adjacentImage(residentImageUrl, direction)
        if (FileUrls.isLocal(adjacent)) {
            const now = Date.now()
            if (lastBrowseAtMs > 0 && now - lastBrowseAtMs < 250) {
                browseBurstActive = true
                fullResTimer.stop()
            }
            lastBrowseAtMs = now
            if (browseBurstActive)
                browseIdleTimer.restart()
            lastBrowseDirection = direction > 0 ? 1 : -1
            browseAwaitingFrame = true
            browseImageReadyForFrame = false
            loadImageUrl(adjacent, true)
        }
    }

    function finishBrowseStep() {
        browseAwaitingFrame = false
        browseImageReadyForFrame = false
        const direction = browsePendingDirection
        browsePendingDirection = 0
        if (direction === 0)
            return false

        const generation = browseInputGeneration
        browseScheduledDirection = direction
        Qt.callLater(function() {
            if (coordinator.browseInputGeneration === generation
                    && coordinator.browseScheduledDirection === direction) {
                coordinator.browseScheduledDirection = 0
                coordinator.browseImage(direction)
            }
        })
        return true
    }

    function resumeEarlyBrowse() {
        if (browseIndexDirection === 0)
            return
        const direction = browseIndexDirection
        browseIndexDirection = 0
        // One scanner serves every window: another one's folder may have replaced ours.
        viewer.formatSupport.prepareDirectoryIndex(residentImageUrl)
        browseImage(direction)
    }

    // A held arrow was let go: drop the step it queued.
    function releaseBrowseKey(direction) {
        if (browsePendingDirection === direction)
            browsePendingDirection = 0
        if (browseScheduledDirection === direction) {
            browseScheduledDirection = 0
            browseInputGeneration += 1
        }
    }

    function followDirectoryIndex() {
        resumeEarlyBrowse()
        if (FileUrls.isLocal(residentImageUrl)
                && viewer.formatSupport.hasDirectoryIndex(residentImageUrl))
            nearbyPreviewTimer.restart()
    }

    function refreshNearbyPreviews() {
        if (!viewer.fullScreenMode || viewer.editPanelOpen
                || !FileUrls.isLocal(residentImageUrl)) {
            viewer.windowManager.prepareNearbyPreviews([], Qt.size(0, 0),
                viewer.viewerPreferences.maximumImageMemoryMiB)
            return
        }
        if (nearbyPreviewsAwaitingFrame) {
            // Keep already prepared browse entries; only new speculative work
            // waits until the selected raster has actually been presented.
            nearbyPreviewsRefreshPending = true
            return
        }
        const name = FileUrls.fileName(residentImageUrl).toLowerCase()
        if (previewPhase && lastBrowseAtMs === 0
                && viewer.fullResolutionRenderingEnabled
                && !imageLimitedToPreview && !currentImageAnimated
                && (name.endsWith(".avif") || name.endsWith(".webp"))
                && viewer.currentImageMegapixels() >= 4)
            return
        viewer.windowManager.prepareNearbyPreviews(
            viewer.formatSupport.nearbyImages(residentImageUrl, 5, lastBrowseDirection),
            browseBurstActive ? viewer.burstPreviewSize()
                              : Qt.size(viewer.previewSourceWidth(), viewer.previewSourceHeight()),
            viewer.viewerPreferences.maximumImageMemoryMiB)
    }

    // Editing ends a browse burst and prepares no neighbours.
    function followEditPanel() {
        if (viewer.editPanelOpen && browseBurstActive) {
            browseIdleTimer.stop()
            browseBurstActive = false
            if (viewport.imageStatus === Image.Ready
                    && (previewPhase || rawFastPhase))
                fullResTimer.restart()
        }
        nearbyPreviewTimer.stop()
        if (viewer.editPanelOpen)
            refreshNearbyPreviews()
        else if (viewport.imageStatus === Image.Ready
                && !notifications.isLoading("image"))
            nearbyPreviewTimer.restart()
    }

    function followFullScreenMode() {
        if (!viewer.fullScreenMode) {
            nearbyPreviewTimer.stop()
            refreshNearbyPreviews()
        } else if (viewport.imageStatus === Image.Ready) {
            nearbyPreviewTimer.restart()
        }
    }

    function requestPhotoAssetProbeIfNeeded() {
        if (awaitingReplacementRaster || !FileUrls.isLocal(residentImageUrl)
                || viewport.imageStatus !== Image.Ready)
            return

        const key = residentImageUrl.toString()
        if (motionProbeRequestedUrl === key)
            return

        // The first raster is already ready before optional phone-media
        // metadata work starts. This keeps normal JPEG first-preview latency
        // independent of XMP/container probing.
        motionProbeRequestedUrl = key
        viewer.photoAssetProbe.request(residentImageUrl)
    }

    // The open picture is going: forget queued steps and its neighbours.
    function endBrowsing() {
        nearbyPreviewTimer.stop()
        nearbyPreviewsAwaitingFrame = false
        nearbyPreviewsReadyForFrame = false
        nearbyPreviewsRefreshPending = false
        browseAwaitingFrame = false
        browseImageReadyForFrame = false
        browsePendingDirection = 0
        browseScheduledDirection = 0
        browseInputGeneration += 1
        browseBurstActive = false
        browseIdleTimer.stop()
        imageOpenStartedMs = -1
    }

    function stopScheduledDecodes() {
        fullResTimer.stop()
        editorPreviewTimer.stop()
    }

    // Forget the picture and release its rasters.
    function clearImage() {
        previewPhase = false

        currentImageUrl = ""
        residentImageUrl = ""
        awaitingReplacementRaster = false
        viewer.editorSourceVersion = ""
        viewer.editorSourceChanged = false
        viewport.externalOpenFailed = false
        naturalImageSize = Qt.size(0, 0)
        viewer.displayedNaturalImageSize = Qt.size(0, 0)
        currentFileName = ""
        viewer.displayedFileName = ""
        currentImageAnimated = false
        motionProbeRequestedUrl = ""
        viewer.photoAssetProbe.cancel()
        imageLimitedToPreview = false
        rawPreviewFirst = false
        rawEmbeddedPreviewSize = Qt.size(0, 0)
        rawFastPhase = false
        rawFullDetailRequested = false
        rawMetadataProbePending = false
        rawMetadataProbeUrl = ""
        reusableWebpBase = false
        decodedFullBaseReady = false
        rawMetadataProbeTimer.stop()
        viewport.releaseStaticImages()
    }

    function stopPendingWork() {
        nearbyPreviewTimer.stop()
        viewport.previewRefreshDeferred = false
        fullResTimer.stop()
        browseIdleTimer.stop()
        rawMetadataProbeTimer.stop()
        editorPreviewTimer.stop()
    }

    Timer {
        id: nearbyPreviewTimer
        interval: 0
        repeat: false
        onTriggered: coordinator.refreshNearbyPreviews()
    }

    Timer {
        id: browseIdleTimer
        interval: 220
        repeat: false
        onTriggered: {
            coordinator.browseBurstActive = false
            if (!coordinator.browseAwaitingFrame && coordinator.viewport.imageStatus === Image.Ready
                    && (coordinator.previewPhase || coordinator.rawFastPhase)
                    && !coordinator.imageLimitedToPreview
                    && coordinator.viewer.fullResolutionRenderingEnabled)
                fullResTimer.restart()
        }
    }

    Timer {
        id: rawMetadataProbeTimer
        // Give the scene graph at least one frame to present the embedded RAW
        // preview before synchronous camera metadata probing resumes.
        interval: 34
        repeat: false
        onTriggered: coordinator.finishDeferredRawMetadataProbe()
    }

    Timer {
        id: fullResTimer
        interval: coordinator.fullResDelayMs
        repeat: false
        onTriggered: {
            if (!coordinator.imageLimitedToPreview && !coordinator.viewer.animatedPlaybackActive)
                coordinator.promoteFullRes()
        }
    }

    Timer {
        id: editorPreviewTimer
        interval: 24
        repeat: false
        onTriggered: {
            // Replacing a picture which is still decoding would show none of them
            // during a drag. The newest values follow once it has arrived.
            if (coordinator.viewport.decodePending && coordinator.previewPhase === coordinator.editRefreshPreviewPhase
                    && coordinator.renderedProviderSource === coordinator.editRefreshSource) {
                restart()
                return
            }
            const usePreview = coordinator.imageLimitedToPreview || (coordinator.rawPreviewFirst
                ? !coordinator.rawFullDetailRequested : ImageRequestPolicy.shouldUsePreview(coordinator.viewer))
            const alreadyShown = usePreview && coordinator.previewPhase
                && coordinator.viewport.imageStatus === Image.Ready && !coordinator.viewport.decodePending
            const previousSource = coordinator.renderedProviderSource
            coordinator.previewPhase = usePreview
            coordinator.refreshEditedPreviewSource()
            coordinator.editRefreshSource = coordinator.renderedProviderSource
            coordinator.editRefreshPreviewPhase = usePreview
            // Promote only after ImageViewport reports that the edited preview
            // is ready. Starting this timer here can replace a still-decoding
            // preview with a second full-resolution request, retaining two
            // large image buffers and defeating the preview stage.
            fullResTimer.stop()
            // A refresh that changed nothing reports no new image. Resume here,
            // or the photo would stay at its preview.
            if (alreadyShown && coordinator.renderedProviderSource === previousSource
                    && coordinator.viewer.fullResolutionRenderingEnabled
                    && !coordinator.browseBurstActive && !coordinator.browseAwaitingFrame)
                fullResTimer.restart()
        }
    }
}
