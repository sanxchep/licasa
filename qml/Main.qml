/*!
    Main.qml
    --------
    Main application window for Licasa.

    Author attribution: Sanxchep

    Notes:
    - The top-level Window itself is never faded.
    - Fullscreen and windowed transforms are stored independently.
    - The floating window physically follows the displayed image bounds.
    - Fullscreen image placement and windowed transforms are independent.
*/

import QtQuick
import QtQuick.Window
import "components"
import "ViewerMath.js" as ViewerMath
import "ImageRequestPolicy.js" as ImageRequestPolicy
import "FileUrls.js" as FileUrls

Window {
    id: root

    required property var windowSession
    required property var imageProbe
    required property var photoAssetProbe
    required property var motionPhotoSession
    property var motionPhotoExportService: null
    property var animationExportService: null
    required property var motionPhotoFrameSaveCoordinator
    required property var formatSupport
    required property var imageSaveService
    property var imageAnimationService: null
    property var animationController: null
    required property var nativeWindowOps
    required property var backgroundModeManager
    property var appInfo: ({ version: Qt.application.version, releaseDate: "" })
    property var languageManager: null
    required property var viewerPreferences
    required property var windowManager
    property var temporalControlsItem: temporalControlsLoader.item

    width: 1360
    height: 860
    visible: false
    title: "Licasa"
    flags: Qt.Window | Qt.FramelessWindowHint
    color: "transparent"
    onFrameSwapped: {
        windowedZoom.exactFrameSwapped()
        imageLoading.handleFrameSwapped()
    }
    onActiveFocusItemChanged: {
        if (fullscreenSideMenu.panelOpen)
            fullscreenSideMenu.revealFocusedItem(activeFocusItem)
        else if (root.editPanelOpen)
            editorSidePanel.revealFocusedItem(activeFocusItem)
    }

    readonly property bool persistentShell: windowSession.persistentShell
    readonly property string lifecycleBusyReason: {
        if (exportCloseFeedbackActive)
            return "export-results"
        if (imageSaveService.busy)
            return "saving"
        if ((motionPhotoExportService && motionPhotoExportService.busy)
                || (animationExportService && animationExportService.busy))
            return "exporting"
        if (modalInteractionVisible)
            return "modal-dialog"
        if (editorCropMode)
            return "crop-draft"
        if (editorHasAdjustments)
            return "unsaved-edits"
        if (pendingImageReveal)
            return "opening-image"
        return ""
    }

    property bool pendingImageReveal: false
    property bool pendingNavigationFit: false
    // Opening, loading and browsing state lives in ViewerLoadCoordinator.
    property alias awaitingReplacementRaster: imageLoading.awaitingReplacementRaster
    property alias currentImageUrl: imageLoading.currentImageUrl
    property alias residentImageUrl: imageLoading.residentImageUrl
    property alias naturalImageSize: imageLoading.naturalImageSize
    property alias imageRevision: imageLoading.imageRevision
    property alias lastBrowseAtMs: imageLoading.lastBrowseAtMs
    property alias browseBurstActive: imageLoading.browseBurstActive
    property alias browseAwaitingFrame: imageLoading.browseAwaitingFrame
    property alias browseImageReadyForFrame: imageLoading.browseImageReadyForFrame
    property alias browsePendingDirection: imageLoading.browsePendingDirection
    property alias browseIndexDirection: imageLoading.browseIndexDirection
    property alias nearbyPreviewsAwaitingFrame: imageLoading.nearbyPreviewsAwaitingFrame
    property alias nearbyPreviewsReadyForFrame: imageLoading.nearbyPreviewsReadyForFrame
    property alias nearbyPreviewsRefreshPending: imageLoading.nearbyPreviewsRefreshPending
    property alias currentFileName: imageLoading.currentFileName
    property alias currentImageAnimated: imageLoading.currentImageAnimated
    property alias renderedProviderSource: imageLoading.renderedProviderSource
    property alias imageSessionGeneration: imageLoading.imageSessionGeneration
    property alias previewPhase: imageLoading.previewPhase
    property alias imageLimitedToPreview: imageLoading.imageLimitedToPreview
    property alias rawPreviewFirst: imageLoading.rawPreviewFirst
    property alias rawEmbeddedPreviewSize: imageLoading.rawEmbeddedPreviewSize
    property alias rawFastPhase: imageLoading.rawFastPhase
    property alias rawFullDetailRequested: imageLoading.rawFullDetailRequested
    property alias reusableWebpBase: imageLoading.reusableWebpBase
    property alias decodedFullBaseReady: imageLoading.decodedFullBaseReady
    property alias keepsDecodedRaster: imageLoading.keepsDecodedRaster

    readonly property bool editorSourceAvailable: !awaitingReplacementRaster && hasAssignedImage()
    property bool fullScreenMode: true

    // Metadata for the next file can arrive while the previous file is still
    // painted. Keep its displayed geometry until the replacement is ready.
    property size displayedNaturalImageSize: Qt.size(0, 0)
    Connections {
        target: root.windowManager
        function onNavigationKeyReleased(window, direction) {
            if (window === root)
                imageLoading.releaseBrowseKey(direction)
        }
        function onQuitBlocked(reason) {
            if (root.exportPreventsClose())
                return
            if (root.failedDraftPreventsClose()) {
                root.show()
                root.raise()
                root.requestActivate()
                return
            }
            const message = reason === "unsaved-edits" || reason === "crop-draft"
                ? qsTr("Save your changes, or export them and close the picture, then quit again.")
                : qsTr("Finish the current save, export or file dialog, then quit again.")
            notificationCenter.finish("quit", "error", qsTr("Licasa is still in use"), message)
        }
    }
    property string displayedFileName: ""
    readonly property bool gnomeWayland: nativeWindowOps.gnomeWayland === true
    readonly property bool showGnomeTopBar: gnomeWayland && viewerPreferences.showGnomeTopBar === true
    property bool compositorMaximized: false
    Connections {
        target: root.nativeWindowOps
        function onFullscreenMaximizationChanged(window, maximized) {
            if (window === root)
                root.compositorMaximized = root.showGnomeTopBar && root.fullScreenMode && maximized
        }
    }
    readonly property bool fullscreenOpacityEditable: nativeWindowOps.nativeWayland !== true
        || (showGnomeTopBar && fullScreenMode && visible && compositorMaximized
            && visibility === Window.Maximized)
    onShowGnomeTopBarChanged: {
        if (fullScreenMode && visible)
            syncWindowVisibility()
    }

    readonly property real fullscreenBackdropOpacity: viewerPreferences.fullscreenBackgroundOpacity
    readonly property bool transparencyCheckerboardEnabled: viewerPreferences.transparencyCheckerboardEnabled
    readonly property real transparencyCheckerboardOpacity: viewerPreferences.transparencyCheckerboardOpacity
    readonly property bool windowedTransparencyCheckerboardEnabled:
        viewerPreferences.windowedTransparencyCheckerboardEnabled
    readonly property real windowedTransparencyOpacity:
        viewerPreferences.windowedTransparencyOpacity
    readonly property bool animatedPlaybackActive: currentImageAnimated
        && (visible || pendingImageReveal)
        && viewerPreferences.animatedImagePlaybackEnabled
        && !editPanelOpen
        && !editorHasAdjustments
        && !imageSaveService.busy
    // An active motion session can own the processing gate while a queued
    // still promotion waits. Pause and Seek must remain usable in that case.
    readonly property bool playbackInteractionEnabled: !imageSaveService.busy
        && (!motionPhotoExportService || !motionPhotoExportService.busy)
        && (!animationExportService || !animationExportService.busy)
        && (!imageViewport.decodePending || (motionPhotoSession && motionPhotoSession.active))
    // Play, pause and frame stepping from the keyboard, when nothing is in the way.
    readonly property bool playbackKeysEnabled: playbackInteractionEnabled && !editPanelOpen
        && !editorHasAdjustments && !fullscreenSideMenu.panelOpen
        && !notificationCenter.historyOpen
    // A focused button keeps Space for itself.
    readonly property bool keyboardPlaybackAvailable: playbackKeysEnabled
        && !(activeFocusItem && activeFocusItem.activeFocusOnTab)
        && (temporalControlsItem ? temporalControlsItem.visible
            : !fullScreenMode && !currentImageAnimated && !!motionPhotoSession
                && motionPhotoSession.available)
    readonly property bool keyboardFrameStepAvailable: playbackKeysEnabled
        && !!temporalControlsItem && temporalControlsItem.visible && temporalControlsItem.canStep

    function togglePlaybackFromKeyboard() {
        if (temporalControlsItem)
            temporalControlsItem.togglePlaybackRequested()
        else if (motionPhotoSession)
            motionPhotoSession.togglePlayback()
    }

    function stepFrameFromKeyboard(delta) {
        if (temporalControlsItem)
            temporalControlsItem.stepRequested(delta)
    }

    Connections {
        target: root.motionPhotoSession
        ignoreUnknownSignals: true
        function onErrorChanged() {
            const message = root.motionPhotoSession.failureMessage
            if (message)
                notificationCenter.finish("motion-playback", "error",
                                          qsTr("Video could not play"), message)
        }
    }

    readonly property bool smoothImageScalingEnabled:
        viewerPreferences.smoothImageScalingEnabled
    readonly property bool mipmapImageScalingEnabled:
        viewerPreferences.mipmapImageScalingEnabled
    readonly property bool pixelAlignedRenderingEnabled:
        viewerPreferences.pixelAlignedRenderingEnabled
    readonly property bool fullResolutionRenderingEnabled:
        viewerPreferences.fullResolutionRenderingEnabled
    readonly property bool colorManagedRenderingEnabled:
        viewerPreferences.colorManagedRenderingEnabled
    // One setting for every window, and part of each window's image request.
    onColorManagedRenderingEnabledChanged: {
        if (!FileUrls.isLocal(currentImageUrl))
            return
        imageRevision += 1
        refreshEditedPreviewSource()
    }

    onCurrentImageAnimatedChanged: {
        if (currentImageAnimated && !animationController && imageAnimationService)
            animationController = imageAnimationService.createController(root)
    }

    Binding {
        target: root.animationController
        property: "source"
        value: root.residentImageUrl || ""
        when: root.animationController !== null
    }
    Binding {
        target: root.animationController
        property: "active"
        value: root.animatedPlaybackActive
        when: root.animationController !== null
    }
    Binding {
        target: root.animationController
        property: "speed"
        value: root.viewerPreferences.animationSpeed
        when: root.animationController !== null
    }
    readonly property real cropShieldOpacity: viewerPreferences.cropShieldOpacity

    readonly property real minScale: 0.02
    readonly property bool rasterPixelZoomEnabled: {
        const name = (displayedFileName || FileUrls.fileName(residentImageUrl)).toLowerCase()
        return !name.endsWith(".svg") && !name.endsWith(".svgz")
    }
    // A source pixel may grow to fill the current display. SVG keeps its
    // previous zoom policy until it has a dedicated vector rendering path.
    readonly property real maxScale: rasterPixelZoomEnabled
        ? Math.max(16, Math.ceil(Math.max(Screen.width, Screen.height,
            imageViewport.width, imageViewport.height) * effectiveDpr()))
        : 16.0
    readonly property real fullScreenWheelSensitivity: 1.0015
    readonly property real windowedWheelSensitivity: 1.0009
    readonly property real openFitPadding: 0.70
    readonly property real editorFitPadding: 0.88
    readonly property real editorViewportMargin: 24
    readonly property real fullscreenRecoveryGrip: 48
    readonly property int zoomAnimationDurationMs: 160
    readonly property real cornerControlSize: 48
    readonly property real cornerControlMargin: 24

    property real currentScale: 1.0
    property real panX: 0
    property real panY: 0
    property bool fitMode: true
    property real fitPadding: openFitPadding
    property real lastReadyImageWidth: 0
    property real lastReadyImageHeight: 0

    readonly property real previewOverscanFactor: 1.20
    readonly property real previewTriggerRatio: 1.15
    readonly property int maxPreviewDecodeExtent: 8192
    // Give rapid arrow browsing time to cancel a costly full JPEG decode.
    // A full preload can finish just after the preview's cache snapshot. Treat
    // that matching ready slot like a retained base without waiting another 80 ms.
    readonly property int fullResUpgradeDelayMs: decodedFullBaseReady ? 32
        : ImageRequestPolicy.isLargeTiff(root) ? 120
        : ImageRequestPolicy.isLargeJpeg(root) ? 220
        : imageViewport.speculativeFullReady || !(editPanelOpen || editorHasAdjustments) ? 32
        // A slider moves faster than a full-resolution edit. Let it settle first.
        : 80

    readonly property real maxWheelDeltaPerEvent: 120

    property real fullscreenSavedScale: 1.0
    property real fullscreenSavedPanX: 0.0
    property real fullscreenSavedPanY: 0.0
    property bool fullscreenSavedFitMode: true
    property real fullscreenSavedFitPadding: openFitPadding
    // The saved scale and position are pixels of a view this large.
    property real fullscreenSavedWidth: 0.0
    property real fullscreenSavedHeight: 0.0
    property bool fullscreenStateValid: false

    property real fullscreenTargetScale: 1.0
    property real zoomAnchorViewportX: 0.0
    property real zoomAnchorViewportY: 0.0
    property real zoomAnchorImageX: 0.0
    property real zoomAnchorImageY: 0.0
    property bool fullscreenZoomAnchorActive: false
    property int screenRevision: 0

    property bool infoOverlayEnabled: true
    property bool smoothMenuMotionEnabled: true

    property bool editPanelOpen: false
    property int editorComputeWarmupRevision: 0

    onEditPanelOpenChanged: {
        invalidateExportEstimate()
        if (editPanelOpen)
            stopMotionPhotoPlaybackForLifecycle()
        imageLoading.followEditPanel()
    }
    property real editorWorkspaceInset: 0.0
    property string cropAspectPreset: "free"
    property real cropAspectRatio: 0.0

    property alias editorExposure: editorSession.exposure
    property alias editorContrast: editorSession.contrast
    property alias editorHighlights: editorSession.highlights
    property alias editorShadows: editorSession.shadows
    property alias editorSaturation: editorSession.saturation
    property alias editorVibrance: editorSession.vibrance
    property alias editorWarmth: editorSession.warmth
    property alias editorTint: editorSession.tint
    property alias editorBlur: editorSession.blur
    property alias editorSharpen: editorSession.sharpen
    property alias editorVignette: editorSession.vignette

    property alias editorFlipHorizontal: editorSession.flipHorizontal
    property alias editorFlipVertical: editorSession.flipVertical
    property alias editorQuarterTurns: editorSession.quarterTurns
    property int displayedQuarterTurns: 0

    property alias editorCropX: editorSession.cropX
    property alias editorCropY: editorSession.cropY
    property alias editorCropWidth: editorSession.cropWidth
    property alias editorCropHeight: editorSession.cropHeight
    property real displayedCropX: 0.0
    property real displayedCropY: 0.0
    property real displayedCropWidth: 1.0
    property real displayedCropHeight: 1.0
    property alias editorCropMode: editorSession.cropMode
    property alias draftCropX: editorSession.draftCropX
    property alias draftCropY: editorSession.draftCropY
    property alias draftCropWidth: editorSession.draftCropWidth
    property alias draftCropHeight: editorSession.draftCropHeight

    property alias editorExportFormat: editorSession.exportFormat
    property alias editorExportScale: editorSession.exportScale
    property alias editorExportQuality: editorSession.exportQuality
    property alias compareOriginal: editorSession.compareOriginal
    property string editorSaveStatus: ""
    // Save, export and file-dialog state belongs to ViewerSaveCoordinator;
    // tests, diagnostics and C++ keep reading it here.
    readonly property alias fileDialogVisible: fileActions.fileDialogVisible
    property alias pendingSaveKind: fileActions.pendingSaveKind
    property alias ownedSaveKind: fileActions.ownedSaveKind
    property alias failedSaveHasDraft: fileActions.failedSaveHasDraft
    property alias pendingCopyIntent: fileActions.pendingCopyIntent
    property alias closeExportResults: fileActions.closeExportResults
    property alias closeSavePending: fileActions.closeSavePending
    property alias closeMotionPending: fileActions.closeMotionPending
    property alias closeAnimationPending: fileActions.closeAnimationPending
    property alias exportCloseFeedbackActive: fileActions.exportCloseFeedbackActive
    property alias frameSaveGenerationAtOpen: fileActions.frameSaveGenerationAtOpen
    property alias shortcutsVisible: keyboardShortcuts.shortcutsVisible
    property string editorSourceVersion: ""
    property bool editorSourceChanged: false

    function editorSourceIsCurrent() {
        if (awaitingReplacementRaster)
            return false
        if (editorSourceVersion.length > 0 && imageSaveService.sourceVersion(residentImageUrl) !== editorSourceVersion) {
            editorSourceChanged = true
            editorSaveStatus = qsTr("The original image changed. Reopen it before saving.")
            return false
        }
        return !editorSourceChanged
    }
    property int exportEstimateRevision: 0
    property string exportEstimateText: ""
    property string exportEstimateError: ""

    function invalidateExportEstimate() {
        if (exportEstimateError.length > 0 && editorSaveStatus === exportEstimateError)
            editorSaveStatus = ""
        exportEstimateError = ""
        exportEstimateRevision += 1
        exportSizeTimer.stop()
        if (editorSourceChanged) { exportEstimateText = qsTr("Source changed"); return }
        if (!editPanelOpen || editorSidePanel.activeTool !== "export" || editorCropMode) {
            exportEstimateText = ""
            return
        }
        exportEstimateText = qsTr("Estimating…")
        exportSizeTimer.restart()
    }

    Timer {
        id: exportSizeTimer
        interval: 350
        onTriggered: {
            if (root.editPanelOpen && editorSidePanel.activeTool === "export")
                root.imageSaveService.estimateSize(root.residentImageUrl,
                    -root.exportEstimateRevision - 1, root.editorEditValues(),
                    editorSession.exportValues(), root)
        }
    }

    property int cropEstimateRevision: 0
    property string cropEstimateText: ""

    onResidentImageUrlChanged: { invalidateCropEstimate(); invalidateExportEstimate() }
    onEditorCropModeChanged: invalidateCropEstimate()
    onDraftCropXChanged: invalidateCropEstimate()
    onDraftCropYChanged: invalidateCropEstimate()
    onDraftCropWidthChanged: invalidateCropEstimate()
    onDraftCropHeightChanged: invalidateCropEstimate()
    onEditorExportFormatChanged: invalidateCropEstimate()
    onEditorExportScaleChanged: invalidateCropEstimate()
    onEditorExportQualityChanged: invalidateCropEstimate()

    readonly property bool editorHasAdjustments: editorSession.hasAdjustments
    readonly property bool openRequiresNewWindow: editorHasAdjustments || editorCropMode
        || ownedSaveKind.length > 0
        || (hasAssignedImage() && imageViewport.imageStatus !== Image.Error
            && String(residentImageUrl) !== String(windowManager.defaultImageUrl))

    function clamp(v, lo, hi) {
        return ViewerMath.clamp(v, lo, hi)
    }

    function boolFlag(v) {
        return v ? "1" : "0"
    }

    function normalizedQuarterTurns(value) {
        const remainder = value % 4
        return remainder < 0 ? remainder + 4 : remainder
    }

    function effectiveEditorQuarterTurns() {
        return compareOriginal ? 0 : normalizedQuarterTurns(editorQuarterTurns)
    }

    function effectiveEditorCropX() {
        return compareOriginal || editorCropMode ? 0.0 : editorCropX
    }

    function effectiveEditorCropY() {
        return compareOriginal || editorCropMode ? 0.0 : editorCropY
    }

    function effectiveEditorCropWidth() {
        return compareOriginal || editorCropMode ? 1.0 : editorCropWidth
    }

    function effectiveEditorCropHeight() {
        return compareOriginal || editorCropMode ? 1.0 : editorCropHeight
    }

    function effectiveDpr() {
        // screenRevision makes the binding reevaluate after a cross-monitor
        // move, even on platforms that keep the same Window object alive.
        return nativeWindowOps.windowDevicePixelRatio(root)
            + screenRevision * 0
    }

    function transformedNaturalWidth(quarterTurns) {
        return normalizedQuarterTurns(quarterTurns) % 2 === 0
            ? naturalImageSize.width
            : naturalImageSize.height
    }

    function transformedNaturalHeight(quarterTurns) {
        return normalizedQuarterTurns(quarterTurns) % 2 === 0
            ? naturalImageSize.height
            : naturalImageSize.width
    }

    function croppedPixelExtent(fullExtent, cropStart, cropExtent) {
        const left = Math.floor(clamp(cropStart, 0.0, 1.0) * fullExtent)
        const right = Math.ceil(clamp(cropStart + cropExtent, 0.0, 1.0) * fullExtent)
        return Math.max(1, right - left)
    }

    function imageWidth() {
        if (displayedNaturalImageSize.width > 0 && displayedNaturalImageSize.height > 0) {
            return croppedPixelExtent(
                normalizedQuarterTurns(displayedQuarterTurns) % 2 === 0
                    ? displayedNaturalImageSize.width : displayedNaturalImageSize.height,
                displayedCropX,
                displayedCropWidth
            )
        }
        return Math.max(1, imageViewport.imageImplicitWidth)
    }

    function imageHeight() {
        if (displayedNaturalImageSize.width > 0 && displayedNaturalImageSize.height > 0) {
            return croppedPixelExtent(
                normalizedQuarterTurns(displayedQuarterTurns) % 2 === 0
                    ? displayedNaturalImageSize.height : displayedNaturalImageSize.width,
                displayedCropY,
                displayedCropHeight
            )
        }
        return Math.max(1, imageViewport.imageImplicitHeight)
    }

    function imageRight() {
        return imageX() + imageWidth() * currentScale
    }

    function imageBottom() {
        return imageY() + imageHeight() * currentScale
    }

    function windowedCloseButtonX(buttonWidth) {
        const margin = 8
        if (!hasImage())
            return imageViewport.inputRegion.x + imageViewport.inputRegion.width - buttonWidth - margin

        const desired = imageRight() - buttonWidth - margin
        return clamp(desired, margin, imageViewport.width - buttonWidth - margin)
    }

    function windowedCloseButtonY(buttonHeight) {
        const margin = 8
        if (!hasImage())
            return imageViewport.inputRegion.y + margin

        const desired = imageY() + margin
        return clamp(desired, margin, imageViewport.height - buttonHeight - margin)
    }

    function hasImage() {
        return imageViewport.imageStatus === Image.Ready
            && imageWidth() > 0
            && imageHeight() > 0
    }

    function hasAssignedImage() {
        return FileUrls.isLocal(residentImageUrl) || FileUrls.isLocal(currentImageUrl) || hasImage()
    }

    function editorWorkspaceProgress() {
        const targetInset = Math.max(1.0, targetEditorWorkspaceInset(true))
        return root.fullScreenMode
            ? clamp(editorWorkspaceInset / targetInset, 0.0, 1.0)
            : 0.0
    }

    function contentAreaRightMargin() {
        return editorViewportMargin * editorWorkspaceProgress()
    }

    function contentAreaBottomMargin() {
        return editorViewportMargin * editorWorkspaceProgress()
    }

    function contentAreaWidth() {
        return Math.max(
            1.0,
            imageViewport.width - contentAreaLeft() - contentAreaRightMargin()
        )
    }

    function contentAreaHeight() {
        return Math.max(
            1.0,
            imageViewport.height - contentAreaTop() - contentAreaBottomMargin()
        )
    }

    function contentAreaLeft() {
        return root.fullScreenMode ? Math.max(0.0, editorWorkspaceInset) : 0.0
    }

    function contentAreaTop() {
        return editorViewportMargin * editorWorkspaceProgress()
    }

    function scaleForBoundingBox(maxWidth, maxHeight) {
        if (!hasImage())
            return 1.0

        return ViewerMath.fitScale(
            imageWidth(),
            imageHeight(),
            maxWidth,
            maxHeight,
            minScale,
            maxScale
        )
    }

    function fitScaleFor(padding) {
        return scaleForBoundingBox(
            Math.max(1.0, contentAreaWidth() * padding),
            Math.max(1.0, contentAreaHeight() * padding)
        )
    }

    function centeredX(scaleValue) {
        const s = scaleValue === undefined ? currentScale : scaleValue

        return contentAreaLeft() + (contentAreaWidth() - imageWidth() * s) / 2
    }

    function centeredY(scaleValue) {
        const s = scaleValue === undefined ? currentScale : scaleValue

        return contentAreaTop() + (contentAreaHeight() - imageHeight() * s) / 2
    }

    function imageX() {
        if (root.fullScreenMode)
            return centeredX() + panX

        return windowedZoom.imageX()
    }

    function imageY() {
        if (root.fullScreenMode)
            return centeredY() + panY

        return windowedZoom.imageY()
    }

    // The first hidden image window can briefly be 1 pixel wide. Request a
    // useful bounded preview before the native window has its final size.
    function previewSourceWidth() {
        return ImageRequestPolicy.previewExtent(root, imageViewport.width > 64
            ? imageViewport.width : Math.min(Math.max(1360, Screen.width), 2560))
    }

    function previewSourceHeight() {
        return ImageRequestPolicy.previewExtent(root, imageViewport.height > 64
            ? imageViewport.height : Math.min(Math.max(860, Screen.height), 1440))
    }

    function burstPreviewSize() {
        return ImageRequestPolicy.burstSize(previewSourceWidth(), previewSourceHeight())
    }

    function currentImageMegapixels() {
        if (naturalImageSize.width <= 0 || naturalImageSize.height <= 0)
            return 0.0
        return naturalImageSize.width * naturalImageSize.height / 1000000.0
    }

    function cancelZoomAnimations() {
        windowedZoom.cancelAnimation()

        fullscreenZoomAnimation.stop()
        fullscreenZoomAnchorActive = false
        fullscreenTargetScale = currentScale
    }

    function applyFit(padding) {
        if (!hasImage())
            return

        fullscreenZoomAnimation.stop()
        fullscreenZoomAnchorActive = false
        fitMode = true
        fitPadding = padding
        currentScale = fitScaleFor(fitPadding)
        fullscreenTargetScale = currentScale
        panX = 0
        panY = 0
    }

    function refitToViewport() {
        if (!hasImage() || !root.fullScreenMode || !fitMode)
            return
        // The size a zoomed or moved view waits for can arrive after full screen was entered.
        if (fullscreenStateValid && !fullscreenSavedFitMode) {
            restoreFullscreenViewState()
            return
        }
        currentScale = fitScaleFor(fitPadding)
        fullscreenTargetScale = currentScale
        panX = 0
        panY = 0
    }

    function defaultFullscreenFitPadding() {
        return editPanelOpen ? editorFitPadding : openFitPadding
    }

    function resetFullscreenView() {
        if (!hasImage())
            return

        applyFit(defaultFullscreenFitPadding())
    }

    function fullscreenImageNeedsRecovery() {
        if (!hasImage())
            return false

        return ViewerMath.needsViewportRecovery(
            imageX(),
            imageY(),
            imageWidth() * currentScale,
            imageHeight() * currentScale,
            contentAreaLeft(),
            contentAreaTop(),
            contentAreaWidth(),
            contentAreaHeight(),
            fullscreenRecoveryGrip
        )
    }

    function clampPanToViewport() {
        if (!hasImage() || !root.fullScreenMode)
            return

        const scaledW = imageWidth() * currentScale
        const scaledH = imageHeight() * currentScale
        const cx = centeredX()
        const cy = centeredY()
        let ix = cx + panX
        let iy = cy + panY

        // Check the raw dragged position before constraining it. Otherwise a
        // completely lost image is converted into a hard-to-find sliver and
        // can no longer be distinguished from an intentional edge placement.
        if (fullscreenImageNeedsRecovery()) {
            resetFullscreenView()
            return
        }

        // Picasa-style free placement: smaller images may be moved anywhere in
        // fullscreen instead of snapping back to center. Keep only a small grab
        // strip visible so an image cannot be lost completely off-screen.
        ix = contentAreaLeft() + ViewerMath.freeImagePosition(
            ix - contentAreaLeft(), scaledW, contentAreaWidth(), fullscreenRecoveryGrip)
        iy = contentAreaTop() + ViewerMath.freeImagePosition(
            iy - contentAreaTop(), scaledH, contentAreaHeight(), fullscreenRecoveryGrip)

        panX = ix - cx
        panY = iy - cy
    }

    function recoverFullscreenImageIfLost() {
        if (!fullScreenMode || !hasImage())
            return

        if (fullscreenImageNeedsRecovery())
            resetFullscreenView()
    }

    function targetEditorWorkspaceInset(open) {
        return open ? editorSidePanel.workspaceBoundaryX : 0.0
    }

    function animateWorkspaceFit(open) {
        cancelZoomAnimations()
        editorLayoutAnimation.stop()

        const targetInset = targetEditorWorkspaceInset(open)
        const targetPadding = open ? editorFitPadding : openFitPadding
        fitMode = true
        fitPadding = targetPadding
        fullscreenStateValid = false

        if (!hasImage()) {
            editorWorkspaceInset = targetInset
            return
        }

        const targetScale = ViewerMath.fitScaleForInsetWorkspace(
            imageWidth(), imageHeight(), imageViewport.width, imageViewport.height,
            targetInset, open ? editorViewportMargin : 0.0, targetPadding,
            minScale, maxScale
        )
        fullscreenTargetScale = targetScale

        editorInsetAnimation.from = editorWorkspaceInset
        editorInsetAnimation.to = targetInset
        editorScaleAnimation.from = currentScale
        editorScaleAnimation.to = targetScale
        editorPanXAnimation.from = panX
        editorPanXAnimation.to = 0.0
        editorPanYAnimation.from = panY
        editorPanYAnimation.to = 0.0
        editorLayoutAnimation.start()
    }

    function refitEditorWorkspace() {
        if (editPanelOpen && fullScreenMode)
            animateWorkspaceFit(true)
    }

    function setEditPanelOpen(open, recoveringDraft = false) {
        if (!open) finishPendingEditorInput(true)
        const shouldOpen = open && root.fullScreenMode && root.editorSourceAvailable
        if (shouldOpen && fullscreenSideMenu.panelVisible && !recoveringDraft)
            return
        if (editPanelOpen === shouldOpen
                && Math.abs(editorWorkspaceInset - targetEditorWorkspaceInset(shouldOpen)) < 0.5) {
            return
        }

        if (!shouldOpen) {
            editorSession.cancelCrop()
            cropAspectPreset = "free"
            cropAspectRatio = 0.0
            if (compareOriginal) {
                compareOriginal = false
                scheduleEditedPreviewRefresh()
            }
        } else {
            notificationCenter.historyOpen = false
        }
        const openingEditor = shouldOpen && !editPanelOpen
        animateWorkspaceFit(shouldOpen)
        editPanelOpen = shouldOpen

        if (openingEditor && hasImage()) {
            // The current ready slot remains visible while the provider warms
            // CUDA/OpenCL on its decode worker. The first slider movement then
            // avoids paying driver/context/JIT startup synchronously.
            editorComputeWarmupRevision += 1
            refreshEditedPreviewSource()
        }
    }

    function closeEditorImmediately() {
        editorLayoutAnimation.stop()
        editorSession.cancelCrop()
        cropAspectPreset = "free"
        cropAspectRatio = 0.0
        editPanelOpen = false
        editorWorkspaceInset = 0.0

        if (hasImage() && fullScreenMode && fitMode)
            applyFit(openFitPadding)
    }

    function scheduleEditedPreviewRefresh() {
        if (!editorSourceIsCurrent()) return
        if (!hasAssignedImage())
            return

        editorSaveStatus = ""
        imageLoading.scheduleEditedPreview()
    }

    function rememberCurrentWindowedGeometry() {
        windowedZoom.captureGeometry()
    }

    function captureFullscreenViewState() {
        if (!root.fullScreenMode || !hasImage())
            return

        fullscreenZoomAnimation.stop()
        fullscreenZoomAnchorActive = false
        fullscreenSavedScale = currentScale
        fullscreenSavedPanX = panX
        fullscreenSavedPanY = panY
        fullscreenSavedFitMode = fitMode
        fullscreenSavedFitPadding = fitPadding
        fullscreenSavedWidth = imageViewport.width
        fullscreenSavedHeight = imageViewport.height
        fullscreenStateValid = true
        fullscreenTargetScale = currentScale
    }

    function restoreFullscreenViewState() {
        if (!root.fullScreenMode || !hasImage())
            return

        fullscreenZoomAnimation.stop()
        fullscreenZoomAnchorActive = false

        if (!fullscreenStateValid || fullscreenSavedFitMode) {
            applyFit(fullscreenStateValid ? fullscreenSavedFitPadding : openFitPadding)
            return
        }

        // On a monitor of another size those pixels would show the photo out of proportion
        // and off-centre. It starts fitted there.
        if (imageViewport.width !== fullscreenSavedWidth
                || imageViewport.height !== fullscreenSavedHeight) {
            applyFit(openFitPadding)
            return
        }

        fitMode = false
        fitPadding = fullscreenSavedFitPadding
        currentScale = clamp(fullscreenSavedScale, minScale, maxScale)
        fullscreenTargetScale = currentScale
        panX = fullscreenSavedPanX
        panY = fullscreenSavedPanY
        clampPanToViewport()
    }

    function syncWindowVisibility() {
        if (!root.visible)
            return

        nativeWindowOps.showWindow(root, root.fullScreenMode, root.showGnomeTopBar)
    }

    function setFullScreenState(enabled) {
        if (windowedMove.active)
            windowedMove.finish()

        if (enabled === root.fullScreenMode) {
            syncWindowVisibility()
            root.raise()
            root.requestActivate()
            return
        }

        if (enabled) {
            cancelZoomAnimations()
            rememberCurrentWindowedGeometry()
            editPanelOpen = false
            editorWorkspaceInset = 0.0
            root.fullScreenMode = true
            fullscreenApplyTimer.restart()
        } else {
            closeEditorImmediately()
            captureFullscreenViewState()
            if (root.compareOriginal) {
                root.compareOriginal = false
                root.scheduleEditedPreviewRefresh()
            }
            windowedZoom.beginProgrammaticGeometryChange()
            root.fullScreenMode = false
            windowedZoom.restore()
        }

        syncWindowVisibility()
        root.raise()
        root.requestActivate()
    }

    function beginEditorInteraction() {
        editorSession.beginInteraction()
    }

    function finishEditorInteraction() {
        editorSession.finishInteraction()
    }

    function undoEditorChange() {
        if (editorSourceChanged) return
        finishPendingEditorInput(false)
        editorSession.undo()
    }

    function redoEditorChange() {
        if (editorSourceChanged) return
        finishPendingEditorInput(false)
        editorSession.redo()
    }

    function beginCropMode() {
        finishPendingEditorInput(true)
        if (!editorSourceAvailable || !hasImage() || editorCropMode)
            return

        cropAspectPreset = "free"
        cropAspectRatio = 0.0
        editorSession.beginCrop()
    }

    function updateDraftCrop(x, y, width, height) {
        editorSession.updateDraftCrop(x, y, width, height)
    }

    function applyCropPreset(name) {
        if (!editorCropMode)
            beginCropMode()
        if (!editorCropMode)
            return

        const transformedWidth = transformedNaturalWidth(editorQuarterTurns)
        const transformedHeight = transformedNaturalHeight(editorQuarterTurns)

        if (name === "free") {
            cropAspectPreset = "free"
            cropAspectRatio = 0.0
            return
        }

        if (name === "full") {
            cropAspectPreset = "free"
            cropAspectRatio = 0.0
            editorSession.applyCropPreset("original", transformedWidth, transformedHeight)
            return
        }

        const ratio = name === "original"
            ? transformedWidth / Math.max(1.0, transformedHeight)
            : editorSession.cropPresetRatio(name)
        if (editorSession.applyCropRatio(ratio, transformedWidth, transformedHeight)) {
            cropAspectPreset = name
            cropAspectRatio = ratio
        }
    }

    function applyCustomCropAspectRatio(requestedRatio) {
        if (!Number.isFinite(requestedRatio) || requestedRatio <= 0)
            return
        if (!editorCropMode)
            beginCropMode()
        if (!editorCropMode)
            return

        const transformedWidth = transformedNaturalWidth(editorQuarterTurns)
        const transformedHeight = transformedNaturalHeight(editorQuarterTurns)
        if (editorSession.applyCropRatio(requestedRatio, transformedWidth, transformedHeight)) {
            cropAspectPreset = "custom"
            cropAspectRatio = requestedRatio
        } else {
            editorSaveStatus = qsTr("That crop ratio is too extreme for this image.")
        }
    }

    function applyDraftCrop() {
        editorSession.applyDraftCrop()
        cropAspectPreset = "free"
        cropAspectRatio = 0.0
    }

    function cancelCropMode() {
        editorSession.cancelCrop()
        cropAspectPreset = "free"
        cropAspectRatio = 0.0
    }

    function draftCropOutputWidth() {
        if (naturalImageSize.width <= 0 || naturalImageSize.height <= 0)
            return 0
        return croppedPixelExtent(
            transformedNaturalWidth(editorQuarterTurns),
            draftCropX,
            draftCropWidth
        )
    }

    function draftCropOutputHeight() {
        if (naturalImageSize.width <= 0 || naturalImageSize.height <= 0)
            return 0
        return croppedPixelExtent(
            transformedNaturalHeight(editorQuarterTurns),
            draftCropY,
            draftCropHeight
        )
    }

    function formatFileSize(byteCount) {
        if (!Number.isFinite(byteCount) || byteCount <= 0)
            return ""

        const units = ["B", "KiB", qsTr("MiB"), "GiB"]
        let value = byteCount
        let unitIndex = 0
        while (value >= 1024 && unitIndex < units.length - 1) {
            value /= 1024
            unitIndex += 1
        }

        const decimals = unitIndex === 0 || value >= 100 ? 0 : value >= 10 ? 1 : 2
        return value.toFixed(decimals) + " " + units[unitIndex]
    }

    function invalidateCropEstimate() {
        cropEstimateRevision += 1
        cropSizeEstimateTimer.stop()
        if (!editorCropMode || !FileUrls.isLocal(residentImageUrl)) {
            cropEstimateText = ""
            imageSaveService.cancelSizeEstimate(root)
            return
        }
        cropEstimateText = qsTr("calculating…")
        cropSizeEstimateTimer.restart()
    }

    function draftCropEstimatedFileSize() {
        return cropEstimateText
    }

    Timer {
        id: cropSizeEstimateTimer
        interval: 500
        repeat: false
        onTriggered: {
            if (!root.editorCropMode || !FileUrls.isLocal(root.residentImageUrl))
                return
            const edits = root.editorEditValues()
            edits.cropX = root.draftCropX
            edits.cropY = root.draftCropY
            edits.cropWidth = root.draftCropWidth
            edits.cropHeight = root.draftCropHeight
            root.imageSaveService.estimateSize(
                root.residentImageUrl,
                root.cropEstimateRevision,
                edits,
                editorSession.exportValues(), root
            )
        }
    }

    Connections {
        target: editorSession
        function onEditsChanged() {
            root.invalidateCropEstimate()
            root.invalidateExportEstimate()
        }
        function onExportChanged() {
            root.invalidateCropEstimate()
            root.invalidateExportEstimate()
        }
    }

    function editedOutputWidth(scaleValue) {
        if (naturalImageSize.width <= 0 || naturalImageSize.height <= 0)
            return 0
        return Math.max(1, Math.round(croppedPixelExtent(
            transformedNaturalWidth(editorQuarterTurns), editorCropX, editorCropWidth)
            * scaleValue))
    }

    function editedOutputHeight(scaleValue) {
        if (naturalImageSize.width <= 0 || naturalImageSize.height <= 0)
            return 0
        return Math.max(1, Math.round(croppedPixelExtent(
            transformedNaturalHeight(editorQuarterTurns), editorCropY, editorCropHeight)
            * scaleValue))
    }

    function resetEditorAdjustments() {
        finishPendingEditorInput(false)
        editorSaveStatus = ""
        editorSession.reset()
    }

    function applyEditorPreset(name) {
        finishPendingEditorInput(true)
        editorSession.applyPreset(name)
    }

    function clearEditorSessionState(resetExportSettings, preserveDisplayedGeometry) {
        finishPendingEditorInput(false)
        failedSaveHasDraft = false
        editorSession.clear(resetExportSettings)
        cropAspectPreset = "free"
        cropAspectRatio = 0.0
        if (preserveDisplayedGeometry)
            return
        displayedQuarterTurns = 0
        displayedCropX = 0.0
        displayedCropY = 0.0
        displayedCropWidth = 1.0
        displayedCropHeight = 1.0
    }

    function finishPendingEditorInput(apply) {
        const input = activeFocusItem as EditorNumber
        if (input) input.finishEditing(apply)
    }

    function stopMotionPhotoPlaybackForLifecycle() {
        // Stop even before the backend reports active: first-play setup is
        // asynchronous and a lifecycle transition must cancel in-flight media.
        if (motionPhotoSession && motionPhotoSession.available)
            motionPhotoSession.stop()
    }

    function clearImageState() {
        fileActions.resetSaveState()
        imageLoading.endBrowsing()
        stopMotionPhotoPlaybackForLifecycle()
        imageLoading.stopScheduledDecodes()
        cancelZoomAnimations()
        imageLoading.clearImage()

        currentScale = 1.0
        lastReadyImageWidth = 0
        lastReadyImageHeight = 0
        panX = 0
        panY = 0
        fitMode = true
        fitPadding = openFitPadding
        windowedMove.cancel()
        windowedZoom.reset()
        fullscreenSavedScale = 1.0
        fullscreenSavedPanX = 0.0
        fullscreenSavedPanY = 0.0
        fullscreenSavedFitMode = true
        fullscreenSavedFitPadding = openFitPadding
        fullscreenStateValid = false
        fullscreenTargetScale = 1.0
        pendingImageReveal = false
        pendingNavigationFit = false

        clearEditorSessionState(true)
        editorLayoutAnimation.stop()
        editPanelOpen = false
        editorWorkspaceInset = 0.0
        editorSaveStatus = ""

        imageRevision += 1
        refreshEditedPreviewSource()

        fileActions.releaseDialogs()
        notificationCenter.endSession()
        windowManager.releasePictureResources(root)
    }

    function enterFullScreen() {
        setFullScreenState(true)
    }

    function exitFullScreenToImage() {
        if (!root.visible)
            return

        if (!hasImage()) {
            setFullScreenState(false)
            return
        }

        promoteFullRes()
        setFullScreenState(false)
    }

    function toggleFullScreen() {
        if (!root.visible)
            return

        setFullScreenState(!root.fullScreenMode)
    }

    function prepareForImageOpen() {
        if (!root.visible) {
            pendingImageReveal = true
            root.fullScreenMode = viewerPreferences.startInFullscreen
            return
        }

        setFullScreenState(viewerPreferences.startInFullscreen)
    }

    function revealLoadedImage() {
        // Keep animation active throughout the hidden-to-visible handoff.
        // Clearing pendingImageReveal first briefly deactivates its controller
        // from inside Image.onStatusChanged, resetting the source binding and
        // starting a second native decode of the same frame.
        if (root.gnomeWayland) {
            if (!root.visible && root.fullScreenMode && !root.showGnomeTopBar)
                windowedZoom.prepareFloatingSize()
            // Apply the current preference before Wayland recreates the role
            // with the previous native state of a hidden background viewer.
            nativeWindowOps.showWindow(root, root.fullScreenMode, root.showGnomeTopBar)
        } else {
            root.visible = true
        }
        pendingImageReveal = false
        syncWindowVisibility()
        root.raise()
        root.requestActivate()
    }

    // Opening, loading and browsing are the coordinator's. These names stay here for the
    // view, shortcuts, the save coordinator, tests, diagnostics and C++.
    function loadImageUrl(u, replaceCurrent) { imageLoading.loadImageUrl(u, replaceCurrent) }
    function browseImage(direction) { imageLoading.browseImage(direction) }
    function promoteFullRes() { imageLoading.promoteFullRes() }
    function refreshEditedPreviewSource() { imageLoading.refreshEditedPreviewSource() }
    function finishSavedImage(sourceUrl, destinationUrl) {
        imageLoading.finishSavedImage(sourceUrl, destinationUrl)
    }

    // The view's part of opening another picture.
    function resetViewForOpen(preserveVisibleView, previousImageReady) {
        if (!preserveVisibleView) {
            fitMode = true
            fitPadding = openFitPadding
            panX = 0
            panY = 0
        }
        lastReadyImageWidth = 0
        lastReadyImageHeight = 0

        cancelZoomAnimations()
        windowedZoom.invalidateState()
        fullscreenStateValid = false
        fullscreenSavedFitMode = true
        fullscreenSavedFitPadding = openFitPadding

        clearEditorSessionState(true, previousImageReady)
        imageLoading.stopEditedPreview()
        editorLayoutAnimation.stop()
        editPanelOpen = false
        editorWorkspaceInset = 0.0
        editorSaveStatus = ""
    }

    // RAW dimensions arrive after the first frame; fit the view to them.
    function refitForImageSize() {
        if (fitMode) {
            if (fullScreenMode)
                applyFit(fitPadding)
            else
                windowedZoom.applyOpenScale(false)
        }
    }

    // A decoded picture is ready: show it with its own geometry.
    function fitReadyImage(shouldReveal) {
        if (pendingNavigationFit) {
            pendingNavigationFit = false
            fitMode = true
            fitPadding = openFitPadding
            panX = 0
            panY = 0
        }
        displayedNaturalImageSize = naturalImageSize
        displayedFileName = currentFileName
        displayedQuarterTurns = effectiveEditorQuarterTurns()
        displayedCropX = effectiveEditorCropX()
        displayedCropY = effectiveEditorCropY()
        displayedCropWidth = effectiveEditorCropWidth()
        displayedCropHeight = effectiveEditorCropHeight()

        const readyWidth = imageWidth()
        const readyHeight = imageHeight()
        const geometryChanged = Math.abs(readyWidth - lastReadyImageWidth) > 0.5
            || Math.abs(readyHeight - lastReadyImageHeight) > 0.5
        lastReadyImageWidth = readyWidth
        lastReadyImageHeight = readyHeight

        if (fitMode) {
            if (fullScreenMode) {
                if (geometryChanged && !editorLayoutAnimation.running)
                    applyFit(fitPadding)
            } else if (geometryChanged || shouldReveal) {
                windowedZoom.applyOpenScale(shouldReveal)
            }
        } else if (!fullScreenMode && geometryChanged) {
            windowedZoom.applyState()
        }
    }

    function presentReadyImage(shouldReveal) {
        if (fullScreenMode)
            fullscreenRecoveryTimer.restart()

        if (shouldReveal)
            revealLoadedImage()
    }

    onFullScreenModeChanged: imageLoading.followFullScreenMode()

    function moveImage(dx, dy) {
        if (!root.fullScreenMode || !hasImage())
            return
        cancelZoomAnimations()
        fitMode = false
        panX += dx
        panY += dy
        panX = contentAreaLeft() + ViewerMath.freeImagePosition(
            imageX() - contentAreaLeft(), imageWidth() * currentScale,
            contentAreaWidth(), fullscreenRecoveryGrip) - centeredX()
        panY = contentAreaTop() + ViewerMath.freeImagePosition(
            imageY() - contentAreaTop(), imageHeight() * currentScale,
            contentAreaHeight(), fullscreenRecoveryGrip) - centeredY()
    }

    function fitToWindow() {
        if (!hasImage())
            return

        promoteFullRes()

        if (fullScreenMode) {
            fullscreenStateValid = false
            applyFit(1.0)
            return
        }

        windowedZoom.applyOpenScale(false)
    }

    function actualSize() {
        if (!hasImage())
            return

        promoteFullRes()
        cancelZoomAnimations()
        fitMode = false
        panX = 0
        panY = 0

        if (fullScreenMode) {
            currentScale = 1.0
            fullscreenTargetScale = currentScale
            clampPanToViewport()
            return
        }

        windowedZoom.ensureState()
        windowedZoom.setScaleImmediately(1.0)
    }

    function zoomToScale(requestedScale, px, py) {
        if (!hasImage())
            return

        if (!rawPreviewFirst || requestedScale > currentScale)
            promoteFullRes()
        fitMode = false

        if (!fullScreenMode) {
            windowedZoom.zoomToScale(requestedScale, px, py)
            return
        }

        // A tick that changes nothing, such as one past the largest scale, must
        // not cut short the zoom that is under way.
        const newScale = clamp(requestedScale, minScale, maxScale)
        if (Math.abs(newScale - fullscreenTargetScale) < 0.0001)
            return

        fullscreenZoomAnimation.stop()
        fullscreenZoomAnchorActive = false

        const oldScale = currentScale
        const oldImageX = imageX()
        const oldImageY = imageY()

        zoomAnchorViewportX = px
        zoomAnchorViewportY = py
        zoomAnchorImageX = clamp((px - oldImageX) / oldScale, 0, imageWidth())
        zoomAnchorImageY = clamp((py - oldImageY) / oldScale, 0, imageHeight())
        fullscreenTargetScale = newScale
        fullscreenZoomAnchorActive = true

        fullscreenZoomAnimation.from = oldScale
        fullscreenZoomAnimation.to = fullscreenTargetScale
        fullscreenZoomAnimation.start()
    }

    function zoomByFactor(factor, px, py) {
        const baseScale = root.fullScreenMode
            ? fullscreenTargetScale
            : (windowedZoom.stateValid ? windowedZoom.targetScale : currentScale)

        zoomToScale(baseScale * factor, px, py)
    }

    function zoomFromKeyboard(factor) {
        if (!root.fullScreenMode && windowedZoom.gestureActive) {
            const imageRect = windowedZoom.gestureImageGeometry
            zoomByFactor(factor,
                imageRect.x + imageRect.width * 0.5 - gestureWindow.x,
                imageRect.y + imageRect.height * 0.5 - gestureWindow.y)
            return
        }
        zoomByFactor(factor, imageViewport.width * 0.5, imageViewport.height * 0.5)
    }

    readonly property bool modalInteractionVisible: fileDialogVisible || shortcutsVisible
    // Where clicks go while GNOME has not said where the mouse is (RestingPointer): the middle of
    // the photo, but never onto a question, a panel or the crop frame.
    readonly property var restingPointerTarget: !modalInteractionVisible
        && !imageViewport.interactionBlocked && imageViewport.imageStatus === Image.Ready
        ? Qt.point((imageViewport.visibleImageLeft + imageViewport.visibleImageRight) / 2,
                   (imageViewport.visibleImageTop + imageViewport.visibleImageBottom) / 2) : undefined
    function openKeyboardShortcuts() { keyboardShortcuts.openKeyboardShortcuts() }
    function dismissKeyboardShortcuts(restoreFocus) { keyboardShortcuts.dismissKeyboardShortcuts(restoreFocus) }
    function openFileDialog() { fileActions.openFileDialog() }
    function openSaveAsDialog(exporting = false) { fileActions.openSaveAsDialog(exporting) }
    function openFrameSaveAsDialog() { fileActions.openFrameSaveAsDialog() }
    function saveCurrentImage() { fileActions.saveCurrentImage() }
    function requestImageOverwrite() { fileActions.requestImageOverwrite() }
    function saveEditedImage(destinationUrl) { fileActions.saveEditedImage(destinationUrl) }
    function saveCurrentMotionFrame(destinationUrl) { fileActions.saveCurrentMotionFrame(destinationUrl) }
    function acceptFrameDestination(destinationUrl) { fileActions.acceptFrameDestination(destinationUrl) }
    function suggestedSaveAsUrl() { return fileActions.suggestedSaveAsUrl() }
    function exportPreventsClose() { return fileActions.exportPreventsClose() }
    function failedDraftPreventsClose() { return fileActions.failedDraftPreventsClose() }
    function dismissCloseExportFeedback() { fileActions.dismissCloseExportFeedback() }

    function scheduleOpenActionFocus() {
        openActionFocusTimer.restart()
    }

    function editorEditValues() {
        return editorSession.editValues()
    }

    function editorExportValues() {
        return editorSession.exportValues()
    }

    function hideToBackground() {
        if (exportPreventsClose() || failedDraftPreventsClose())
            return
        if (backgroundModeManager.enabled && persistentShell) {
            clearImageState()
            root.visible = false
            return
        }

        root.close()
    }

    function quitApp() {
        if (exportPreventsClose() || failedDraftPreventsClose())
            return
        finishPendingEditorInput(true)
        windowManager.quitApplication()
    }

    function stopOptionalWorkForLifecycle() {
        imageLoading.stopPendingWork()
        cropSizeEstimateTimer.stop()
        photoAssetProbe.cancel()
        stopMotionPhotoPlaybackForLifecycle()
    }

    ViewerLoadCoordinator {
        id: imageLoading
        viewer: root
        notifications: notificationCenter
        viewport: imageViewport
        settingsMenu: fullscreenSideMenu
        fullResDelayMs: root.fullResUpgradeDelayMs
    }

    ViewerSaveCoordinator {
        id: fileActions
        viewer: root
        notifications: notificationCenter
        sidePanel: editorSidePanel
        settingsMenu: fullscreenSideMenu
        viewport: imageViewport
        statusWindow: exportCloseWindow
    }

    ExportStatusWindow {
        id: exportCloseWindow
        hostWindow: root
        saveParticipated: fileActions.closeSaveParticipated
        savePending: fileActions.closeSavePending
        motionPending: fileActions.closeMotionPending
        animationPending: fileActions.closeAnimationPending
        savingFrame: fileActions.ownedSaveKind === "frame"
        results: fileActions.closeExportResults
        onDismissRequested: fileActions.dismissCloseExportFeedback()
        onCancelRequested: fileActions.cancelAllOwnedWork()
    }

    EditorSession {
        id: editorSession
        onEditsChanged: root.scheduleEditedPreviewRefresh()
    }

    WindowedZoomController {
        id: windowedZoom

        hostWindow: root
        nativeOps: root.nativeWindowOps
        gestureSurface: gestureWindow
    }

    TouchpadController {
        id: touchpad
        viewer: root
        viewport: imageViewport
        zoomController: windowedZoom
    }

    // On X11, this surface paints behind the exact image-size
    // resting window at zero opacity. During a wheel burst it becomes the
    // fixed-size renderer; its visual pixels remain limited to the image.
    Window {
        id: gestureWindow
        flags: Qt.Window | Qt.FramelessWindowHint
            | Qt.X11BypassWindowManagerHint | Qt.WindowDoesNotAcceptFocus
        color: "transparent"
        opacity: 0.0
        visible: root.nativeWindowOps.gestureWindowSupported()
            && root.visible && !root.fullScreenMode && root.hasImage()
        readonly property rect screenBounds: {
            const revision = root.screenRevision
            const bounds = windowedZoom.gestureActive
                ? windowedZoom.gestureScreenGeometry
                : root.nativeWindowOps.currentScreenGeometry(root)
            return Qt.rect(bounds.x, bounds.y, bounds.width, bounds.height)
        }
        x: screenBounds.x
        y: screenBounds.y
        width: screenBounds.width
        height: screenBounds.height
        // A separate full 100 MP texture can take seconds to upload and
        // becomes temporarily stale when the resting window promotes from
        // preview to full detail. This bounded request has enough pixels for
        // every floating size on this screen and stays ready through promotion.
        readonly property int sourceExtent: Math.min(8192, Math.ceil(
            Math.max(width, height) * windowedZoom.maximumScreenFraction
            * root.effectiveDpr()))
        readonly property bool useBoundedSource: !root.currentImageAnimated
            && (root.naturalImageSize.width > sourceExtent
                || root.naturalImageSize.height > sourceExtent)
        readonly property string presentationSource: !visible ? ""
            : useBoundedSource
                ? imageViewport.requestKeyForStage(
                    "preview", "", sourceExtent, sourceExtent)
                : imageViewport.activeRequestKey
        readonly property size presentationSourceSize: useBoundedSource
            ? Qt.size(sourceExtent, sourceExtent)
            : imageViewport.activeRequestSize
        readonly property bool readyForHandoff: visible
            && Math.abs(x - screenBounds.x) < 1
            && Math.abs(y - screenBounds.y) < 1
            && width === screenBounds.width
            && height === screenBounds.height
            && gestureViewport.imageStatus === Image.Ready
            && (root.currentImageAnimated
                ? gestureViewport.animatedFrameReady
                : presentationSource.length > 0
                    && root.nativeWindowOps.sameImageSource(
                        gestureViewport.activeRequestKey, presentationSource))
        onReadyForHandoffChanged: root.nativeWindowOps.traceZoom(
            "gesture-ready-" + readyForHandoff, windowedZoom.scale)

        Component.onCompleted: {
            if (root.nativeWindowOps.gestureWindowSupported())
                root.nativeWindowOps.setWindowInputRectangle(gestureWindow, 0, 0, 0, 0)
        }
        onVisibleChanged: {
            root.nativeWindowOps.traceZoom("gesture-visible-" + visible,
                                           windowedZoom.scale)
            if (visible) {
                root.nativeWindowOps.setWindowInputRectangle(gestureWindow, 0, 0, 0, 0)
                root.nativeWindowOps.setWindowPosition(
                    gestureWindow, screenBounds.x, screenBounds.y)
                root.raise()
            }
        }
        onXChanged: root.nativeWindowOps.traceZoom("gesture-x-" + x,
                                                   windowedZoom.scale)
        onYChanged: root.nativeWindowOps.traceZoom("gesture-y-" + y,
                                                   windowedZoom.scale)
        onOpacityChanged: root.nativeWindowOps.traceZoom("gesture-opacity-" + opacity,
                                                         windowedZoom.scale)
        onFrameSwapped: {
            if (!windowedZoom.gestureActive)
                return
            const imageRect = windowedZoom.gestureImageGeometry
            root.nativeWindowOps.setWindowInputRectangle(
                gestureWindow,
                imageRect.x - gestureWindow.x,
                imageRect.y - gestureWindow.y,
                imageRect.width,
                imageRect.height)
        }

        ImageViewport {
            id: gestureViewport
            anchors.fill: parent
            onImageStatusChanged: root.nativeWindowOps.traceZoom(
                "gesture-image-status-" + imageStatus, windowedZoom.scale)
            presentationOnly: true
            fullScreenMode: true
            fullscreenBackdropOpacity: 0.0
            transparencyCheckerboardEnabled: root.windowedTransparencyCheckerboardEnabled
            transparencyCheckerboardOpacity: root.windowedTransparencyOpacity
            windowedTransparencyCheckerboardEnabled: root.windowedTransparencyCheckerboardEnabled
            windowedTransparencyOpacity: root.windowedTransparencyOpacity
            hasImage: gestureWindow.visible && root.hasImage()
            imageX: windowedZoom.gestureImageGeometry.x - gestureWindow.x
            imageY: windowedZoom.gestureImageGeometry.y - gestureWindow.y
            imageWidth: root.imageWidth()
            imageHeight: root.imageHeight()
            currentScale: windowedZoom.scale
            rasterPixelZoomEnabled: root.rasterPixelZoomEnabled
            providerSource: gestureWindow.visible ? root.renderedProviderSource : ""
            sourceOverride: gestureWindow.presentationSource
            sourceOverrideSize: gestureWindow.presentationSourceSize
            previewPhase: false
            rawFastPhase: false
            rawPreviewFirst: false
            parallelFullResolutionEnabled: false
            previewSourceWidth: root.previewSourceWidth()
            previewSourceHeight: root.previewSourceHeight()
            animatedSource: root.residentImageUrl
            animationController: root.animationController
            motionPhotoSession: gestureWindow.visible ? root.motionPhotoSession : null
            animatedPlaybackActive: gestureWindow.visible && root.animatedPlaybackActive
            floatingPlaybackEnabled: false
            playbackInteractionEnabled: false
            animationSpeed: root.viewerPreferences.animationSpeed
            smoothScalingEnabled: root.smoothImageScalingEnabled
            mipmapScalingEnabled: root.mipmapImageScalingEnabled
            pixelAlignedRenderingEnabled: root.pixelAlignedRenderingEnabled
            devicePixelRatio: root.effectiveDpr()
            fullScreenWheelSensitivity: root.windowedWheelSensitivity
            windowedWheelSensitivity: root.windowedWheelSensitivity
            maxWheelDeltaPerEvent: root.maxWheelDeltaPerEvent
            touchpadScrollZooms: root.viewerPreferences.touchpadScrollZooms
            interactionBlocked: false
            function acceptsDroppedUrl(url: url): bool { return root.formatSupport.canOpen(url) }
            onZoomRequested: function(factor, px, py) {
                root.zoomByFactor(factor, px, py)
            }
        }

        OverlayControls {
            anchors.fill: parent
            z: 200
            appVisible: gestureWindow.visible
            fullScreenMode: false
            hasImage: root.hasImage()
            windowedCloseButtonX: windowedZoom.gestureImageGeometry.x
                - gestureWindow.x + windowedZoom.gestureImageGeometry.width - 44
            windowedCloseButtonY: windowedZoom.gestureImageGeometry.y
                - gestureWindow.y + 8
            onCloseRequested: root.hideToBackground()
        }
    }

    WindowedMoveController {
        id: windowedMove

        hostWindow: root
        nativeOps: root.nativeWindowOps
        zoomController: windowedZoom
    }

    Component.onCompleted: {
        windowedZoom.initialize()
        root.fullScreenMode = viewerPreferences.startInFullscreen

        if (FileUrls.isLocal(windowSession.initialImageUrl)) {
            root.pendingImageReveal = true
            loadImageUrl(windowSession.initialImageUrl)
            return
        }

        if (windowSession.startHidden) {
            root.visible = false
            return
        }

        root.visible = true
        root.syncWindowVisibility()

        if (!root.fullScreenMode)
            windowedZoom.restore()
    }

    onClosing: function(close) {
        if (exportPreventsClose() || failedDraftPreventsClose()) {
            close.accepted = false
            return
        }
        dismissKeyboardShortcuts(false)
        clearImageState()
        if (backgroundModeManager.enabled && persistentShell) {
            close.accepted = false
            root.visible = false
            return
        }

        close.accepted = true

        Qt.callLater(function() {
            if (root)
                windowManager.destroyWindow(root)
        })
    }

    Connections {
        target: root.formatSupport
        function onDirectoryIndexReady() {
            imageLoading.followDirectoryIndex()
        }
    }

    Connections {
        target: root.backgroundModeManager

        function onErrorOccurred(message) {
            notificationCenter.finish("background", "error", qsTr("Background process error"), message)
        }
    }

    Connections {
        target: root.viewerPreferences

        function onErrorOccurred(message) {
            notificationCenter.finish("settings", "error", qsTr("Settings could not be saved"), message)
        }

        function onMaximumImageMegapixelsChanged() {
            imageLoading.followMemoryLimit()
        }
    }

    Connections {
        target: root.windowSession

        function onOpenRequested(url) {
            root.loadImageUrl(url)
        }
    }

    Connections {
        target: root.imageSaveService

        function onSizeEstimateReady(sourceUrl, requestId, byteCount, errorMessage, requestOwner) {
            if (requestOwner !== root) return
            if (root.editorSourceChanged) return
            if (requestId === -root.exportEstimateRevision - 1
                    && String(sourceUrl) === String(root.residentImageUrl)
                    && root.editPanelOpen && editorSidePanel.activeTool === "export") {
                root.exportEstimateText = byteCount > 0 ? "~" + root.formatFileSize(byteCount) : qsTr("Size unavailable")
                if (root.exportEstimateError.length > 0 && root.editorSaveStatus === root.exportEstimateError)
                    root.editorSaveStatus = ""
                root.exportEstimateError = byteCount < 0 ? errorMessage : ""
                if (byteCount < 0) root.editorSaveStatus = root.exportEstimateError
                return
            }
            if (!root.editorCropMode
                    || requestId !== root.cropEstimateRevision
                    || sourceUrl.toString() !== root.residentImageUrl.toString())
                return
            root.cropEstimateText = byteCount > 0
                ? root.formatFileSize(byteCount) : qsTr("size unavailable")
        }
    }

    onXChanged: {
        screenRevision += 1
        if (!root.fullScreenMode) {
            if (windowedMove.active)
                windowedMove.update()
            else
                rememberCurrentWindowedGeometry()
        }
    }

    onYChanged: {
        screenRevision += 1
        if (!root.fullScreenMode) {
            if (windowedMove.active)
                windowedMove.update()
            else
                rememberCurrentWindowedGeometry()
        }
    }

    onWidthChanged: {
        if (!root.fullScreenMode) {
            rememberCurrentWindowedGeometry()
        }

        if (hasImage() && root.fullScreenMode) {
            if (root.editPanelOpen)
                root.editorWorkspaceInset = root.targetEditorWorkspaceInset(true)

            if (fitMode) {
                currentScale = fitScaleFor(fitPadding)
                fullscreenTargetScale = currentScale
                panX = 0
                panY = 0
            } else {
                fullscreenRecoveryTimer.restart()
            }
        }
    }

    onHeightChanged: {
        if (!root.fullScreenMode) {
            rememberCurrentWindowedGeometry()
        }

        if (hasImage() && root.fullScreenMode) {
            if (fitMode) {
                currentScale = fitScaleFor(fitPadding)
                fullscreenTargetScale = currentScale
                panX = 0
                panY = 0
            } else {
                fullscreenRecoveryTimer.restart()
            }
        }
    }

    onScreenChanged: {
        screenRevision += 1
        if (windowedZoom.gestureActive)
            windowedZoom.cancelAnimation()
        if (root.fullScreenMode)
            fullscreenRecoveryTimer.restart()
    }

    Connections {
        target: root.nativeWindowOps
        ignoreUnknownSignals: true
        function onTouchpadPinched(window, position, factor, started) {
            touchpad.pinch(window, position, factor, started)
        }
        function onScreensChanged() {
            root.screenRevision += 1
            if (windowedZoom.gestureActive)
                windowedZoom.cancelAnimation()
            if (root.fullScreenMode)
                fullscreenRecoveryTimer.restart()
        }
    }

    onCurrentScaleChanged: {
        if (!root.fullScreenMode || !root.fullscreenZoomAnchorActive)
            return

        const newTopLeftX = root.zoomAnchorViewportX - root.zoomAnchorImageX * root.currentScale
        const newTopLeftY = root.zoomAnchorViewportY - root.zoomAnchorImageY * root.currentScale
        root.panX = newTopLeftX - root.centeredX(root.currentScale)
        root.panY = newTopLeftY - root.centeredY(root.currentScale)
    }

    onVisibleChanged: {
        if (root.visible) {
            notificationCenter.startSession()
            visibilitySyncTimer.restart()
            if (!root.hasAssignedImage())
                root.scheduleOpenActionFocus()
        } else {
            root.compositorMaximized = false
            dismissKeyboardShortcuts(false)
            stopMotionPhotoPlaybackForLifecycle()
            resourceReleaseTimer.restart()
            memoryTrimTimer.restart()
        }
    }

    // An initial rejected file can reveal the window during component setup,
    // before the desktop activates its native surface. Restore the empty/retry
    // action after activation as well as after ordinary bare-launch visibility.
    onActiveChanged: {
        if (root.active)
            root.scheduleOpenActionFocus()
    }

    Item {
        id: viewerScene
        objectName: "viewerScene"
        anchors.fill: parent
        enabled: !root.shortcutsVisible
        Accessible.ignored: root.shortcutsVisible

        ImageViewport {
            id: imageViewport
            objectName: "imageViewport"
            anchors.fill: parent
            onImageStatusChanged: root.nativeWindowOps.traceZoom(
                "exact-image-status-" + imageStatus, windowedZoom.scale)
            // The fit is computed from this item's size. A window that already
            // has its final size when it is first shown (nested KWin) sizes
            // the viewport after the photo is ready, without a window resize.
            onWidthChanged: root.refitToViewport()
            onHeightChanged: root.refitToViewport()

            fullScreenMode: root.fullScreenMode
            viewFitted: root.fitMode
            fullscreenBackdropOpacity: root.fullscreenBackdropOpacity
            transparencyCheckerboardEnabled: root.transparencyCheckerboardEnabled
            transparencyCheckerboardOpacity: root.transparencyCheckerboardOpacity
            windowedTransparencyCheckerboardEnabled: root.windowedTransparencyCheckerboardEnabled
            windowedTransparencyOpacity: root.windowedTransparencyOpacity
            hasImage: root.hasImage()
            imageAccessibleName: root.displayedFileName || root.currentFileName

            imageX: root.imageX()
            imageY: root.imageY()
            imageWidth: root.imageWidth()
            imageHeight: root.imageHeight()
            currentScale: root.currentScale
            windowedInspectionMode: !root.fullScreenMode && windowedZoom.inspectionMode
            windowMoveStartsOnDrag: root.nativeWindowOps.nativeWayland === true
            rasterPixelZoomEnabled: root.rasterPixelZoomEnabled

            providerSource: root.renderedProviderSource
            previewPhase: root.previewPhase
            fullBaseHandoffEnabled: root.fullResolutionRenderingEnabled
                && !root.imageLimitedToPreview && !root.currentImageAnimated
                && !root.browseBurstActive && !root.browseAwaitingFrame
            fullDetailFollows: root.keepsDecodedRaster && root.fullResolutionRenderingEnabled
                && !root.imageLimitedToPreview && !root.currentImageAnimated
            promotionScheduled: imageLoading.promotionScheduled
            rawFastPhase: root.rawFastPhase
            rawPreviewFirst: root.rawPreviewFirst
            parallelFullResolutionEnabled: root.previewPhase && !root.browseBurstActive
                && !root.browseAwaitingFrame
                && !root.imageLimitedToPreview
                && !root.currentImageAnimated
                && root.fullResolutionRenderingEnabled
                && ImageRequestPolicy.parallelOpeningWorthwhile(root)
            previewFirstPreloadEnabled: !root.browseBurstActive && !root.browseAwaitingFrame
                && !root.imageLimitedToPreview && !root.currentImageAnimated
                && root.fullResolutionRenderingEnabled
                && FileUrls.previewFirstFullResolution(root.residentImageUrl,
                    root.naturalImageSize.width * root.naturalImageSize.height, root.reusableWebpBase)
            previewSourceWidth: root.browseAwaitingFrame || root.browseBurstActive
                ? root.burstPreviewSize().width : root.previewSourceWidth()
            previewSourceHeight: root.browseAwaitingFrame || root.browseBurstActive
                ? root.burstPreviewSize().height : root.previewSourceHeight()
            rapidBrowseMode: root.browseAwaitingFrame || root.browseBurstActive
            previewStays: (!root.fullResolutionRenderingEnabled || root.imageLimitedToPreview)
                && !root.currentImageAnimated
            animatedSource: root.residentImageUrl
            animationController: root.animationController
            motionPhotoSession: root.motionPhotoSession
            animatedPlaybackActive: root.animatedPlaybackActive
            floatingPlaybackEnabled: !root.currentImageAnimated
                && root.motionPhotoSession !== null && root.motionPhotoSession.available
                && !root.editPanelOpen && !root.editorHasAdjustments
            playbackInteractionEnabled: root.playbackInteractionEnabled
            onPlaybackToggleRequested: {
                if (root.motionPhotoSession)
                    root.motionPhotoSession.togglePlayback()
            }
            animationSpeed: root.viewerPreferences.animationSpeed
            smoothScalingEnabled: root.smoothImageScalingEnabled
            mipmapScalingEnabled: root.mipmapImageScalingEnabled
            pixelAlignedRenderingEnabled: root.pixelAlignedRenderingEnabled
            devicePixelRatio: root.effectiveDpr()

            fullScreenWheelSensitivity: root.fullScreenWheelSensitivity
            windowedWheelSensitivity: root.windowedWheelSensitivity
            maxWheelDeltaPerEvent: root.maxWheelDeltaPerEvent
            touchpadScrollZooms: root.viewerPreferences.touchpadScrollZooms
            interactionBlocked: root.editorCropMode
                || editorSidePanel.pointerInsidePanel
                || fullscreenSideMenu.pointerInsidePanel

            function acceptsDroppedUrl(url: url): bool {
                return root.formatSupport.canOpen(url)
            }

            onPanRequested: function(dx, dy) {
                if (root.fullScreenMode) {
                    root.panX += dx
                    root.panY += dy
                } else if (windowedZoom.inspectionMode) {
                    windowedZoom.panBy(dx, dy)
                }
            }

            onPixelSampleRequested: function(viewportX, viewportY, pixelX, pixelY) {
                const sample = root.windowManager.sampleDisplayedPixel(root, viewportX, viewportY)
                imageViewport.sampledPixelColor = sample && sample.red !== undefined
                    ? sample : null
                imageViewport.sampledPixelX = pixelX
                imageViewport.sampledPixelY = pixelY
            }

            onDisableFitModeRequested: {
                root.cancelZoomAnimations()
                root.fitMode = false
            }

            onCancelZoomAnimationRequested: root.cancelZoomAnimations()

            onWindowMoveStarted: windowedMove.begin()
            onWindowMoveUpdated: windowedMove.update()
            onWindowMoveFinished: windowedMove.finish()

            onClampPanRequested: {
                root.clampPanToViewport()
            }

            onPromoteFullResRequested: {
                root.promoteFullRes()
            }

            onImageRequestFailed: imageLoading.handleImageRequestFailed()

            onZoomRequested: function(factor, px, py) {
                root.zoomByFactor(factor, px, py)
            }

            onScrollRequested: function(dx, dy) { touchpad.scroll(dx, dy) }

            onOpenDialogRequested: root.openFileDialog()

            onExitFullscreenToImageRequested: {
                root.exitFullScreenToImage()
            }

            onEnterFullscreenRequested: {
                root.enterFullScreen()
            }

            onOpenUrlRequested: function(url) {
                root.loadImageUrl(url)
            }

            onImageReady: imageLoading.handleImageReady()
        }

        CropOverlay {
            id: cropOverlay
            anchors.fill: parent
            z: 1050

            active: root.fullScreenMode && root.editPanelOpen
                && root.editorCropMode && root.hasImage()
            imageX: root.imageX()
            imageY: root.imageY()
            imageWidth: root.imageWidth() * root.currentScale
            imageHeight: root.imageHeight() * root.currentScale
            cropX: root.draftCropX
            cropY: root.draftCropY
            cropWidth: root.draftCropWidth
            cropHeight: root.draftCropHeight
            aspectRatio: root.cropAspectRatio
            outputWidth: root.draftCropOutputWidth()
            outputHeight: root.draftCropOutputHeight()
            estimatedFileSize: root.draftCropEstimatedFileSize()
            shieldOpacity: root.cropShieldOpacity

            onCropRequested: function(x, y, width, height) {
                root.updateDraftCrop(x, y, width, height)
            }
        }

        InfoOverlays {
            objectName: "infoOverlays"
            anchors.fill: parent
            z: 150

            fullScreenMode: root.fullScreenMode
            infoOverlayEnabled: root.infoOverlayEnabled
            editorPanelVisible: root.fullScreenMode && editorSidePanel.panelVisible
            smoothMotionEnabled: root.smoothMenuMotionEnabled
            compareOriginal: root.compareOriginal
            imageReady: root.hasImage()
            limitedToPreview: root.imageLimitedToPreview

            currentFileName: root.displayedFileName
            imageWidth: root.imageWidth()
            imageHeight: root.imageHeight()
            currentScale: root.currentScale
        }

        Loader {
            id: temporalControlsLoader
            objectName: "temporalControlsLoader"
            anchors.horizontalCenter: parent.horizontalCenter
            anchors.bottom: parent.bottom
            anchors.bottomMargin: root.fullScreenMode && root.infoOverlayEnabled ? 92 : 18
            width: Math.min(540, Math.max(280, parent.width - 48))
            height: active ? 58 : 0
            z: 210

            // Keep the ordinary still-image path allocation-free for temporal UI.
            // The tray is instantiated only for a live animated-image controller or
            // a validated Motion Photo session. Merely probing motion metadata does
            // not load Qt Multimedia; first playback intent remains the lazy boundary.
            active: root.fullScreenMode && root.editorSourceAvailable && root.hasImage()
                && !root.editPanelOpen
                && !root.editorHasAdjustments
                && ((root.currentImageAnimated && root.animationController !== null)
                    || (root.motionPhotoSession && root.motionPhotoSession.available))
            visible: active

            onActiveChanged: {
                if (!active) {
                    source = ""
                    return
                }
                setSource(Qt.resolvedUrl("ViewerTemporalControls.qml"), {
                    motionSession: Qt.binding(function() { return root.motionPhotoSession }),
                    frameSaveCoordinator: Qt.binding(function() {
                        return root.motionPhotoFrameSaveCoordinator
                    }),
                    motionExportService: Qt.binding(function() {
                        return root.motionPhotoExportService
                    }),
                    animationExportService: Qt.binding(function() {
                        return root.animationExportService
                    }),
                    animationController: Qt.binding(function() { return root.animationController }),
                    imageAnimated: Qt.binding(function() { return root.currentImageAnimated }),
                    windowManager: root.windowManager,
                    viewerRoot: root,
                    interactionEnabled: Qt.binding(function() {
                        return root.playbackInteractionEnabled
                    })
                })
            }
        }

        Connections {
            target: temporalControlsLoader.item
            enabled: temporalControlsLoader.item !== null

            function onSaveFrameAsRequested() {
                root.openFrameSaveAsDialog()
            }

            function onExportMotionAsRequested() {
                const service = root.windowManager.ensureMotionPhotoExportService(root)
                if (!service)
                    return
                root.motionPhotoExportService = service
                fileActions.requestTemporalExport("motion")
            }

            function onExportAnimationAsRequested() {
                const service = root.windowManager.ensureAnimationExportService(root)
                if (!service)
                    return
                root.animationExportService = service
                fileActions.requestTemporalExport("animation")
            }
        }

        // Qt 6.4's fallback ignores the window modality requested by FileDialog.
        // The picker lives in Qt's overlay above this shield; background actions
        // must not close a photo or change edits while its destination is pending.
        MouseArea {
            anchors.fill: parent
            z: 100000
            visible: root.fileDialogVisible
            acceptedButtons: Qt.AllButtons
            hoverEnabled: true
            onWheel: function(event) { event.accepted = true }
        }

        OverlayControls {
            anchors.fill: parent
            z: 200

            appVisible: root.visible
            fullScreenMode: root.fullScreenMode
            hasImage: root.hasImage()
            windowedCloseButtonX: root.windowedCloseButtonX(36)
            windowedCloseButtonY: root.windowedCloseButtonY(36)
            cornerControlSize: root.cornerControlSize
            cornerControlMargin: root.cornerControlMargin

            onToggleFullScreenRequested: root.toggleFullScreen()
            onCloseRequested: root.hideToBackground()
        }

        NotificationCenter {
            id: notificationCenter
                objectName: "notificationCenter"
                anchors.fill: parent
                z: fullscreenSideMenu.panelVisible || editorSidePanel.panelVisible ? 900 : 1600
                appVisible: root.visible
                fullScreenMode: root.fullScreenMode
                readonly property var windowedFailureKeys: ["save", "save-draft", "motion-export",
                    "animation-export", "motion-playback"]
                // Outside fullscreen only failures a person must see appear.
                visible: appVisible && (fullScreenMode || (toastVisible && (toastOperationKey === "dialog"
                    || (toastCategory === "error"
                        && windowedFailureKeys.indexOf(toastOperationKey) >= 0))))
            cornerControlMargin: root.cornerControlMargin
            closeButtonSize: root.fullScreenMode ? root.cornerControlSize : 36
            onCancelRequested: function(key) {
                fileActions.cancelOperation(key)
                root.contentItem.forceActiveFocus(Qt.OtherFocusReason)
            }
        }

        FullscreenSideMenu {
            id: fullscreenSideMenu
            launcherBlocked: editorSidePanel.panelVisible
            anchors.fill: parent
            z: 1000
            fullscreen: root.fullScreenMode
            backgroundModeManager: root.backgroundModeManager
            appVersion: root.appInfo.version
            releaseDate: root.languageManager ? root.languageManager.releaseDate : root.appInfo.releaseDate
            languageManager: root.languageManager
            installedAsSnap: root.appInfo.installedAsSnap === true
            onKeyboardShortcutsRequested: root.openKeyboardShortcuts()
            onQuitRequested: root.quitApp()
            onExternalUrlRequested: function(targetUrl) {
                Qt.openUrlExternally(targetUrl)
            }
            onPanelOpenChanged: {
                if (panelOpen)
                    notificationCenter.historyOpen = false
                else if (!root.hasAssignedImage())
                    root.scheduleOpenActionFocus()
            }
            cornerControlSize: root.cornerControlSize
            cornerControlMargin: root.cornerControlMargin

            infoOverlayEnabled: root.infoOverlayEnabled
            smoothMotionEnabled: root.smoothMenuMotionEnabled
            startInFullscreenEnabled: root.viewerPreferences.startInFullscreen
            touchpadScrollZoomsEnabled: root.viewerPreferences.touchpadScrollZooms
            gnomeWayland: root.gnomeWayland
            showGnomeTopBar: root.showGnomeTopBar
            fullscreenOpacityEditable: root.fullscreenOpacityEditable
            fullscreenBackgroundOpacity: root.viewerPreferences.fullscreenBackgroundOpacity
            transparencyCheckerboardEnabled: root.viewerPreferences.transparencyCheckerboardEnabled
            transparencyCheckerboardOpacity: root.viewerPreferences.transparencyCheckerboardOpacity
            windowedTransparencyCheckerboardEnabled:
                root.viewerPreferences.windowedTransparencyCheckerboardEnabled
            windowedTransparencyOpacity: root.viewerPreferences.windowedTransparencyOpacity
            animatedImagePlaybackEnabled:
                root.viewerPreferences.animatedImagePlaybackEnabled
            animationSpeed: root.viewerPreferences.animationSpeed
            smoothImageScalingEnabled: root.viewerPreferences.smoothImageScalingEnabled
            mipmapImageScalingEnabled: root.viewerPreferences.mipmapImageScalingEnabled
            pixelAlignedRenderingEnabled:
                root.viewerPreferences.pixelAlignedRenderingEnabled
            fullResolutionRenderingEnabled:
                root.viewerPreferences.fullResolutionRenderingEnabled
            colorManagedRenderingEnabled:
                root.viewerPreferences.colorManagedRenderingEnabled
            maximumImageMemoryMiB:
                root.viewerPreferences.maximumImageMemoryMiB
            minimumImageMemoryMiB:
                root.viewerPreferences.minimumImageMemoryMiB
            maximumImageMemoryLimitMiB:
                root.viewerPreferences.maximumImageMemoryLimitMiB
            cropShieldOpacity: root.viewerPreferences.cropShieldOpacity

            onInfoOverlayChanged: function(enabled) {
                root.infoOverlayEnabled = enabled
            }

            onSmoothMotionChanged: function(enabled) {
                root.smoothMenuMotionEnabled = enabled
            }

            onStartInFullscreenChanged: function(enabled) {
                root.viewerPreferences.startInFullscreen = enabled
            }

            onTouchpadScrollZoomsChanged: function(enabled) {
                root.viewerPreferences.touchpadScrollZooms = enabled
            }

            onShowGnomeTopBarRequested: function(checked) {
                if (root.gnomeWayland)
                    root.viewerPreferences.showGnomeTopBar = checked
            }

            onFullscreenBackgroundOpacityRequested: function(value) {
                if (root.fullscreenOpacityEditable)
                    root.viewerPreferences.fullscreenBackgroundOpacity = value
            }

            onTransparencyCheckerboardChanged: function(enabled) {
                root.viewerPreferences.transparencyCheckerboardEnabled = enabled
            }

            onTransparencyCheckerboardOpacityRequested: function(value) {
                root.viewerPreferences.transparencyCheckerboardOpacity = value
            }

            onWindowedTransparencyCheckerboardChanged: function(enabled) {
                root.viewerPreferences.windowedTransparencyCheckerboardEnabled = enabled
            }

            onWindowedTransparencyOpacityRequested: function(value) {
                root.viewerPreferences.windowedTransparencyOpacity = value
            }

            onAnimatedImagePlaybackChanged: function(enabled) {
                root.viewerPreferences.animatedImagePlaybackEnabled = enabled
            }

            onAnimationSpeedRequested: function(value) {
                root.viewerPreferences.animationSpeed = value
            }

            onSmoothImageScalingChanged: function(enabled) {
                root.viewerPreferences.smoothImageScalingEnabled = enabled
            }

            onMipmapImageScalingChanged: function(enabled) {
                root.viewerPreferences.mipmapImageScalingEnabled = enabled
            }

            onPixelAlignedRenderingChanged: function(enabled) {
                root.viewerPreferences.pixelAlignedRenderingEnabled = enabled
            }

            onFullResolutionRenderingChanged: function(enabled) {
                root.viewerPreferences.fullResolutionRenderingEnabled = enabled
                if (enabled)
                    root.promoteFullRes()
            }

            onColorManagedRenderingChanged: function(enabled) {
                root.viewerPreferences.colorManagedRenderingEnabled = enabled
            }

            onMaximumImageMemoryMiBRequested: function(value) {
                root.viewerPreferences.maximumImageMemoryMiB = value
            }

            onCropShieldOpacityRequested: function(value) {
                root.viewerPreferences.cropShieldOpacity = value
            }
        }

        EditorSidePanel {
            id: editorSidePanel
            launcherBlocked: fullscreenSideMenu.panelVisible
            anchors.fill: parent
            z: 1100

            hasImage: root.fullScreenMode && root.editorSourceAvailable
            panelOpen: root.editPanelOpen
            imageSource: root.residentImageUrl || ""
            smoothMotionEnabled: root.smoothMenuMotionEnabled
            cornerControlSize: root.cornerControlSize
            cornerControlMargin: root.cornerControlMargin

            exposure: root.editorExposure
            contrast: root.editorContrast
            highlights: root.editorHighlights
            shadows: root.editorShadows
            saturation: root.editorSaturation
            vibrance: root.editorVibrance
            warmth: root.editorWarmth
            tint: root.editorTint
            blur: root.editorBlur
            sharpen: root.editorSharpen
            vignette: root.editorVignette

            flipHorizontal: root.editorFlipHorizontal
            flipVertical: root.editorFlipVertical
            rotationQuarterTurns: root.normalizedQuarterTurns(root.editorQuarterTurns)
            cropMode: root.editorCropMode
            cropAspectPreset: root.cropAspectPreset
            cropOutputWidth: root.draftCropOutputWidth()
            cropOutputHeight: root.draftCropOutputHeight()
            cropImageWidth: root.transformedNaturalWidth(root.editorQuarterTurns)
            cropImageHeight: root.transformedNaturalHeight(root.editorQuarterTurns)
            cropEstimatedFileSize: root.draftCropEstimatedFileSize()
            compareOriginal: root.compareOriginal
            hasAdjustments: root.editorHasAdjustments
            saveBusy: root.imageSaveService.busy
            sourceChanged: root.editorSourceChanged
            onHistoryRequested: function(redo) { if (redo) root.redoEditorChange(); else root.undoEditorChange() }
            saveStatus: root.editorSaveStatus
            exportFormat: root.editorExportFormat
            exportScale: root.editorExportScale
            exportQuality: root.editorExportQuality
            exportSettings: editorSession.exportSettings
            exportFormats: root.formatSupport.exportFormats || []
            exportSourceFormat: {
                const suffix = FileUrls.parts(root.residentImageUrl).suffix
                const key = suffix === "jpg" || suffix === "jfif" ? "jpeg" : suffix === "tif" ? "tiff" : suffix
                for (const item of (root.formatSupport.exportFormats || [])) if (item.key === key) return key
                return "png"
            }
            estimatedSize: root.exportEstimateText
            onExportSettingRequested: function(name, value) { editorSession.setExportSetting(name, value) }
            onExportRequested: root.openSaveAsDialog(true)
            unscaledOutputWidth: root.editedOutputWidth(1)
            unscaledOutputHeight: root.editedOutputHeight(1)
            outputWidth: root.editedOutputWidth(root.editorExportScale)
            outputHeight: root.editedOutputHeight(root.editorExportScale)

            onPanelOpenChangedByUser: function(open) {
                root.setEditPanelOpen(open)
            }

            onToolActivated: {
                root.refitEditorWorkspace()
                root.invalidateExportEstimate()
            }

            onExposureRequested: function(value) {
                editorSession.setAdjustment("exposure", value)
            }

            onContrastRequested: function(value) {
                editorSession.setAdjustment("contrast", value)
            }

            onHighlightsRequested: function(value) {
                editorSession.setAdjustment("highlights", value)
            }

            onShadowsRequested: function(value) {
                editorSession.setAdjustment("shadows", value)
            }

            onSaturationRequested: function(value) {
                editorSession.setAdjustment("saturation", value)
            }

            onVibranceRequested: function(value) {
                editorSession.setAdjustment("vibrance", value)
            }

            onWarmthRequested: function(value) {
                editorSession.setAdjustment("warmth", value)
            }

            onTintRequested: function(value) {
                editorSession.setAdjustment("tint", value)
            }

            onBlurRequested: function(value) {
                editorSession.setAdjustment("blur", value)
            }

            onSharpenRequested: function(value) {
                editorSession.setAdjustment("sharpen", value)
            }

            onVignetteRequested: function(value) {
                editorSession.setAdjustment("vignette", value)
            }

            onAdjustmentInteractionStarted: root.beginEditorInteraction()
            onAdjustmentInteractionFinished: root.finishEditorInteraction()

            onFlipHorizontalToggled: editorSession.toggleFlipHorizontal()
            onFlipVerticalToggled: editorSession.toggleFlipVertical()
            onRotateLeftRequested: editorSession.rotateLeft()
            onRotateRightRequested: editorSession.rotateRight()
            onRotationResetRequested: editorSession.resetRotation()

            onCompareOriginalPressed: {
                if (!root.compareOriginal) {
                    root.compareOriginal = true
                    root.scheduleEditedPreviewRefresh()
                }
            }

            onCompareOriginalReleased: {
                if (root.compareOriginal) {
                    root.compareOriginal = false
                    root.scheduleEditedPreviewRefresh()
                }
            }

            onResetRequested: {
                root.resetEditorAdjustments()
            }

            onCropStarted: root.beginCropMode()
            onCropCanceled: root.cancelCropMode()
            onCropApplied: root.applyDraftCrop()
            onCropPresetRequested: function(name) { root.applyCropPreset(name) }
            onCustomCropAspectRatioRequested: function(ratio) {
                root.applyCustomCropAspectRatio(ratio)
            }

            onExportFormatRequested: function(format) {
                root.finishPendingEditorInput(true)
                root.editorExportFormat = format
            }

            onExportScaleRequested: function(value) {
                root.editorExportScale = root.clamp(value, 0.01, 2.0)
            }

            onExportQualityRequested: function(value) {
                root.editorExportQuality = Math.round(root.clamp(value, 1, 100))
                editorSession.setExportSetting("quality", root.editorExportQuality)
            }

            onSaveRequested: root.saveCurrentImage()
            onSaveAsRequested: root.openSaveAsDialog()

            onPresetRequested: function(name) {
                root.applyEditorPreset(name)
            }
        }

    }

    ViewerShortcuts {
        id: keyboardShortcuts
        anchors.fill: parent
        // The reference sheet covers the whole window.
        z: 3000
        viewer: root
        notifications: notificationCenter
        sidePanel: editorSidePanel
        settingsMenu: fullscreenSideMenu
        cropBox: cropOverlay
        backdrop: viewerScene
    }

    NumberAnimation {
        id: fullscreenZoomAnimation
        target: root
        property: "currentScale"
        duration: root.zoomAnimationDurationMs
        easing.type: Easing.OutCubic

        onFinished: {
            root.currentScale = root.fullscreenTargetScale
            root.fullscreenZoomAnchorActive = false
            root.clampPanToViewport()
            root.recoverFullscreenImageIfLost()
        }
    }

    ParallelAnimation {
        id: editorLayoutAnimation

        NumberAnimation {
            id: editorInsetAnimation
            target: root
            property: "editorWorkspaceInset"
            duration: root.smoothMenuMotionEnabled ? 220 : 0
            easing.type: Easing.OutCubic
        }

        NumberAnimation {
            id: editorScaleAnimation
            target: root
            property: "currentScale"
            duration: root.smoothMenuMotionEnabled ? 220 : 0
            easing.type: Easing.OutCubic
        }

        NumberAnimation {
            id: editorPanXAnimation
            target: root
            property: "panX"
            duration: root.smoothMenuMotionEnabled ? 220 : 0
            easing.type: Easing.OutCubic
        }

        NumberAnimation {
            id: editorPanYAnimation
            target: root
            property: "panY"
            duration: root.smoothMenuMotionEnabled ? 220 : 0
            easing.type: Easing.OutCubic
        }

        onFinished: {
            if (root.fitMode && root.hasImage()) {
                root.currentScale = root.fitScaleFor(root.fitPadding)
                root.fullscreenTargetScale = root.currentScale
            } else {
                root.currentScale = root.fullscreenTargetScale
            }
            root.panX = 0.0
            root.panY = 0.0
            root.recoverFullscreenImageIfLost()
        }
    }

    Timer {
        id: fullscreenApplyTimer
        interval: 16
        repeat: false
        onTriggered: {
            if (!root.visible || !root.fullScreenMode)
                return

            root.restoreFullscreenViewState()
            fullscreenRecoveryTimer.restart()
        }
    }

    Timer {
        id: fullscreenRecoveryTimer
        interval: 0
        repeat: false
        onTriggered: root.recoverFullscreenImageIfLost()
    }

    Timer {
        id: openActionFocusTimer
        interval: 0
        repeat: false
        onTriggered: {
            if (root.visible && !root.hasImage() && !root.fileDialogVisible
                    && !fullscreenSideMenu.panelOpen && !notificationCenter.historyOpen
                    && !root.editPanelOpen)
                imageViewport.focusOpenAction()
        }
    }

    Timer {
        id: visibilitySyncTimer
        interval: 0
        repeat: false
        onTriggered: root.syncWindowVisibility()
    }

    Timer {
        id: resourceReleaseTimer
        interval: 0
        repeat: false
        onTriggered: {
            if (!root.visible)
                root.nativeWindowOps.releaseWindowResources(root)
        }
    }

    Timer {
        id: memoryTrimTimer
        interval: 1500
        repeat: false
        onTriggered: {
            if (!root.visible && !root.hasAssignedImage())
                root.nativeWindowOps.trimProcessMemory()
        }
    }
}
