.pragma library
// What one viewer window asks the image provider for: the request URL, the
// decode size of a preview and whether its decodes may overlap. Read-only
// functions of the viewer's state; ViewerLoadCoordinator.qml does the loading.
.import "FileUrls.js" as FileUrls

function providerUrl(viewer) {
    if (!FileUrls.isLocal(viewer.currentImageUrl))
        return ""

    const original = viewer.compareOriginal
    const activeExposure = original ? 0.0 : viewer.editorExposure
    const activeContrast = original ? 0.0 : viewer.editorContrast
    const activeHighlights = original ? 0.0 : viewer.editorHighlights
    const activeShadows = original ? 0.0 : viewer.editorShadows
    const activeSaturation = original ? 0.0 : viewer.editorSaturation
    const activeVibrance = original ? 0.0 : viewer.editorVibrance
    const activeWarmth = original ? 0.0 : viewer.editorWarmth
    const activeTint = original ? 0.0 : viewer.editorTint
    const activeBlur = original ? 0.0 : viewer.editorBlur
    const activeSharpen = original ? 0.0 : viewer.editorSharpen
    const activeVignette = original ? 0.0 : viewer.editorVignette
    const activeQuarterTurns = viewer.effectiveEditorQuarterTurns()
    const activeFlipH = original ? false : viewer.editorFlipHorizontal
    const activeFlipV = original ? false : viewer.editorFlipVertical

    return "image://licasa/"
        + viewer.imageRevision
        + "/"
        + encodeURIComponent(FileUrls.localPath(viewer.currentImageUrl))
        + "?b=" + activeExposure.toFixed(4)
        + "&c=" + activeContrast.toFixed(4)
        + "&hi=" + activeHighlights.toFixed(4)
        + "&sh=" + activeShadows.toFixed(4)
        + "&s=" + activeSaturation.toFixed(4)
        + "&vib=" + activeVibrance.toFixed(4)
        + "&w=" + activeWarmth.toFixed(4)
        + "&t=" + activeTint.toFixed(4)
        + "&blur=" + activeBlur.toFixed(4)
        + "&sharp=" + activeSharpen.toFixed(4)
        + "&vig=" + activeVignette.toFixed(4)
        + "&r=" + activeQuarterTurns
        + "&fh=" + viewer.boolFlag(activeFlipH)
        + "&fv=" + viewer.boolFlag(activeFlipV)
        + "&cx=" + viewer.effectiveEditorCropX().toFixed(6)
        + "&cy=" + viewer.effectiveEditorCropY().toFixed(6)
        + "&cw=" + viewer.effectiveEditorCropWidth().toFixed(6)
        + "&ch=" + viewer.effectiveEditorCropHeight().toFixed(6)
        + "&cm=" + viewer.boolFlag(viewer.colorManagedRenderingEnabled)
        + "&ew=" + viewer.editorComputeWarmupRevision
}

// The decode width or height for a preview of this viewport width or height.
// A tight crop needs more source pixels; maxPreviewDecodeExtent bounds it.
function previewExtent(viewer, viewportExtent) {
    const cropBoost = 1.0 / Math.max(
        0.05,
        Math.min(viewer.effectiveEditorCropWidth(), viewer.effectiveEditorCropHeight())
    )
    return Math.min(viewer.maxPreviewDecodeExtent, Math.max(1, Math.ceil(
        viewportExtent * viewer.effectiveDpr() * viewer.previewOverscanFactor * cropBoost)))
}

// While browsing quickly, previews are held to about two megapixels.
function burstSize(width, height) {
    const scale = Math.min(1, Math.sqrt(2000000 / (width * height)))
    return Qt.size(Math.max(1, Math.floor(width * scale)),
                   Math.max(1, Math.floor(height * scale)))
}

function shouldUsePreview(viewer) {
    if (viewer.naturalImageSize.width <= 0 || viewer.naturalImageSize.height <= 0)
        return true

    return viewer.naturalImageSize.width > viewer.previewSourceWidth() * viewer.previewTriggerRatio
        || viewer.naturalImageSize.height > viewer.previewSourceHeight() * viewer.previewTriggerRatio
}

function isLargeTiff(viewer) {
    const name = FileUrls.fileName(viewer.residentImageUrl).toLowerCase()
    return (name.endsWith(".tif") || name.endsWith(".tiff"))
        && viewer.currentImageMegapixels() >= 25
}

function isLargeJpeg(viewer) {
    const name = FileUrls.fileName(viewer.residentImageUrl).toLowerCase()
    return (name.endsWith(".jpg") || name.endsWith(".jpeg"))
        && viewer.currentImageMegapixels() >= 50
}

// Whether the preview and the full decode are worth running side by side.
function parallelOpeningWorthwhile(viewer) {
    if (FileUrls.previewFirstFullResolution(viewer.residentImageUrl,
            viewer.naturalImageSize.width * viewer.naturalImageSize.height, viewer.reusableWebpBase))
        return false
    const name = FileUrls.fileName(viewer.residentImageUrl).toLowerCase()
    const dot = name.lastIndexOf(".")
    const extension = dot >= 0 ? name.substring(dot + 1) : ""
    // A very large JPEG full read can compete with the next arrow's preview.
    if (isLargeJpeg(viewer))
        return false
    // A full-native-raster preview makes two large codec jobs compete for
    // CPU and memory. These codecs overlap only with an embedded preview
    // large enough for the current viewport.
    if (extension === "avif" || extension === "avifs"
            || extension === "heic" || extension === "heif"
            || extension === "hif" || extension === "heics"
            || extension === "heifs" || extension === "jxl")
        return viewer.rawEmbeddedPreviewSize.width >= viewer.previewSourceWidth()
            && viewer.rawEmbeddedPreviewSize.height >= viewer.previewSourceHeight()
    if (extension === "tif" || extension === "tiff")
        return false
    return true
}
