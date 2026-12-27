/*!
    ImageViewport.qml
    -----------------
    Image rendering, backdrop, pointer interaction, wheel zoom,
    and drag-and-drop handling for Licasa.

    Windowed mode behavior:
    - at ordinary zoom, the native window matches the displayed image size
    - at inspection zoom, the window stays bounded while pixels pan within it
    - dragging moves the window
    - wheel zoom uses a transparent fixed surface while the exact window
      prepares its final size behind it on supported X11 desktops
    - a temporary surface accepts input only inside the displayed image
*/

import QtQuick
import "ViewerMath.js" as ViewerMath
import "FileUrls.js" as FileUrls

Item {
    id: root

    required property bool fullScreenMode
    required property real fullscreenBackdropOpacity
    required property bool transparencyCheckerboardEnabled
    required property real transparencyCheckerboardOpacity
    required property bool windowedTransparencyCheckerboardEnabled
    required property real windowedTransparencyOpacity
    required property bool hasImage
    property string imageAccessibleName: ""

    required property real imageX
    required property real imageY
    required property real imageWidth
    required property real imageHeight
    required property real currentScale
    property bool windowedInspectionMode: false
    // The whole photo is fitted, and nobody has zoomed or moved it since.
    property bool viewFitted: false
    property bool rasterPixelZoomEnabled: false
    readonly property bool scaledContentMode: fullScreenMode || windowedInspectionMode

    required property string providerSource
    // The gesture surface selects a bounded source for large images and
    // mirrors the exact source for smaller ones.
    property string sourceOverride: ""
    property size sourceOverrideSize: Qt.size(0, 0)
    property bool presentationOnly: false
    required property bool previewPhase
    required property bool rawFastPhase
    required property bool rawPreviewFirst
    property bool parallelFullResolutionEnabled: false
    // Keep this eligibility stable when previewPhase turns false: the preloaded
    // ordinary full request must retain the same key for slot-C promotion.
    property bool previewFirstPreloadEnabled: false
    property bool fullBaseHandoffEnabled: false
    // A full request follows the preview of this photo, browsing or not.
    property bool fullDetailFollows: false
    property bool rapidBrowseMode: false
    // No full detail follows, so the shown preview is what stays on screen.
    property bool previewStays: false
    required property int previewSourceWidth
    required property int previewSourceHeight

    property url animatedSource: ""
    property var animationController: null
    property var motionPhotoSession: null
    property bool animatedPlaybackActive: false
    property bool floatingPlaybackEnabled: false
    // A Wayland compositor keeps the button release once it takes a move. There the
    // move starts only when the pointer travels, so a click never gives it away.
    property bool windowMoveStartsOnDrag: false
    property bool playbackInteractionEnabled: true
    readonly property var pointerStyleHints: Qt.styleHints
    property real animationSpeed: 1.0
    property bool smoothScalingEnabled: true
    property bool mipmapScalingEnabled: true
    property bool pixelAlignedRenderingEnabled: true
    property real devicePixelRatio: 1.0
    // The image and its backing must share the same scene coordinates. Rounding
    // only the image left a fractional transparent strip at fit scale.
    // A native resize can complete a frame after its requested zoom scale.
    // In floating mode the window itself is the image boundary, so render from
    // its actual size to avoid exposing an old image at either corner.
    readonly property real renderedImageX: scaledContentMode ? alignedCoordinate(imageX) : 0
    readonly property real renderedImageY: scaledContentMode ? alignedCoordinate(imageY) : 0
    readonly property real renderedImageRight: scaledContentMode
        ? renderedImageX + imageWidth * currentScale : width
    readonly property real renderedImageBottom: scaledContentMode
        ? renderedImageY + imageHeight * currentScale : height
    readonly property real visibleImageLeft: Math.max(0, Math.min(width, renderedImageX))
    readonly property real visibleImageTop: Math.max(0, Math.min(height, renderedImageY))
    readonly property real visibleImageRight: Math.max(0, Math.min(width, renderedImageRight))
    readonly property real visibleImageBottom: Math.max(0, Math.min(height, renderedImageBottom))
    readonly property real visibleImageBandHeight: Math.max(0, visibleImageBottom - visibleImageTop)

    required property real fullScreenWheelSensitivity
    required property real windowedWheelSensitivity
    required property real maxWheelDeltaPerEvent
    required property bool interactionBlocked
    // Off: two fingers on a touchpad move the photo instead. Ctrl still zooms.
    property bool touchpadScrollZooms: true
    // Wayland files every pointer under one touchpad, a mouse as well; X11 has
    // no scroll phases but tells its devices apart.
    property bool wheelNamesItsDevice: Qt.platform.pluginName === "xcb"

    function acceptsDroppedUrl(url: url): bool { return true }

    property int activeImageSlot: -1
    property int pendingImageSlot: -1
    property int fadingImageSlot: -1
    property rect fadingViewportRect: Qt.rect(0, 0, 0, 0)
    // The fading image is the same file in the same frame as the new one.
    property bool fadingSharesFrame: false
    // Only another picture or framing stays where it last was on screen.
    readonly property int pinnedImageSlot: fullScreenMode && !fadingSharesFrame
        ? fadingImageSlot : -1
    property string pendingRequestKey: ""
    property string speculativeFullKey: ""
    // The owner's timer is about to replace the shown preview with full detail.
    property bool promotionScheduled: false
    // Provider source of the shown raster while that raster is its preview.
    property string readyPreviewSource: ""
    property bool previewRefreshDeferred: false
    readonly property string parallelPairOrigin: String(Math.random()).slice(2)
    property int parallelPairGeneration: 0
    readonly property string parallelPairId: parallelPairOrigin + "-" + parallelPairGeneration
    readonly property bool speculativeFullAvailable: speculativeFullKey.length > 0
        && (photoC.status === Image.Loading || photoC.status === Image.Ready)
    readonly property bool speculativeFullReady: sourceOverride.length === 0
        && speculativeFullKey.length > 0 && speculativeFullKey === fullRequestKey()
        && photoC.status === Image.Ready
    property bool imageLoadFailed: false
    // Rejected file types never enter the decoder, whose empty-source cleanup
    // must not erase the actionable failure shown for that open request.
    property bool externalOpenFailed: false
    readonly property bool decodePending: imageRequestTimer.running || pendingImageSlot >= 0
    readonly property int progressiveFadeDurationMs: 120

    readonly property var activeImage: activeImageSlot === 0
        ? photoA
        : activeImageSlot === 1
            ? photoB
            : activeImageSlot === 2 ? photoC : null
    readonly property var motionFrameSurface: motionPhotoFrameLoader.item
    readonly property bool motionFrameReady: motionPhotoFrameLoader.visible
        && motionFrameSurface && motionFrameSurface.hasFrame
    readonly property real inspectedRasterWidth: animatedFrameReady
        ? animatedPhoto.implicitWidth
        : motionFrameReady ? motionFrameSurface.frameSize.width
            : activeImage ? activeImage.implicitWidth : 0
    readonly property real inspectedRasterHeight: animatedFrameReady
        ? animatedPhoto.implicitHeight
        : motionFrameReady ? motionFrameSurface.frameSize.height
            : activeImage ? activeImage.implicitHeight : 0
    readonly property real motionFrameFit: motionFrameReady
        ? Math.min(imageStage.width / inspectedRasterWidth,
                   imageStage.height / inspectedRasterHeight) : 1
    readonly property real gridImageX: motionFrameReady
        ? renderedImageX + (imageStage.width - inspectedRasterWidth * motionFrameFit)
            * imageStage.scale * 0.5 : renderedImageX
    readonly property real gridImageY: motionFrameReady
        ? renderedImageY + (imageStage.height - inspectedRasterHeight * motionFrameFit)
            * imageStage.scale * 0.5 : renderedImageY
    readonly property real gridImageRight: motionFrameReady
        ? gridImageX + inspectedRasterWidth * motionFrameFit * imageStage.scale
        : renderedImageRight
    readonly property real gridImageBottom: motionFrameReady
        ? gridImageY + inspectedRasterHeight * motionFrameFit * imageStage.scale
        : renderedImageBottom
    readonly property real rasterCellWidth: inspectedRasterWidth > 0
        ? (gridImageRight - gridImageX) / inspectedRasterWidth : 0
    readonly property real rasterCellHeight: inspectedRasterHeight > 0
        ? (gridImageBottom - gridImageY) / inspectedRasterHeight : 0
    readonly property bool pixelInspectionScaleReached: rasterPixelZoomEnabled
        && rasterCellWidth * devicePixelRatio >= 24
        && rasterCellHeight * devicePixelRatio >= 24
    readonly property bool pixelGridVisible: pixelInspectionScaleReached
        && imageStatus === Image.Ready
    readonly property string inspectedPixelKind: motionFrameReady ? qsTr("Video pixel")
        : animatedFrameReady ? qsTr("Frame pixel")
            : activeRequestKey.indexOf("licasa_stage=preview") >= 0
                || activeRequestKey.indexOf("licasa_stage=raw-fast") >= 0
                ? qsTr("Preview pixel") : qsTr("Pixel")
    property int hoveredPixelX: -1
    property int hoveredPixelY: -1
    property real hoverViewportX: 0
    property real hoverViewportY: 0
    property int sampledPixelX: -1
    property int sampledPixelY: -1
    property var sampledPixelColor: null
    readonly property string activeRequestKey: activeImage ? String(activeImage.source) : ""
    readonly property string activeParallelPairId:
        FileUrls.presentedParallelPairId(activeRequestKey)
    readonly property size activeRequestSize: activeImage ? activeImage.sourceSize : Qt.size(0, 0)
    readonly property var pendingImage: pendingImageSlot === 0
        ? photoA
        : pendingImageSlot === 1
            ? photoB
            : pendingImageSlot === 2 ? photoC : null
    readonly property bool effectiveTransparencyCheckerboardEnabled:
        fullScreenMode && !presentationOnly
            ? transparencyCheckerboardEnabled
            : windowedTransparencyCheckerboardEnabled
    readonly property real effectiveTransparencyOpacity:
        fullScreenMode && !presentationOnly
            ? transparencyCheckerboardOpacity
            : windowedTransparencyOpacity
    readonly property int staticImageStatus: activeImage && activeImage.status === Image.Ready
        ? Image.Ready
        : pendingImage
            ? pendingImage.status
            : (imageLoadFailed || externalOpenFailed ? Image.Error
                : providerSource.length > 0 ? Image.Loading : Image.Null)
    readonly property bool animatedFrameReady: animatedPlaybackActive
        && animatedPhoto.status === Image.Ready
    readonly property int imageStatus: animatedPlaybackActive
        ? (animatedFrameReady || staticImageStatus === Image.Ready
            ? Image.Ready
            : animatedPhoto.status === Image.Loading
                ? Image.Loading
                : staticImageStatus)
        : staticImageStatus
    readonly property real imageImplicitWidth: animatedFrameReady
        ? animatedPhoto.implicitWidth
        : activeImage ? activeImage.implicitWidth : 0
    readonly property real imageImplicitHeight: animatedFrameReady
        ? animatedPhoto.implicitHeight
        : activeImage ? activeImage.implicitHeight : 0
    readonly property int animationFrameCount: animationController ? animationController.frameCount : 0
    readonly property int animationCurrentFrame: animationController ? animationController.currentFrame : 0
    readonly property var inputRegion: {
        if (root.fullScreenMode)
            return ViewerMath.boundedRect(0, 0, root.width, root.height, root.width, root.height)

        if (root.hasImage) {
            return ViewerMath.boundedRect(
                root.renderedImageX,
                root.renderedImageY,
                root.renderedImageRight - root.renderedImageX,
                root.renderedImageBottom - root.renderedImageY,
                root.width,
                root.height
            )
        }

        return ViewerMath.boundedRect(
            emptyState.x,
            emptyState.y,
            emptyState.width,
            emptyState.height,
            root.width,
            root.height
        )
    }

    signal panRequested(real dx, real dy)
    signal disableFitModeRequested()
    signal cancelZoomAnimationRequested()
    signal windowMoveStarted()
    signal windowMoveUpdated()
    signal windowMoveFinished()
    signal clampPanRequested()
    signal promoteFullResRequested()
    signal zoomRequested(real factor, real px, real py)
    signal scrollRequested(real dx, real dy)
    signal exitFullscreenToImageRequested()
    signal enterFullscreenRequested()
    signal openDialogRequested()
    signal openUrlRequested(var url)
    signal imageReady()
    signal imageRequestFailed()
    signal playbackToggleRequested()
    signal pixelSampleRequested(real viewportX, real viewportY, int pixelX, int pixelY)

    function focusOpenAction() {
        if (!emptyState.visible || !openImageButton.visible)
            return false
        openImageButton.forceActiveFocus(Qt.OtherFocusReason)
        return true
    }

    function requestHoveredPixelSample() {
        if (pixelGridVisible && hoveredPixelX >= 0 && hoveredPixelY >= 0
                && !presentationOnly && !hoverSampleTimer.running)
            hoverSampleTimer.start()
    }

    function updateHoveredPixel(px, py) {
        if (pixelGridVisible && px >= gridImageX && px < gridImageRight
                && py >= gridImageY && py < gridImageBottom) {
            const pixelX = Math.max(0, Math.min(inspectedRasterWidth - 1,
                Math.floor((px - gridImageX) / rasterCellWidth)))
            const pixelY = Math.max(0, Math.min(inspectedRasterHeight - 1,
                Math.floor((py - gridImageY) / rasterCellHeight)))
            const cellChanged = pixelX !== hoveredPixelX || pixelY !== hoveredPixelY
            hoveredPixelX = pixelX
            hoveredPixelY = pixelY
            hoverViewportX = px
            hoverViewportY = py
            if (cellChanged)
                requestHoveredPixelSample()
        } else {
            hoveredPixelX = -1
            hoveredPixelY = -1
        }
    }

    Timer {
        id: hoverSampleTimer
        interval: 50
        repeat: false
        onTriggered: {
            if (!root.pixelGridVisible || root.hoveredPixelX < 0
                    || root.hoveredPixelY < 0 || root.presentationOnly)
                return
            const cellLeft = root.gridImageX + root.hoveredPixelX * root.rasterCellWidth
            const cellTop = root.gridImageY + root.hoveredPixelY * root.rasterCellHeight
            const left = Math.max(0, cellLeft)
            const right = Math.min(root.width, cellLeft + root.rasterCellWidth)
            const top = Math.max(0, cellTop)
            const bottom = Math.min(root.height, cellTop + root.rasterCellHeight)
            if (left >= right || top >= bottom)
                return
            root.pixelSampleRequested((left + right) * 0.5, (top + bottom) * 0.5,
                                      root.hoveredPixelX, root.hoveredPixelY)
        }
    }

    onImageReady: requestHoveredPixelSample()
    onPixelGridVisibleChanged: {
        if (pointerLayer.containsMouse)
            updateHoveredPixel(pointerLayer.mouseX, pointerLayer.mouseY)
    }
    onAnimationCurrentFrameChanged: requestHoveredPixelSample()
    onActiveRequestKeyChanged: {
        sampledPixelColor = null
        requestHoveredPixelSample()
    }
    onMotionFrameReadyChanged: requestHoveredPixelSample()

    Connections {
        target: root.motionFrameSurface
        function onFrameChanged() { root.requestHoveredPixelSample() }
    }

    // Wait out the desktop's double-click interval before committing a single
    // click. Entering fullscreen must never briefly start or pause playback.
    Timer {
        id: playbackClickTimer
        interval: root.pointerStyleHints.mouseDoubleClickInterval
        onTriggered: {
            if (!root.fullScreenMode && root.floatingPlaybackEnabled
                    && root.playbackInteractionEnabled && !root.interactionBlocked)
                root.playbackToggleRequested()
        }
    }

    onFullScreenModeChanged: {
        playbackClickTimer.stop()
        // A double-click changes the mode while its button is still down, and the window
        // moves under the pointer. What follows must not pan the photo or drag the window.
        pointerLayer.pressedOnImage = false
    }
    onFloatingPlaybackEnabledChanged: playbackClickTimer.stop()
    onPlaybackInteractionEnabledChanged: playbackClickTimer.stop()
    onInteractionBlockedChanged: playbackClickTimer.stop()
    onAnimatedSourceChanged: playbackClickTimer.stop()

    function requestKeyForStage(stage, parallelStage, requestedWidth, requestedHeight) {
        if (root.providerSource.length === 0)
            return ""

        const separator = root.providerSource.indexOf("?") >= 0 ? "&" : "?"
        const boundedStage = stage === "preview" || stage === "raw-fast"
        const previewWidth = requestedWidth > 0 ? requestedWidth : root.previewSourceWidth
        const previewHeight = requestedHeight > 0 ? requestedHeight : root.previewSourceHeight
        return root.providerSource
            + separator
            + "licasa_stage=" + stage
            + "&licasa_width=" + (boundedStage ? previewWidth : 0)
            + "&licasa_height=" + (boundedStage ? previewHeight : 0)
            + (root.fullBaseHandoffEnabled ? "&licasa_handoff=1" : "")
            + (root.fullDetailFollows ? "&licasa_full_follows=1" : "")
            + (parallelStage.length > 0 ? "&licasa_parallel=" + parallelStage : "")
            + (parallelStage.length > 0
                ? "&licasa_pair=" + root.parallelPairId
                : "")
    }

    function requestKey() {
        if (root.sourceOverride.length > 0)
            return root.sourceOverride
        const stage = root.rawFastPhase ? "raw-fast"
            : (root.previewPhase ? "preview"
                : (root.rawPreviewFirst ? "raw-interactive" : "full"))
        const parallelStage = stage === "preview" && root.parallelFullResolutionEnabled
            && !root.previewFirstPreloadEnabled
            && root.speculativeFullKey.length > 0
            && root.speculativeFullKey === fullRequestKey()
            ? "preview"
            : ""
        return requestKeyForStage(stage, parallelStage)
    }

    function fullRequestKey() {
        return requestKeyForStage(root.rawPreviewFirst ? "raw-interactive" : "full",
                                  root.previewFirstPreloadEnabled ? "" : "full")
    }

    function startPreviewFirstFullPreload(completedKey) {
        if (!root.previewFirstPreloadEnabled || !root.previewPhase || root.rawFastPhase
                || root.rawPreviewFirst || root.sourceOverride.length > 0
                || root.activeImageSlot < 0 || root.activeImageSlot === 2
                || completedKey.length === 0 || completedKey !== requestKey())
            return false

        const key = fullRequestKey()
        if (key.length === 0)
            return false
        if (root.speculativeFullKey === key)
            return true
        // A new ready preview already covers the old picture. Slot C may still
        // hold its fading full image; retire that fade before reusing the slot.
        if (root.fadingImageSlot === 2)
            retireFadingImage()
        root.speculativeFullKey = key
        photoC.sourceSize = Qt.size(0, 0)
        photoC.source = key
        return true
    }

    // Leaving browse mode changes the preview size and the hand-off flag, but not
    // the photo. Decoding it again would only delay the scheduled full request,
    // which shares the serial decoder and cannot interrupt most codecs.
    function scheduledPromotionCoversPreview() {
        return root.promotionScheduled && root.previewPhase && !root.rawFastPhase
            && root.sourceOverride.length === 0 && root.pendingImageSlot < 0
            && root.activeImage !== null && root.activeImage.status === Image.Ready
            && root.readyPreviewSource.length > 0
            && root.readyPreviewSource === root.providerSource
    }

    function requestCurrentImage() {
        root.previewRefreshDeferred = false
        if (root.animatedFrameReady) {
            releaseStaticImages()
            return
        }

        if (root.speculativeFullKey.length > 0 &&
                (root.sourceOverride.length > 0
                 || root.speculativeFullKey !== root.fullRequestKey()) &&
                root.activeImageSlot !== 2 && root.fadingImageSlot !== 2) {
            root.speculativeFullKey = ""
            photoC.source = ""
        }

        if (root.sourceOverride.length === 0 && root.providerSource.length > 0 && root.previewPhase &&
                root.parallelFullResolutionEnabled &&
                !root.previewFirstPreloadEnabled &&
                root.activeImageSlot < 0 && root.speculativeFullKey.length === 0) {
            root.parallelPairGeneration += 1
            root.speculativeFullKey = root.fullRequestKey()
            photoC.sourceSize = Qt.size(0, 0)
            photoC.source = root.speculativeFullKey
        }

        const key = requestKey()
        if (key.length === 0) {
            releaseStaticImages()
            return
        }

        if (key === pendingRequestKey)
            return

        if (root.sourceOverride.length === 0 && pendingImageSlot < 0
                && activeImage && activeImage.status === Image.Ready
                && activeRequestKey === key) {
            startPreviewFirstFullPreload(key)
            return
        }

        if (scheduledPromotionCoversPreview()) {
            root.previewRefreshDeferred = true
            return
        }

        if (root.sourceOverride.length === 0 && !root.previewPhase && !root.rawFastPhase &&
                root.speculativeFullKey === root.fullRequestKey()) {
            if (photoC.status === Image.Ready || photoC.status === Image.Loading) {
                pendingImageSlot = 2
                pendingRequestKey = root.speculativeFullKey
                imageLoadFailed = false
                if (photoC.status === Image.Ready)
                    completeImageRequest(2)
                return
            }
            // A speculative decode can fail admission or decoding. Keep the
            // ready preview and retry through the normal serial full path.
            speculativeFullKey = ""
            photoC.source = ""
        }

        const targetSlot = activeImageSlot === 0 ? 1 : 0
        const target = targetSlot === 0 ? photoA : photoB

        // A rapid second edit can reuse the slot that is still fading out.
        // Finish that handoff before replacing its source; the current image
        // remains fully visible underneath throughout the next decode.
        if (targetSlot === fadingImageSlot)
            retireFadingImage()

        pendingImageSlot = targetSlot
        pendingRequestKey = key
        imageLoadFailed = false
        target.sourceSize = root.sourceOverride.length > 0
            ? root.sourceOverrideSize
            : (root.previewPhase || root.rawFastPhase)
                ? Qt.size(root.previewSourceWidth, root.previewSourceHeight)
                : Qt.size(0, 0)
        target.source = key
        // A superseded request can leave this slot already decoded for the
        // same key. Reassigning an unchanged source emits no status change.
        if (target.status === Image.Ready)
            completeImageRequest(targetSlot)
        else if (target.status === Image.Error)
            failImageRequest(targetSlot)
    }

    function releaseStaticImages() {
        imageRequestTimer.stop()
        progressiveFadeCleanup.stop()
        pendingImageSlot = -1
        activeImageSlot = -1
        fadingImageSlot = -1
        pendingRequestKey = ""
        speculativeFullKey = ""
        readyPreviewSource = ""
        previewRefreshDeferred = false
        imageLoadFailed = false
        photoA.source = ""
        photoB.source = ""
        photoC.source = ""
        photoA.sourceSize = Qt.size(0, 0)
        photoB.sourceSize = Qt.size(0, 0)
        photoC.sourceSize = Qt.size(0, 0)
    }

    function retireFadingImage() {
        const slot = fadingImageSlot
        if (slot < 0)
            return
        progressiveFadeCleanup.stop()
        fadingImageSlot = -1
        if (slot === activeImageSlot || slot === pendingImageSlot)
            return
        const image = slot === 0 ? photoA : slot === 1 ? photoB : photoC
        image.source = ""
        image.sourceSize = Qt.size(0, 0)
    }

    function pendingRequestIsCurrent(slot) {
        if (pendingRequestKey.length === 0)
            return true
        if (pendingRequestKey === requestKey())
            return true
        return slot === 2 && !previewPhase && !rawFastPhase
            && pendingRequestKey === fullRequestKey()
    }

    // The file with its revision, the rotation and the crop of a provider
    // request. Requests that agree on these draw one picture in one frame.
    function requestFrame(source) {
        const key = String(source)
        const query = key.indexOf("?") + 1
        if (query === 0 || key.indexOf("image://licasa/") !== 0)
            return ""
        return key.substring(0, query) + key.substring(query).split("&")
            .filter(part => /^(r|cx|cy|cw|ch)=/.test(part)).join("&")
    }

    function completeImageRequest(slot) {
        if (slot !== pendingImageSlot)
            return
        if (!pendingRequestIsCurrent(slot)) {
            pendingImageSlot = -1
            pendingRequestKey = ""
            imageRequestTimer.restart()
            return
        }

        const completedKey = pendingRequestKey
        retireFadingImage()
        const previousSlot = activeImageSlot
        if (previousSlot >= 0 && previousSlot !== slot) {
            // Another picture can take another fit, so the outgoing image keeps
            // its last on-screen bounds while it fades. A new raster of the same
            // frame must move with the stage instead, or a panel opening or a
            // zoom shows the picture twice.
            const frame = requestFrame(activeRequestKey)
            fadingSharesFrame = frame.length > 0 && frame === requestFrame(pendingImage.source)
            fadingViewportRect = Qt.rect(
                renderedImageX, renderedImageY,
                scaledContentMode ? imageWidth * currentScale : width,
                scaledContentMode ? imageHeight * currentScale : height
            )
            fadingImageSlot = previousSlot
        }
        activeImageSlot = slot
        pendingImageSlot = -1
        pendingRequestKey = ""
        imageLoadFailed = false
        if (slot === 2)
            speculativeFullKey = ""
        readyPreviewSource = sourceOverride.length === 0 && previewPhase && !rawFastPhase
            ? providerSource : ""

        if (fadingImageSlot >= 0)
            progressiveFadeCleanup.restart()

        startPreviewFirstFullPreload(completedKey)
        root.imageReady()
    }

    function failImageRequest(slot) {
        if (slot !== pendingImageSlot)
            return
        if (!pendingRequestIsCurrent(slot)) {
            pendingImageSlot = -1
            pendingRequestKey = ""
            imageRequestTimer.restart()
            return
        }
        pendingImageSlot = -1
        pendingRequestKey = ""
        imageLoadFailed = false
        root.imageRequestFailed()
        // The owner can switch to a RAW fallback or an already-running full
        // request in the failure callback. Keep the loading state for that
        // request instead of briefly showing the failed preview's error card.
        // Revealing the window can change the requested preview dimensions
        // without starting a replacement. Only actual queued/pending work
        // justifies keeping the loading card after the callback returns.
        imageLoadFailed = activeImageSlot < 0 && pendingImageSlot < 0
            && !imageRequestTimer.running
    }

    onProviderSourceChanged: {
        playbackClickTimer.stop()
        imageRequestTimer.restart()
    }
    onSourceOverrideChanged: imageRequestTimer.restart()
    onSourceOverrideSizeChanged: imageRequestTimer.restart()
    onPreviewPhaseChanged: imageRequestTimer.restart()
    onPromotionScheduledChanged: {
        // A withdrawn promotion leaves the smaller preview on screen.
        if (!promotionScheduled && previewRefreshDeferred)
            imageRequestTimer.restart()
    }
    onFullBaseHandoffEnabledChanged: imageRequestTimer.restart()
    onRapidBrowseModeChanged: {
        // Browsing showed a smaller preview than a photo at rest gets.
        if (!rapidBrowseMode && previewStays && readyPreviewSource === providerSource)
            imageRequestTimer.restart()
    }
    onRawFastPhaseChanged: imageRequestTimer.restart()
    onParallelFullResolutionEnabledChanged: {
        if (!parallelFullResolutionEnabled && !previewFirstPreloadEnabled && previewPhase &&
                activeImageSlot !== 2 && fadingImageSlot !== 2) {
            speculativeFullKey = ""
            photoC.source = ""
        }
    }
    onPreviewFirstPreloadEnabledChanged: {
        if (!previewFirstPreloadEnabled && previewPhase &&
                activeImageSlot !== 2 && fadingImageSlot !== 2) {
            speculativeFullKey = ""
            photoC.source = ""
        }
        // Coalesce eligibility and source publication in the same event turn.
        // requestCurrentImage reuses an already-ready matching preview.
        imageRequestTimer.restart()
    }
    onAnimatedPlaybackActiveChanged: {
        if (root.animatedFrameReady)
            root.releaseStaticImages()
        else if (!root.animatedPlaybackActive)
            imageRequestTimer.restart()
    }

    Component.onCompleted: imageRequestTimer.restart()

    Timer {
        id: imageRequestTimer
        interval: 0
        repeat: false
        onTriggered: root.requestCurrentImage()
    }

    Timer {
        id: progressiveFadeCleanup
        interval: root.progressiveFadeDurationMs + 20
        repeat: false
        onTriggered: root.retireFadingImage()
    }

    function imageRight() {
        return root.renderedImageRight
    }

    function imageBottom() {
        return root.renderedImageBottom
    }

    function pointHitsImage(px, py) {
        if (!root.hasImage)
            return false

        return px >= root.renderedImageX
            && px <= imageRight()
            && py >= root.renderedImageY
            && py <= imageBottom()
    }

    function alignedCoordinate(value) {
        if (!pixelAlignedRenderingEnabled)
            return value

        const dpr = Math.max(1.0, devicePixelRatio)
        return Math.round(value * dpr) / dpr
    }

    clip: true

    Rectangle {
        anchors.fill: parent
        visible: root.fullScreenMode && !root.presentationOnly
            && root.fullscreenBackdropOpacity > 0.0 && !root.hasImage
        color: Qt.rgba(20 / 255, 20 / 255, 20 / 255, root.fullscreenBackdropOpacity)
    }

    Rectangle {
        x: 0
        y: 0
        width: root.width
        height: root.visibleImageTop
        visible: root.fullScreenMode && !root.presentationOnly
            && root.fullscreenBackdropOpacity > 0.0 && root.hasImage
        color: Qt.rgba(20 / 255, 20 / 255, 20 / 255, root.fullscreenBackdropOpacity)
    }

    Rectangle {
        x: 0
        y: root.visibleImageBottom
        width: root.width
        height: Math.max(0, root.height - root.visibleImageBottom)
        visible: root.fullScreenMode && !root.presentationOnly
            && root.fullscreenBackdropOpacity > 0.0 && root.hasImage
        color: Qt.rgba(20 / 255, 20 / 255, 20 / 255, root.fullscreenBackdropOpacity)
    }

    Rectangle {
        x: 0
        y: root.visibleImageTop
        width: root.visibleImageLeft
        height: root.visibleImageBandHeight
        visible: root.fullScreenMode && !root.presentationOnly
            && root.fullscreenBackdropOpacity > 0.0 && root.hasImage
        color: Qt.rgba(20 / 255, 20 / 255, 20 / 255, root.fullscreenBackdropOpacity)
    }

    Rectangle {
        x: root.visibleImageRight
        y: root.visibleImageTop
        width: Math.max(0, root.width - root.visibleImageRight)
        height: root.visibleImageBandHeight
        visible: root.fullScreenMode && !root.presentationOnly
            && root.fullscreenBackdropOpacity > 0.0 && root.hasImage
        color: Qt.rgba(20 / 255, 20 / 255, 20 / 255, root.fullscreenBackdropOpacity)
    }

    Item {
        id: transparentPixelBackdrop
        x: root.visibleImageLeft
        y: root.visibleImageTop
        width: Math.max(0, root.visibleImageRight - root.visibleImageLeft)
        height: Math.max(0, root.visibleImageBottom - root.visibleImageTop)
        visible: root.hasImage && width > 0 && height > 0
        opacity: root.effectiveTransparencyCheckerboardEnabled
            ? root.effectiveTransparencyOpacity
            : 1.0
        clip: true

        Rectangle {
            anchors.fill: parent
            visible: !root.effectiveTransparencyCheckerboardEnabled
            color: Qt.rgba(
                20 / 255,
                20 / 255,
                20 / 255,
                root.fullScreenMode && !root.presentationOnly
                    ? root.fullscreenBackdropOpacity
                    : root.windowedTransparencyOpacity
            )
        }

        Canvas {
            id: transparencyGrid
            anchors.fill: parent
            visible: root.effectiveTransparencyCheckerboardEnabled

            onPaint: {
                const ctx = getContext("2d")
                const tile = 18
                ctx.clearRect(0, 0, width, height)
                ctx.fillStyle = "#C8C8C8"
                ctx.fillRect(0, 0, width, height)
                ctx.fillStyle = "#929292"

                for (let row = 0, y = 0; y < height; ++row, y += tile) {
                    const firstColumn = row % 2
                    for (let x = firstColumn * tile; x < width; x += tile * 2) {
                        ctx.fillRect(x, y, tile, tile)
                    }
                }
            }

            onWidthChanged: requestPaint()
            onHeightChanged: requestPaint()
            onVisibleChanged: {
                if (visible)
                    requestPaint()
            }
        }
    }

    Item {
        id: imageStage
        objectName: "imageStage"
        Accessible.role: Accessible.Graphic
        Accessible.name: root.imageAccessibleName
        Accessible.ignored: root.presentationOnly || !root.hasImage
        visible: root.imageStatus === Image.Ready
        x: root.renderedImageX
        y: root.renderedImageY
        width: root.scaledContentMode ? Math.max(1, root.imageWidth) : root.width
        height: root.scaledContentMode ? Math.max(1, root.imageHeight) : root.height
        scale: root.scaledContentMode ? root.currentScale : 1.0
        transformOrigin: Item.TopLeft

        readonly property real fadingScale: Math.max(0.0001, scale)
        readonly property real fadingX: (root.fadingViewportRect.x - x) / fadingScale
        readonly property real fadingY: (root.fadingViewportRect.y - y) / fadingScale
        readonly property real fadingWidth: root.fadingViewportRect.width / fadingScale
        readonly property real fadingHeight: root.fadingViewportRect.height / fadingScale

        Image {
            id: photoA
            objectName: "staticImageA"
            x: root.pinnedImageSlot === 0 ? imageStage.fadingX : 0
            y: root.pinnedImageSlot === 0 ? imageStage.fadingY : 0
            width: root.pinnedImageSlot === 0 ? imageStage.fadingWidth : parent.width
            height: root.pinnedImageSlot === 0 ? imageStage.fadingHeight : parent.height
            visible: (root.activeImageSlot === 0 || root.fadingImageSlot === 0)
                && !root.animatedFrameReady
            z: root.fadingImageSlot === 0 ? 1 : 0
            opacity: root.fadingImageSlot === 0 && root.activeImageSlot !== 0 ? 0.0 : 1.0
            asynchronous: true
            cache: false
            smooth: root.smoothScalingEnabled && !root.pixelInspectionScaleReached
            mipmap: root.mipmapScalingEnabled
            fillMode: Image.Stretch

            Behavior on opacity {
                enabled: root.fadingImageSlot === 0 && !root.rapidBrowseMode
                NumberAnimation { duration: root.progressiveFadeDurationMs; easing.type: Easing.OutQuad }
            }

            onStatusChanged: {
                if (status === Image.Ready)
                    root.completeImageRequest(0)
                else if (status === Image.Error)
                    root.failImageRequest(0)
            }
        }

        Image {
            id: photoB
            objectName: "staticImageB"
            x: root.pinnedImageSlot === 1 ? imageStage.fadingX : 0
            y: root.pinnedImageSlot === 1 ? imageStage.fadingY : 0
            width: root.pinnedImageSlot === 1 ? imageStage.fadingWidth : parent.width
            height: root.pinnedImageSlot === 1 ? imageStage.fadingHeight : parent.height
            visible: (root.activeImageSlot === 1 || root.fadingImageSlot === 1)
                && !root.animatedFrameReady
            z: root.fadingImageSlot === 1 ? 1 : 0
            opacity: root.fadingImageSlot === 1 && root.activeImageSlot !== 1 ? 0.0 : 1.0
            asynchronous: true
            cache: false
            smooth: root.smoothScalingEnabled && !root.pixelInspectionScaleReached
            mipmap: root.mipmapScalingEnabled
            fillMode: Image.Stretch

            Behavior on opacity {
                enabled: root.fadingImageSlot === 1 && !root.rapidBrowseMode
                NumberAnimation { duration: root.progressiveFadeDurationMs; easing.type: Easing.OutQuad }
            }

            onStatusChanged: {
                if (status === Image.Ready)
                    root.completeImageRequest(1)
                else if (status === Image.Error)
                    root.failImageRequest(1)
            }
        }

        Image {
            id: photoC
            objectName: "staticImageC"
            x: root.pinnedImageSlot === 2 ? imageStage.fadingX : 0
            y: root.pinnedImageSlot === 2 ? imageStage.fadingY : 0
            width: root.pinnedImageSlot === 2 ? imageStage.fadingWidth : parent.width
            height: root.pinnedImageSlot === 2 ? imageStage.fadingHeight : parent.height
            visible: (root.activeImageSlot === 2 || root.fadingImageSlot === 2)
                && !root.animatedFrameReady
            z: root.fadingImageSlot === 2 ? 1 : 0
            opacity: root.fadingImageSlot === 2 && root.activeImageSlot !== 2 ? 0.0 : 1.0
            asynchronous: true
            cache: false
            smooth: root.smoothScalingEnabled && !root.pixelInspectionScaleReached
            mipmap: root.mipmapScalingEnabled
            fillMode: Image.Stretch

            Behavior on opacity {
                enabled: root.fadingImageSlot === 2 && !root.rapidBrowseMode
                NumberAnimation { duration: root.progressiveFadeDurationMs; easing.type: Easing.OutQuad }
            }

            onStatusChanged: {
                if (status === Image.Ready)
                    root.completeImageRequest(2)
                else if (status === Image.Error)
                    root.failImageRequest(2)
            }
        }

        Image {
            id: animatedPhoto

            anchors.fill: parent
            visible: root.animatedFrameReady
            source: root.animatedPlaybackActive && root.animationController
                ? root.animationController.frameSource : ""
            // The frame provider only returns an already decoded, shared image.
            // Synchronous lookup avoids a queue of obsolete frame requests.
            asynchronous: false
            cache: false
            smooth: root.smoothScalingEnabled && !root.pixelInspectionScaleReached
            mipmap: root.mipmapScalingEnabled
            fillMode: Image.Stretch

            onStatusChanged: {
                if (status === Image.Ready) {
                    if (root.animatedPlaybackActive)
                        root.releaseStaticImages()
                    root.imageReady()
                }
            }
        }

        // Native presentation only. Keep the surface itself lazy so ordinary
        // JPEG/PNG windows allocate no temporal presentation object. Once a
        // validated Motion Photo exists, C++ pulls an owned bounded RGBA frame
        // from MotionPhotoSession; QML never receives QVideoFrame, QVideoSink,
        // decoder handles or raw pixel buffers. The still image remains resident
        // underneath for instant pause/stop/error fallback.
        Loader {
            id: motionPhotoFrameLoader
            anchors.fill: parent
            z: 3

            // Keep every binding that reaches back into ImageViewport on the
            // Loader itself. The nested Component has its own creation context,
            // so its visual object remains self-contained.
            property var motionSession: root.motionPhotoSession
            property bool frameSmooth: root.smoothScalingEnabled && !root.pixelInspectionScaleReached

            active: motionSession && motionSession.available
            // The native surface paints transparently until its first valid
            // frame, so visibility does not need to inspect Loader.item. This
            // also keeps the Loader boundary statically type-safe for QML lint.
            visible: active && !root.animatedFrameReady

            onLoaded: {
                item.session = motionSession
                item.smooth = frameSmooth
            }
            onMotionSessionChanged: {
                if (item)
                    item.session = motionSession
            }
            onFrameSmoothChanged: {
                if (item)
                    item.smooth = frameSmooth
            }

            // Keep the C++ presentation type out of this always-loaded QML
            // compilation unit. The tiny host imports the generated Licasa QML
            // module only when a Motion Photo is actually active, which both
            // preserves ordinary-still startup and activates the C++ type
            // registrar before MotionPhotoFrameSurface is instantiated.
            source: active ? Qt.resolvedUrl("MotionPhotoFrameSurfaceHost.qml") : ""
        }
    }

    // Draw only the boundaries that cross the viewport. These are the cells
    // of the actual displayed raster, including an animation or video frame.
    Canvas {
        id: pixelGrid
        objectName: "pixelGrid"
        anchors.fill: parent
        z: 5
        visible: root.pixelGridVisible

        onPaint: {
            const ctx = getContext("2d")
            ctx.clearRect(0, 0, width, height)
            if (!root.pixelGridVisible)
                return

            const dpr = Math.max(1, root.devicePixelRatio)
            const left = Math.max(0, root.gridImageX)
            const right = Math.min(root.width, root.gridImageRight)
            const top = Math.max(0, root.gridImageY)
            const bottom = Math.min(root.height, root.gridImageBottom)
            if (left >= right || top >= bottom)
                return
            const firstX = Math.max(0, Math.ceil((left - root.gridImageX)
                / root.rasterCellWidth))
            const lastX = Math.min(root.inspectedRasterWidth, Math.floor(
                (right - root.gridImageX) / root.rasterCellWidth))
            const firstY = Math.max(0, Math.ceil((top - root.gridImageY)
                / root.rasterCellHeight))
            const lastY = Math.min(root.inspectedRasterHeight, Math.floor(
                (bottom - root.gridImageY) / root.rasterCellHeight))
            ctx.save()
            ctx.beginPath()
            ctx.rect(left, top, right - left, bottom - top)
            ctx.clip()
            ctx.lineWidth = 1 / dpr
            ctx.strokeStyle = "rgba(128, 128, 128, 0.8)"
            ctx.beginPath()
            for (let x = firstX; x <= lastX; ++x) {
                const boundary = root.gridImageX + x * root.rasterCellWidth
                const aligned = (Math.round(boundary * dpr) + 0.5) / dpr
                ctx.moveTo(aligned, top)
                ctx.lineTo(aligned, bottom)
            }
            for (let y = firstY; y <= lastY; ++y) {
                const boundary = root.gridImageY + y * root.rasterCellHeight
                const aligned = (Math.round(boundary * dpr) + 0.5) / dpr
                ctx.moveTo(left, aligned)
                ctx.lineTo(right, aligned)
            }
            ctx.stroke()
            ctx.restore()
        }

        onWidthChanged: requestPaint()
        onHeightChanged: requestPaint()
        onVisibleChanged: requestPaint()
        Connections {
            target: root
            function onGridImageXChanged() {
                pixelGrid.requestPaint()
                if (pointerLayer.containsMouse)
                    root.updateHoveredPixel(pointerLayer.mouseX, pointerLayer.mouseY)
            }
            function onGridImageYChanged() {
                pixelGrid.requestPaint()
                if (pointerLayer.containsMouse)
                    root.updateHoveredPixel(pointerLayer.mouseX, pointerLayer.mouseY)
            }
            function onRasterCellWidthChanged() {
                pixelGrid.requestPaint()
                if (pointerLayer.containsMouse)
                    root.updateHoveredPixel(pointerLayer.mouseX, pointerLayer.mouseY)
            }
            function onRasterCellHeightChanged() {
                pixelGrid.requestPaint()
                if (pointerLayer.containsMouse)
                    root.updateHoveredPixel(pointerLayer.mouseX, pointerLayer.mouseY)
            }
            function onDevicePixelRatioChanged() { pixelGrid.requestPaint() }
        }
    }

    Rectangle {
        objectName: "pixelCoordinateOverlay"
        property bool sampleCaptureHidden: false
        z: 9
        visible: root.pixelGridVisible && root.hoveredPixelX >= 0
            && root.hoveredPixelY >= 0 && root.sampledPixelColor
            && root.sampledPixelX === root.hoveredPixelX
            && root.sampledPixelY === root.hoveredPixelY
            && !root.presentationOnly && !sampleCaptureHidden
        x: root.hoverViewportX + width + 16 <= root.width
            ? root.hoverViewportX + 16
            : Math.max(8, root.hoverViewportX - width - 16)
        y: root.hoverViewportY + height + 16 <= root.height
            ? root.hoverViewportY + 16
            : Math.max(8, root.hoverViewportY - height - 16)
        width: pixelCoordinateText.implicitWidth + 16
        height: pixelCoordinateText.implicitHeight + 10
        radius: 5
        color: "#E6191B20"
        border.color: "#B0FFFFFF"
        border.width: 1

        Text {
            id: pixelCoordinateText
            anchors.centerIn: parent
            objectName: "pixelCoordinateText"
            text: root.inspectedPixelKind + " (" + root.hoveredPixelX
                + ", " + root.hoveredPixelY + ")  "
                + (root.sampledPixelColor && root.sampledPixelColor.alpha < 255
                    ? "RGBA(" + root.sampledPixelColor.red + ", "
                        + root.sampledPixelColor.green + ", "
                        + root.sampledPixelColor.blue + ", "
                        + root.sampledPixelColor.alpha + ")"
                    : "RGB(" + (root.sampledPixelColor ? root.sampledPixelColor.red : 0)
                        + ", " + (root.sampledPixelColor ? root.sampledPixelColor.green : 0)
                        + ", " + (root.sampledPixelColor ? root.sampledPixelColor.blue : 0)
                        + ")")
            color: "white"
            font.pixelSize: 12
        }
    }

    Rectangle {
        id: emptyState
        objectName: "emptyImageState"
        anchors.centerIn: parent
        readonly property bool compact: root.width < 320 || root.height < 200
        visible: !root.presentationOnly
            && (root.imageStatus === Image.Loading || root.imageStatus === Image.Error)
            && root.width >= 180 && root.height >= 110
        z: 20
        width: Math.min(420, Math.max(0, parent.width - 24))
        height: Math.min(parent.height - 24, compact ? 104 : 176)
        radius: 24
        color: Qt.rgba(18 / 255, 20 / 255, 24 / 255, 0.94)
        border.width: 1
        border.color: Qt.rgba(1, 1, 1, 0.16)
        antialiasing: true

        Column {
            id: emptyStateContent
            anchors.centerIn: parent
            spacing: emptyState.compact ? 8 : 14

            Text {
                objectName: "emptyStateTitle"
                Accessible.role: Accessible.StaticText
                Accessible.name: text
                anchors.horizontalCenter: parent.horizontalCenter
                color: "#f2f2f2"
                font.pixelSize: emptyState.compact ? 16 : 20
                font.weight: Font.DemiBold
                renderType: Text.NativeRendering
                horizontalAlignment: Text.AlignHCenter
                text: root.imageStatus === Image.Loading
                    ? qsTr("Opening image…")
                    : root.imageStatus === Image.Error
                        ? emptyState.compact ? qsTr("Open failed")
                                             : qsTr("That image could not be opened")
                        : ""
            }

            Text {
                anchors.horizontalCenter: parent.horizontalCenter
                visible: !emptyState.compact && root.imageStatus === Image.Error
                color: Qt.rgba(1, 1, 1, 0.68)
                font.pixelSize: 12
                renderType: Text.NativeRendering
                text: qsTr("Choose another local image file")
            }

            Rectangle {
                id: openImageButton
                objectName: "emptyStateOpenButton"
                anchors.horizontalCenter: parent.horizontalCenter
                visible: root.imageStatus !== Image.Loading
                width: 122
                height: 38
                radius: height / 2
                color: openButton.pressed ? "#2466D8" : openButton.containsMouse ? "#347CF2" : "#2A72E8"
                border.width: activeFocus ? 2 : 1
                border.color: activeFocus ? "#D8FFFFFF" : "#50FFFFFF"
                activeFocusOnTab: true

                Accessible.role: Accessible.Button
                Accessible.name: qsTr("Open image")
                Accessible.description: root.imageStatus === Image.Error
                    ? qsTr("That image could not be opened. Choose another local image file. Shortcut: Ctrl+O.")
                    : qsTr("Choose an image file to view. Shortcut: Ctrl+O.")
                Accessible.focusable: visible
                Accessible.focused: activeFocus
                Accessible.onPressAction: {
                    openImageButton.forceActiveFocus(Qt.OtherFocusReason)
                    root.openDialogRequested()
                }

                Keys.onPressed: function(event) {
                    if (event.key !== Qt.Key_Space && event.key !== Qt.Key_Return
                            && event.key !== Qt.Key_Enter)
                        return
                    if (!event.isAutoRepeat)
                        root.openDialogRequested()
                    event.accepted = true
                }

                Text {
                    anchors.centerIn: parent
                    text: qsTr("Open image")
                    color: "white"
                    font.pixelSize: 13
                    font.weight: Font.DemiBold
                    renderType: Text.NativeRendering
                }

                MouseArea {
                    id: openButton
                    anchors.fill: parent
                    hoverEnabled: true
                    cursorShape: Qt.PointingHandCursor
                    onPressed: openImageButton.forceActiveFocus()
                    onClicked: root.openDialogRequested()
                }
            }
        }

    }

    function normalizedWheelDelta(wheel) {
        // Precision touchpads commonly provide both delta types. Prefer the
        // pixel distance in that case; the angle delta can be so small that a
        // zoom step is effectively invisible.
        if (wheel.pixelDelta.y !== 0)
            return wheel.pixelDelta.y * 6.0

        if (wheel.angleDelta.y !== 0)
            return wheel.angleDelta.y

        return 0
    }

    function scrollsPhoto(wheel) {
        const fromTouchpad = root.wheelNamesItsDevice
            ? wheel.device && wheel.device.type === PointerDevice.TouchPad
            : wheel.phase !== Qt.NoScrollPhase
        return !root.touchpadScrollZooms && fromTouchpad
            && !(wheel.modifiers & Qt.ControlModifier)
    }

    function scrollDistance(wheel) {
        // X11: pixelDelta depends on the driver; a wheel step is always 15 pixels.
        return root.wheelNamesItsDevice
            ? Qt.point(wheel.angleDelta.x / 8, wheel.angleDelta.y / 8)
            : wheel.pixelDelta
    }

    function handleWheel(wheel, px, py) {
        if (root.imageStatus !== Image.Ready || root.interactionBlocked)
            return

        playbackClickTimer.stop()

        if (root.scrollsPhoto(wheel)) {
            root.scrollRequested(0, root.scrollDistance(wheel).y)
            wheel.accepted = true
            return
        }

        const rawDelta = root.normalizedWheelDelta(wheel)
        if (rawDelta === 0)
            return

        root.promoteFullResRequested()

        const sensitivity = root.fullScreenMode
            ? root.fullScreenWheelSensitivity
            : root.windowedWheelSensitivity
        const factor = ViewerMath.wheelFactor(
            sensitivity,
            rawDelta,
            root.maxWheelDeltaPerEvent
        )

        root.zoomRequested(factor, px, py)
        wheel.accepted = true
    }

    Item {
        id: wheelInputLayer

        x: root.renderedImageX
        y: root.renderedImageY
        width: Math.max(0, root.renderedImageRight - root.renderedImageX)
        height: Math.max(0, root.renderedImageBottom - root.renderedImageY)
        z: 11
        visible: root.imageStatus === Image.Ready
        enabled: visible && !root.interactionBlocked

        WheelHandler {
            id: imageWheelHandler

            target: null
            orientation: Qt.Vertical
            acceptedDevices: PointerDevice.Mouse | PointerDevice.TouchPad
            blocking: true

            onWheel: function(wheel) {
                const viewportPoint = wheelInputLayer.mapToItem(
                    root,
                    point.position.x,
                    point.position.y
                )
                root.handleWheel(wheel, viewportPoint.x, viewportPoint.y)
            }
        }

        // Each handler takes one direction of the same movement.
        WheelHandler {
            target: null
            orientation: Qt.Horizontal
            enabled: !root.touchpadScrollZooms
            acceptedDevices: PointerDevice.Mouse | PointerDevice.TouchPad

            onWheel: function(wheel) {
                if (root.scrollsPhoto(wheel))
                    root.scrollRequested(root.scrollDistance(wheel).x, 0)
            }
        }
    }

    MouseArea {
        id: pointerLayer
        objectName: "imagePointerLayer"
        anchors.fill: parent
        z: 10
        acceptedButtons: Qt.LeftButton
        hoverEnabled: true
        preventStealing: true
        enabled: !root.interactionBlocked

        readonly property bool hoverOnImage:
            containsMouse
            && root.imageStatus === Image.Ready
            && root.pointHitsImage(mouseX, mouseY)

        property real lastX: 0
        property real lastY: 0
        property point pressPosition: Qt.point(0, 0)
        property bool dragged: false
        property bool pressedOnImage: false

        cursorShape: root.fullScreenMode
            ? ((hoverOnImage && pressed)
                ? Qt.ClosedHandCursor
                : ((hoverOnImage && root.imageStatus === Image.Ready) ? Qt.OpenHandCursor : Qt.ArrowCursor))
            : ((containsMouse && root.imageStatus === Image.Ready)
                ? (pressed ? Qt.ClosedHandCursor : Qt.OpenHandCursor)
                : Qt.ArrowCursor)

        onPressed: function(mouse) {
            root.updateHoveredPixel(mouse.x, mouse.y)
            pressPosition = Qt.point(mouse.x, mouse.y)
            lastX = mouse.x
            lastY = mouse.y
            dragged = false
            pressedOnImage = root.imageStatus === Image.Ready
                && root.pointHitsImage(mouse.x, mouse.y)
            if (root.imageStatus !== Image.Ready)
                return

            // Playback intent must not enqueue a still-image promotion that
            // closes its own admission gate before the single-click timer fires.
            if (!root.floatingPlaybackEnabled)
                root.promoteFullResRequested()
            root.cancelZoomAnimationRequested()

            if (pressedOnImage && !root.fullScreenMode && !root.windowedInspectionMode
                    && !root.floatingPlaybackEnabled && !root.windowMoveStartsOnDrag)
                root.windowMoveStarted()
        }

        onPositionChanged: function(mouse) {
            root.updateHoveredPixel(mouse.x, mouse.y)
            if (root.imageStatus !== Image.Ready || !pressed || !pressedOnImage)
                return

            if (Math.abs(mouse.x - pressPosition.x) >= root.pointerStyleHints.startDragDistance
                    || Math.abs(mouse.y - pressPosition.y) >= root.pointerStyleHints.startDragDistance) {
                if (!dragged && !root.fullScreenMode && !root.windowedInspectionMode
                        && (root.floatingPlaybackEnabled || root.windowMoveStartsOnDrag))
                    root.windowMoveStarted()
                dragged = true
                playbackClickTimer.stop()
            }

            if (!root.fullScreenMode && !root.windowedInspectionMode) {
                root.windowMoveUpdated()
                return
            }

            // A hand moves a little during a click. A fitted photo stays put until it is
            // dragged, or leaving full screen with a double-click would count as a move.
            if (dragged || !root.viewFitted) {
                if (root.viewFitted)
                    root.disableFitModeRequested()
                root.panRequested(mouse.x - lastX, mouse.y - lastY)
            }
            lastX = mouse.x
            lastY = mouse.y
        }

        onContainsMouseChanged: {
            if (!containsMouse) {
                root.hoveredPixelX = -1
                root.hoveredPixelY = -1
            }
        }

        onReleased: {
            if (root.fullScreenMode || root.windowedInspectionMode)
                root.clampPanRequested()
            else
                root.windowMoveFinished()
        }

        onCanceled: {
            playbackClickTimer.stop()
            if (root.fullScreenMode || root.windowedInspectionMode)
                root.clampPanRequested()
            else
                root.windowMoveFinished()
        }

        onClicked: function(mouse) {
            if (pressedOnImage && !dragged && !root.fullScreenMode && root.floatingPlaybackEnabled
                    && root.playbackInteractionEnabled && root.imageStatus === Image.Ready
                    && root.pointHitsImage(mouse.x, mouse.y))
                playbackClickTimer.restart()
        }

        onDoubleClicked: function(mouse) {
            playbackClickTimer.stop()
            if (root.imageStatus !== Image.Ready
                    || !root.pointHitsImage(mouse.x, mouse.y))
                return

            if (root.fullScreenMode) {
                root.exitFullscreenToImageRequested()
                return
            }

            root.enterFullscreenRequested()
        }
    }

    DropArea {
        anchors.fill: parent

        onDropped: function(drop) {
            if (drop.hasUrls && drop.urls.length > 0) {
                const u = drop.urls[0]
                if (root.acceptsDroppedUrl(u)) {
                    root.openUrlRequested(u)
                    drop.acceptProposedAction()
                }
            }
        }
    }
}
