import QtQuick
import QtTest
import "../qml/components"
import "../qml"
import "support"

// The image viewport.
Item {
    id: visualRoot
    width: 640
    height: 480

    ControlsTestCase {
        name: "ControlsViewport"

        Component {
            id: animatedViewportComponent

            ImageViewport {
                width: 640
                height: 480
                fullScreenMode: true
                fullscreenBackdropOpacity: 0.7
                transparencyCheckerboardEnabled: false
                transparencyCheckerboardOpacity: 0.7
                windowedTransparencyCheckerboardEnabled: false
                windowedTransparencyOpacity: 0.7
                hasImage: imageStatus === Image.Ready
                imageX: 160
                imageY: 120
                imageWidth: 320
                imageHeight: 240
                currentScale: 1.0
                providerSource: Qt.resolvedUrl(
                    "test-assets/animated/gif/standard-transparent-320x240.gif"
                ).toString()
                previewPhase: false
                rawFastPhase: false
                rawPreviewFirst: false
                previewSourceWidth: 640
                previewSourceHeight: 480
                animatedSource: Qt.resolvedUrl(
                    "test-assets/animated/gif/standard-transparent-320x240.gif"
                )
                animatedPlaybackActive: true
                Component.onCompleted: {
                    animationController = testAnimationService.createController(this)
                    animationController.source = animatedSource
                    animationController.active = true
                }
                animationSpeed: 1.0
                smoothScalingEnabled: true
                mipmapScalingEnabled: true
                pixelAlignedRenderingEnabled: true
                devicePixelRatio: 1.0
                fullScreenWheelSensitivity: 1.0015
                windowedWheelSensitivity: 1.0009
                maxWheelDeltaPerEvent: 120
                interactionBlocked: false
            }
        }

        function test_imageViewportFileDrop_data() {
            return [
                { tag: "supported first URL", files: ["licasa.png", "unsupported.txt"], accepted: true },
                { tag: "unsupported first URL", files: ["unsupported.txt", "licasa.png"], accepted: false },
                { tag: "plain text", files: [], accepted: false }
            ]
        }

        function test_imageViewportFileDrop(data) {
            const viewport = createTemporaryObject(imageViewportComponent, visualRoot)
            verify(viewport)
            const spy = createTemporaryObject(signalSpyComponent, viewport, {
                target: viewport, signalName: "openUrlRequested"
            })
            verify(spy.valid)

            const urls = data.files.map(name => Qt.resolvedUrl("../assets/" + name))
            compare(testDrop.send(viewport, urls), data.accepted)
            compare(spy.count, data.accepted ? 1 : 0)
            if (data.accepted)
                compare(spy.signalArguments[0][0].toString(), urls[0].toString())
        }

        function test_failedFullResolutionRequestKeepsReadyPreview() {
            const viewport = createControl(imageViewportComponent)
            tryCompare(viewport, "imageStatus", Image.Ready, 5000)
            const failureSpy = createSpy(viewport, "imageRequestFailed")

            viewport.providerSource = "file:///no-such-licasa-image.png"
            tryCompare(failureSpy, "count", 1, 5000)
            compare(viewport.imageStatus, Image.Ready)
            compare(viewport.decodePending, false)
        }

        function test_floatingImageFillsNativeBoundsDuringResize() {
            const viewport = createControl(imageViewportComponent)
            const imageStage = findChild(viewport, "imageStage")
            verify(imageStage)

            viewport.width = 401
            viewport.height = 301
            viewport.currentScale = 0.5
            compare(imageStage.x, 0)
            compare(imageStage.y, 0)
            compare(imageStage.width, 401)
            compare(imageStage.height, 301)
            compare(imageStage.scale, 1)
            compare(viewport.inputRegion.width, 401)
            compare(viewport.inputRegion.height, 301)
            compare(viewport.pointHitsImage(400, 300), true)
            compare(viewport.pointHitsImage(402, 300), false)

            viewport.fullScreenMode = true
            compare(imageStage.width, 1240)
            compare(imageStage.height, 1248)
            compare(imageStage.scale, 0.5)
        }

        function test_pixelGridFollowsTheDisplayedRaster() {
            const viewport = createControl(imageViewportComponent)
            tryCompare(viewport, "imageStatus", Image.Ready, 5000)
            viewport.rasterPixelZoomEnabled = true
            viewport.fullScreenMode = true
            viewport.imageX = -35
            viewport.imageY = -15

            const grid = findChild(viewport, "pixelGrid")
            verify(grid)
            const thresholdScale = Math.max(
                24 * viewport.inspectedRasterWidth / viewport.imageWidth,
                24 * viewport.inspectedRasterHeight / viewport.imageHeight)
            viewport.currentScale = thresholdScale * 0.9
            compare(viewport.pixelGridVisible, false)
            viewport.currentScale = thresholdScale * 1.1
            tryCompare(viewport, "pixelGridVisible", true, 5000)
            compare(grid.visible, true)
            verify(viewport.rasterCellWidth * viewport.devicePixelRatio >= 24)
            verify(viewport.rasterCellHeight * viewport.devicePixelRatio >= 24)

            const sampleSpy = createSpy(viewport, "pixelSampleRequested")
            mouseMove(viewport, 40, 40)
            mouseMove(viewport, 41, 41)
            const pointer = findChild(viewport, "imagePointerLayer")
            verify(pointer)
            verify(viewport.hoveredPixelX >= 0)
            verify(viewport.hoveredPixelY >= 0)
            tryCompare(sampleSpy, "count", 1, 5000)
            verify(sampleSpy.signalArguments[0][0] >= 0)
            verify(sampleSpy.signalArguments[0][0] < viewport.width)
            verify(sampleSpy.signalArguments[0][1] >= 0)
            verify(sampleSpy.signalArguments[0][1] < viewport.height)
            compare(sampleSpy.signalArguments[0][2], viewport.hoveredPixelX)
            compare(sampleSpy.signalArguments[0][3], viewport.hoveredPixelY)

            const readout = findChild(viewport, "pixelCoordinateText")
            verify(readout)
            viewport.sampledPixelX = viewport.hoveredPixelX
            viewport.sampledPixelY = viewport.hoveredPixelY
            viewport.sampledPixelColor = { red: 12, green: 34, blue: 56, alpha: 255 }
            compare(readout.text, "Preview pixel (" + viewport.hoveredPixelX + ", "
                    + viewport.hoveredPixelY + ")  RGB(12, 34, 56)")
            viewport.sampledPixelColor = { red: 12, green: 34, blue: 56, alpha: 128 }
            compare(readout.text, "Preview pixel (" + viewport.hoveredPixelX + ", "
                    + viewport.hoveredPixelY + ")  RGBA(12, 34, 56, 128)")

            mouseMove(viewport, 80, 40)
            tryCompare(sampleSpy, "count", 2, 5000)
            compare(sampleSpy.signalArguments[1][2], viewport.hoveredPixelX)
            compare(sampleSpy.signalArguments[1][3], viewport.hoveredPixelY)

            viewport.fullScreenMode = false
            viewport.windowedInspectionMode = true
            compare(viewport.renderedImageX, -35)
            compare(viewport.renderedImageY, -15)
            compare(findChild(viewport, "imageStage").scale, thresholdScale * 1.1)
            tryCompare(viewport, "imageStatus", Image.Ready, 5000)
            const panSpy = createSpy(viewport, "panRequested")
            mouseDrag(viewport, 80, 80, 40, 20, Qt.LeftButton)
            verify(panSpy.count > 0)
        }

        function test_pixelGridTracksPreviewToFullResolution() {
            const viewport = createControl(imageViewportComponent)
            tryCompare(viewport, "imageStatus", Image.Ready, 5000)
            viewport.rasterPixelZoomEnabled = true
            viewport.fullScreenMode = true
            const previewWidth = viewport.inspectedRasterWidth
            compare(viewport.inspectedPixelKind, "Preview pixel")

            viewport.previewPhase = false
            tryVerify(function() {
                return viewport.imageStatus === Image.Ready
                    && viewport.activeRequestKey.indexOf("licasa_stage=full") >= 0
            }, 5000)
            compare(viewport.inspectedPixelKind, "Pixel")
            verify(viewport.inspectedRasterWidth >= previewWidth)
            viewport.currentScale = Math.max(
                24 * viewport.inspectedRasterWidth / viewport.imageWidth,
                24 * viewport.inspectedRasterHeight / viewport.imageHeight) * 1.1
            tryCompare(viewport, "pixelGridVisible", true, 5000)
        }

        function test_pixelGridThresholdKeepsTheCurrentImageVisible() {
            const viewport = createControl(imageViewportComponent)
            tryCompare(viewport, "imageStatus", Image.Ready, 5000)
            viewport.rasterPixelZoomEnabled = true
            viewport.fullScreenMode = true
            const thresholdScale = Math.max(
                24 * viewport.inspectedRasterWidth / viewport.imageWidth,
                24 * viewport.inspectedRasterHeight / viewport.imageHeight)
            viewport.currentScale = thresholdScale * 0.9
            tryCompare(viewport, "imageStatus", Image.Ready, 5000)
            const statusSpy = createSpy(viewport, "imageStatusChanged")
            const emptyState = findChild(viewport, "emptyImageState")
            const imageStage = findChild(viewport, "imageStage")
            const displayedImage = viewport.activeImage
            const displayedSource = viewport.activeRequestKey
            const initialMipmap = displayedImage.mipmap

            viewport.currentScale = thresholdScale * 1.1
            compare(viewport.imageStatus, Image.Ready)
            compare(imageStage.visible, true)
            compare(emptyState.visible, false)
            compare(viewport.activeImage, displayedImage)
            compare(viewport.activeRequestKey, displayedSource)
            compare(displayedImage.mipmap, initialMipmap)
            compare(displayedImage.smooth, false)
            wait(100)
            compare(statusSpy.count, 0)
            compare(viewport.pixelGridVisible, true)

            viewport.currentScale = thresholdScale * 0.9
            compare(viewport.imageStatus, Image.Ready)
            compare(imageStage.visible, true)
            compare(emptyState.visible, false)
            compare(viewport.activeImage, displayedImage)
            compare(viewport.activeRequestKey, displayedSource)
            compare(displayedImage.mipmap, initialMipmap)
            compare(displayedImage.smooth, viewport.smoothScalingEnabled)
            wait(100)
            compare(statusSpy.count, 0)
        }

        function test_imageLoaderRetainsReadyFrameDuringFullResolutionSwap() {
            const viewport = createControl(imageViewportComponent)
            tryCompare(viewport, "imageStatus", Image.Ready, 5000)
            const previewSlot = viewport.activeImageSlot
            verify(previewSlot >= 0)

            viewport.previewPhase = false

            // The ready preview remains active while the other slot decodes.
            compare(viewport.imageStatus, Image.Ready)
            compare(viewport.activeImageSlot, previewSlot)
            tryVerify(function() {
                return viewport.activeImageSlot !== previewSlot
            }, 5000)
            compare(viewport.imageStatus, Image.Ready)
        }

        function test_readyReplacementFadesOldImageOverFullyDrawnNewImage() {
            const viewport = createTemporaryObject(imageViewportComponent, visualRoot, {
                "providerSource": ""
            })
            verify(viewport)
            const oldImage = findChild(viewport, "staticImageA")
            const newImage = findChild(viewport, "staticImageB")
            verify(oldImage)
            verify(newImage)

            wait(0)
            const source = Qt.resolvedUrl("../assets/licasa.png")
            oldImage.source = source
            newImage.source = source
            tryCompare(oldImage, "status", Image.Ready, 5000)
            tryCompare(newImage, "status", Image.Ready, 5000)

            viewport.activeImageSlot = 0
            viewport.pendingImageSlot = 1
            viewport.completeImageRequest(1)
            compare(viewport.imageStatus, Image.Ready)
            compare(viewport.activeImageSlot, 1)
            compare(viewport.fadingImageSlot, 0)
            compare(oldImage.visible, true)
            compare(newImage.visible, true)
            compare(newImage.opacity, 1)
            verify(oldImage.z > newImage.z)

            wait(40)
            verify(oldImage.opacity > 0 && oldImage.opacity < 1)
            compare(newImage.opacity, 1)
            tryCompare(viewport, "fadingImageSlot", -1, 500)
            compare(oldImage.visible, false)
            compare(String(oldImage.source), "")
        }

        function test_outgoingImageKeepsItsBoundsWhenNextPhotoHasAnotherFit() {
            const viewport = createTemporaryObject(imageViewportComponent, visualRoot, {
                "providerSource": "",
                "fullScreenMode": true,
                "imageX": 80,
                "imageY": 40,
                "imageWidth": 1000,
                "imageHeight": 600,
                "currentScale": 0.2
            })
            verify(viewport)
            const oldImage = findChild(viewport, "staticImageA")
            const newImage = findChild(viewport, "staticImageB")
            wait(0)
            const source = Qt.resolvedUrl("../assets/licasa.png")
            oldImage.source = source
            newImage.source = source
            tryCompare(oldImage, "status", Image.Ready, 5000)
            tryCompare(newImage, "status", Image.Ready, 5000)

            viewport.activeImageSlot = 0
            viewport.pendingImageSlot = 1
            viewport.completeImageRequest(1)
            viewport.imageX = 40
            viewport.imageY = 30
            viewport.imageWidth = 3000
            viewport.imageHeight = 1000
            viewport.currentScale = 0.08

            const oldPosition = oldImage.mapToItem(viewport, 0, 0)
            const newPosition = newImage.mapToItem(viewport, 0, 0)
            fuzzyCompare(oldPosition.x, 80, 0.01)
            fuzzyCompare(oldPosition.y, 40, 0.01)
            fuzzyCompare(oldImage.width * viewport.currentScale, 200, 0.01)
            fuzzyCompare(oldImage.height * viewport.currentScale, 120, 0.01)
            fuzzyCompare(newPosition.x, 40, 0.01)
            fuzzyCompare(newPosition.y, 30, 0.01)
            fuzzyCompare(newImage.width * viewport.currentScale, 240, 0.01)
            fuzzyCompare(newImage.height * viewport.currentScale, 80, 0.01)
        }

        function test_outgoingRasterOfTheSameFrameMovesWithTheStage_data() {
            return [
                { tag: "warm-up reload", revision: 1, query: "r=0&cw=1.000000&ew=1", moves: true },
                { tag: "full detail", revision: 1, query: "r=0&cw=1.000000&ew=0&licasa_stage=full",
                  moves: true },
                { tag: "another crop", revision: 1, query: "r=0&cw=0.500000&ew=0", moves: false },
                { tag: "rotated", revision: 1, query: "r=1&cw=1.000000&ew=0", moves: false },
                { tag: "reloaded file", revision: 2, query: "r=0&cw=1.000000&ew=0", moves: false }
            ]
        }

        // A panel opening or a zoom moves the stage while a reload fades in.
        // The same picture in the same frame must not stay behind as a double.
        function test_outgoingRasterOfTheSameFrameMovesWithTheStage(data) {
            const viewport = createTemporaryObject(imageViewportComponent, visualRoot, {
                "providerSource": "",
                "fullScreenMode": true,
                "imageX": 80,
                "imageY": 40,
                "imageWidth": 1000,
                "imageHeight": 600,
                "currentScale": 0.2
            })
            verify(viewport)
            const oldImage = findChild(viewport, "staticImageA")
            const newImage = findChild(viewport, "staticImageB")
            wait(0)
            const file = String(Qt.resolvedUrl("../assets/licasa.png")).replace("file://", "")
            const path = "/" + encodeURIComponent(file) + "?"
            oldImage.source = "image://licasa/1" + path + "r=0&cw=1.000000&ew=0"
            newImage.source = "image://licasa/" + data.revision + path + data.query
            tryCompare(oldImage, "status", Image.Ready, 5000)
            tryCompare(newImage, "status", Image.Ready, 5000)

            viewport.activeImageSlot = 0
            viewport.pendingImageSlot = 1
            viewport.completeImageRequest(1)
            compare(viewport.fadingImageSlot, 0)
            viewport.imageX = 200
            viewport.imageY = 90
            viewport.currentScale = 0.15

            const oldPosition = oldImage.mapToItem(viewport, 0, 0)
            fuzzyCompare(oldPosition.x, data.moves ? 200 : 80, 0.01)
            fuzzyCompare(oldPosition.y, data.moves ? 90 : 40, 0.01)
            fuzzyCompare(oldImage.width * viewport.currentScale, data.moves ? 150 : 200, 0.01)
            fuzzyCompare(oldImage.height * viewport.currentScale, data.moves ? 90 : 120, 0.01)
        }

        function test_rapidReplacementKeepsTheCurrentImageVisible() {
            const viewport = createTemporaryObject(imageViewportComponent, visualRoot, {
                "providerSource": ""
            })
            verify(viewport)
            const firstImage = findChild(viewport, "staticImageA")
            const secondImage = findChild(viewport, "staticImageB")
            wait(0)
            const source = Qt.resolvedUrl("../assets/licasa.png")
            firstImage.source = source
            secondImage.source = source
            tryCompare(firstImage, "status", Image.Ready, 5000)
            tryCompare(secondImage, "status", Image.Ready, 5000)

            viewport.activeImageSlot = 0
            viewport.pendingImageSlot = 1
            viewport.completeImageRequest(1)
            compare(viewport.fadingImageSlot, 0)

            viewport.sourceOverride = source
            viewport.requestCurrentImage()
            compare(viewport.fadingImageSlot, -1)
            compare(viewport.activeImageSlot, 1)
            compare(secondImage.visible, true)
            compare(secondImage.opacity, 1)
            compare(String(firstImage.source), String(source))
        }

        function test_oldDecodeCannotReplacePhotoAfterNavigation() {
            const viewport = createTemporaryObject(imageViewportComponent, visualRoot, {
                "providerSource": ""
            })
            verify(viewport)
            const oldImage = findChild(viewport, "staticImageA")
            wait(0)
            oldImage.source = Qt.resolvedUrl("../assets/licasa.png")
            tryCompare(oldImage, "status", Image.Ready, 5000)
            viewport.activeImageSlot = 0
            viewport.pendingImageSlot = 1
            viewport.pendingRequestKey = "image://licasa/previous-photo"

            viewport.sourceOverride = Qt.resolvedUrl("../assets/licasa-128x128.png")
            viewport.completeImageRequest(1)

            compare(viewport.activeImageSlot, 0)
            compare(viewport.pendingImageSlot, -1)
            compare(viewport.imageStatus, Image.Ready)
            compare(oldImage.visible, true)
        }

        function test_alreadyDecodedReplacementCompletesWithoutStatusChange() {
            const viewport = createTemporaryObject(imageViewportComponent, visualRoot, {
                "providerSource": ""
            })
            verify(viewport)
            const image = findChild(viewport, "staticImageA")
            wait(0)
            const source = Qt.resolvedUrl("../assets/licasa.png")
            image.source = source
            tryCompare(image, "status", Image.Ready, 5000)

            viewport.sourceOverride = source
            viewport.requestCurrentImage()
            compare(viewport.activeImageSlot, 0)
            compare(viewport.imageStatus, Image.Ready)
            compare(viewport.pendingImageSlot, -1)
        }

        function test_alreadyFailedPreviewStartsFallbackWithoutErrorFrame() {
            const viewport = createTemporaryObject(imageViewportComponent, visualRoot, {
                "providerSource": ""
            })
            verify(viewport)
            const image = findChild(viewport, "staticImageA")
            const unavailable = "file:///no-such-licasa-preview.png"
            const fallback = Qt.resolvedUrl("../assets/licasa.png")
            wait(0)
            image.source = unavailable
            tryCompare(image, "status", Image.Error, 5000)

            const failureSpy = createSpy(viewport, "imageRequestFailed")
            viewport.imageRequestFailed.connect(function() { viewport.sourceOverride = fallback })
            viewport.providerSource = unavailable
            viewport.sourceOverride = unavailable
            viewport.requestCurrentImage()

            compare(failureSpy.count, 1)
            compare(viewport.pendingImageSlot, -1)
            compare(viewport.imageStatus, Image.Loading)
            tryCompare(viewport, "imageStatus", Image.Ready, 5000)
        }

        function test_failedPreviewGeometryChangeEndsLoading() {
            const viewport = createTemporaryObject(imageViewportComponent, visualRoot, {
                "providerSource": "",
                "previewPhase": true
            })
            verify(viewport)
            wait(0)
            const failureSpy = createSpy(viewport, "imageRequestFailed")
            // Revealing a failed opening can change its viewport geometry without
            // scheduling another image. A changed key alone is not replacement work.
            viewport.imageRequestFailed.connect(function() {
                viewport.previewSourceWidth += 1
            })
            viewport.providerSource = "file:///no-such-licasa-preview-geometry.png"
            tryCompare(failureSpy, "count", 1, 5000)
            compare(viewport.pendingImageSlot, -1)
            compare(viewport.decodePending, false)
            compare(viewport.imageStatus, Image.Error)
        }

        function test_parallelFullImageWaitsForPreviewThenPromotes() {
            const viewport = createTemporaryObject(imageViewportComponent, visualRoot, {
                "parallelFullResolutionEnabled": true
            })
            verify(viewport)
            tryCompare(viewport, "imageStatus", Image.Ready, 5000)
            verify(viewport.speculativeFullKey.indexOf("licasa_parallel=full") >= 0)
            verify(viewport.activeImageSlot !== 2)

            viewport.previewPhase = false
            tryCompare(viewport, "activeImageSlot", 2, 5000)
            compare(viewport.imageStatus, Image.Ready)
            verify(viewport.activeRequestKey.indexOf("licasa_parallel=full") >= 0)
            viewport.releaseStaticImages()
            compare(viewport.speculativeFullKey, "")
        }

        function test_floatingPlaybackSingleAndDoubleClicks() {
            const viewport = createControl(imageViewportComponent)
            viewport.floatingPlaybackEnabled = true
            tryCompare(viewport, "imageStatus", Image.Ready, 5000)
            const toggle = createSpy(viewport, "playbackToggleRequested")
            const fullscreen = createSpy(viewport, "enterFullscreenRequested")
            mouseClick(viewport, 100, 100, Qt.LeftButton)
            compare(toggle.count, 0)
            tryCompare(toggle, "count", 1, Qt.styleHints.mouseDoubleClickInterval + 500)
            mouseClick(viewport, 100, 100, Qt.LeftButton)
            tryCompare(toggle, "count", 2, Qt.styleHints.mouseDoubleClickInterval + 500)
            mouseDoubleClickSequence(viewport, 100, 100, Qt.LeftButton)
            compare(fullscreen.count, 1)
            wait(Qt.styleHints.mouseDoubleClickInterval + 50)
            compare(toggle.count, 2)
        }

        function test_floatingPlaybackIgnoresDragAndCancelledIntent() {
            const viewport = createControl(imageViewportComponent)
            viewport.floatingPlaybackEnabled = true
            tryCompare(viewport, "imageStatus", Image.Ready, 5000)
            const toggle = createSpy(viewport, "playbackToggleRequested")
            const move = createSpy(viewport, "windowMoveStarted")
            mouseDrag(viewport, 80, 80, 60, 20, Qt.LeftButton)
            compare(move.count, 1)
            wait(Qt.styleHints.mouseDoubleClickInterval + 50)
            compare(toggle.count, 0)
            mouseClick(viewport, 100, 100, Qt.LeftButton)
            viewport.playbackInteractionEnabled = false
            wait(Qt.styleHints.mouseDoubleClickInterval + 50)
            compare(toggle.count, 0)
            viewport.playbackInteractionEnabled = true
            mouseClick(viewport, 100, 100, Qt.LeftButton)
            viewport.fullScreenMode = true
            wait(Qt.styleHints.mouseDoubleClickInterval + 50)
            compare(toggle.count, 0)
            viewport.fullScreenMode = false
            viewport.floatingPlaybackEnabled = false
            mouseClick(viewport, 100, 100, Qt.LeftButton)
            wait(Qt.styleHints.mouseDoubleClickInterval + 50)
            compare(toggle.count, 0)
        }

        function test_windowMoveStartsOnlyOnceThePictureIsDragged() {
            const viewport = createControl(imageViewportComponent)
            tryCompare(viewport, "imageStatus", Image.Ready, 5000)
            const move = createSpy(viewport, "windowMoveStarted")
            const fullscreen = createSpy(viewport, "enterFullscreenRequested")
            // Where the release comes back, the move still starts with the press.
            mousePress(viewport, 80, 80, Qt.LeftButton)
            compare(move.count, 1)
            mouseRelease(viewport, 80, 80, Qt.LeftButton)

            // Wayland keeps the release, so only a real drag may start one there.
            viewport.windowMoveStartsOnDrag = true
            move.clear()
            wait(Qt.styleHints.mouseDoubleClickInterval + 50)
            mouseClick(viewport, 100, 100, Qt.LeftButton)
            wait(Qt.styleHints.mouseDoubleClickInterval + 50)
            mouseDoubleClickSequence(viewport, 100, 100, Qt.LeftButton)
            compare(fullscreen.count, 1)
            compare(move.count, 0)
            mouseDrag(viewport, 80, 80, 60, 20, Qt.LeftButton)
            compare(move.count, 1)

            // Pixel inspection pans the picture, motion photos included.
            viewport.windowedInspectionMode = true
            viewport.floatingPlaybackEnabled = true
            mouseDrag(viewport, 80, 80, 60, 20, Qt.LeftButton)
            compare(move.count, 1)
        }

        // A hand is never quite still, so a click or double-click may travel a little.
        function test_fittedPhotoMovesOnlyOnceItIsDragged() {
            const viewport = createControl(imageViewportComponent)
            tryCompare(viewport, "imageStatus", Image.Ready, 5000)
            viewport.fullScreenMode = true
            viewport.viewFitted = true
            const unfitted = createSpy(viewport, "disableFitModeRequested")
            const pan = createSpy(viewport, "panRequested")
            const distance = viewport.pointerStyleHints.startDragDistance
            mousePress(viewport, 100, 100, Qt.LeftButton)
            mouseMove(viewport, 100 + distance - 1, 101, -1, Qt.LeftButton)
            mouseRelease(viewport, 100 + distance - 1, 101, Qt.LeftButton)
            compare(unfitted.count, 0)
            compare(pan.count, 0)

            // A real drag takes the photo along from there, without a jump.
            mousePress(viewport, 100, 100, Qt.LeftButton)
            mouseMove(viewport, 100 + distance - 1, 100, -1, Qt.LeftButton)
            mouseMove(viewport, 100 + distance + 2, 100, -1, Qt.LeftButton)
            mouseRelease(viewport, 100 + distance + 2, 100, Qt.LeftButton)
            compare(unfitted.count, 1)
            compare(pan.count, 1)
            compare(pan.signalArguments[0][0], 3)

            // One that was zoomed or moved before follows at once.
            viewport.viewFitted = false
            pan.clear()
            mousePress(viewport, 100, 100, Qt.LeftButton)
            mouseMove(viewport, 101, 100, -1, Qt.LeftButton)
            mouseRelease(viewport, 101, 100, Qt.LeftButton)
            compare(pan.count, 1)
            compare(pan.signalArguments[0][0], 1)
        }

        // A double-click changes the view while its button is still down, and the window moves
        // under the pointer. The rest of that press must not pan the photo or drag the window.
        function test_pressEndsWhenFullScreenChanges() {
            const viewport = createControl(imageViewportComponent)
            tryCompare(viewport, "imageStatus", Image.Ready, 5000)
            viewport.windowMoveStartsOnDrag = true
            const pan = createSpy(viewport, "panRequested")
            const move = createSpy(viewport, "windowMoveStarted")
            mousePress(viewport, 100, 100, Qt.LeftButton)
            viewport.fullScreenMode = true
            mouseMove(viewport, 160, 130, -1, Qt.LeftButton)
            compare(pan.count, 0)
            mouseRelease(viewport, 160, 130, Qt.LeftButton)

            mousePress(viewport, 100, 100, Qt.LeftButton)
            viewport.fullScreenMode = false
            mouseMove(viewport, 160, 130, -1, Qt.LeftButton)
            compare(move.count, 0)
            mouseRelease(viewport, 160, 130, Qt.LeftButton)

            // The next press counts again.
            mouseDrag(viewport, 80, 80, 60, 20, Qt.LeftButton)
            compare(move.count, 1)
            viewport.fullScreenMode = true
            mouseDrag(viewport, 80, 80, 60, 20, Qt.LeftButton)
            verify(pan.count > 0)
        }

        // Zooming in a floating window can start pixel inspection while the button is down.
        function test_panStartsAtItsOwnPress() {
            const viewport = createControl(imageViewportComponent)
            tryCompare(viewport, "imageStatus", Image.Ready, 5000)
            viewport.windowMoveStartsOnDrag = true
            const pan = createSpy(viewport, "panRequested")
            mousePress(viewport, 100, 100, Qt.LeftButton)
            viewport.windowedInspectionMode = true
            mouseMove(viewport, 103, 102, -1, Qt.LeftButton)
            mouseRelease(viewport, 103, 102, Qt.LeftButton)
            compare(pan.count, 1)
            compare(pan.signalArguments[0][0], 3)
            compare(pan.signalArguments[0][1], 2)
        }

        function test_rawFastStageUsesBoundedProgressiveRequest() {
            const viewport = createControl(imageViewportComponent)
            viewport.previewPhase = false
            viewport.rawFastPhase = true
            const key = viewport.requestKey()
            verify(key.indexOf("licasa_stage=raw-fast") >= 0)
            verify(key.indexOf("licasa_width=320") >= 0)
            verify(key.indexOf("licasa_height=240") >= 0)
        }

        function test_rawFullDetailUsesInteractiveDevelopmentStage() {
            const viewport = createControl(imageViewportComponent)
            viewport.previewPhase = false
            viewport.rawFastPhase = false
            viewport.rawPreviewFirst = true
            const key = viewport.requestKey()
            verify(key.indexOf("licasa_stage=raw-interactive") >= 0)
            verify(key.indexOf("licasa_width=0") >= 0)
            verify(key.indexOf("licasa_height=0") >= 0)
        }

        function test_imageBackdropTracksPixelAlignedImageEdge() {
            const viewport = createControl(imageViewportComponent)
            viewport.fullScreenMode = true
            // DSC00326.dng is upright 4024 x 6048. At the default 70% fit in a
            // 1920 x 1080 view, the original backing began at 708.5 while the
            // photo was rounded to 709, exposing a thin transparent left strip.
            viewport.width = 1920
            viewport.height = 1080
            viewport.imageX = 708.5
            viewport.imageY = 162
            viewport.imageWidth = 4024
            viewport.imageHeight = 6048
            viewport.currentScale = 0.125
            compare(viewport.renderedImageX, 709)
            compare(viewport.visibleImageLeft, 709)
            compare(viewport.visibleImageRight, 1212)

            viewport.width = 320
            viewport.height = 240
            viewport.devicePixelRatio = 2.0
            viewport.imageX = 40.3
            viewport.imageY = 30.3
            viewport.imageWidth = 100
            viewport.imageHeight = 80
            viewport.currentScale = 0.8

            compare(viewport.renderedImageX, 40.5)
            compare(viewport.renderedImageY, 30.5)
            compare(viewport.visibleImageLeft, viewport.renderedImageX)
            compare(viewport.visibleImageTop, viewport.renderedImageY)
            compare(viewport.visibleImageRight, viewport.renderedImageRight)
            compare(viewport.visibleImageBottom, viewport.renderedImageBottom)
            verify(!viewport.pointHitsImage(40.4, 50))
            verify(viewport.pointHitsImage(40.5, 50))

            // A zoom may move the fit position; the backing still follows it.
            viewport.currentScale = 0.9
            viewport.imageX = 35.2
            compare(viewport.visibleImageLeft, viewport.renderedImageX)
            compare(viewport.visibleImageRight, viewport.renderedImageRight)
        }

        function test_rawFullDetailHasNoManualAction() {
            const viewport = createControl(imageViewportComponent)
            tryCompare(viewport, "imageStatus", Image.Ready, 5000)
            verify(!findChild(viewport, "loadRawFullDetail"))
        }

        function test_imageWheelZoomWorksInWindowedAndFullscreenModes() {
            const viewport = createControl(imageViewportComponent)
            tryCompare(viewport, "imageStatus", Image.Ready, 5000)
            const zoomSpy = createSpy(viewport, "zoomRequested")

            mouseMove(viewport, 100, 100)
            mouseWheel(viewport, 100, 100, 0, 120, Qt.NoButton)
            tryCompare(zoomSpy, "count", 1)
            verify(zoomSpy.signalArguments[0][0] > 1.0)
            fuzzyCompare(zoomSpy.signalArguments[0][1], 100, 0.01)
            fuzzyCompare(zoomSpy.signalArguments[0][2], 100, 0.01)

            viewport.fullScreenMode = true
            mouseWheel(viewport, 100, 100, 0, -120, Qt.NoButton)
            tryCompare(zoomSpy, "count", 2)
            verify(zoomSpy.signalArguments[1][0] < 1.0)

            // The wheel handler follows the displayed photo rather than claiming
            // the empty fullscreen backdrop.
            mouseWheel(viewport, 300, 100, 0, 120, Qt.NoButton)
            wait(20)
            compare(zoomSpy.count, 2)
        }

        function test_imageWheelUsesPrecisionPixelDeltaWhenAvailable() {
            const viewport = createControl(imageViewportComponent)
            compare(viewport.normalizedWheelDelta({
                "angleDelta": { "y": 1 },
                "pixelDelta": { "y": 2 }
            }), 12)
        }

        function test_touchpadScrollCanMoveThePhotoInstead_data() {
            const none = Qt.point(0, 0)
            return [
                { tag: "zooms by default", zooms: true, phase: Qt.ScrollUpdate, pixels: Qt.point(0, 9), zoom: 1, move: 0 },
                { tag: "touchpad", phase: Qt.ScrollUpdate, pixels: Qt.point(0, 9), zoom: 0, move: 9 },
                { tag: "touchpad with Ctrl", phase: Qt.ScrollUpdate, pixels: Qt.point(0, 9), ctrl: true, zoom: 1, move: 0 },
                { tag: "too little for a pixel", phase: Qt.ScrollUpdate, pixels: none, zoom: 0, move: 0 },
                { tag: "X11 touchpad", x11: true, device: { type: PointerDevice.TouchPad }, pixels: Qt.point(0, 120), zoom: 0, move: 15 },
                { tag: "X11 mouse wheel", x11: true, device: { type: PointerDevice.Mouse }, pixels: Qt.point(0, 120), zoom: 1, move: 0 },
                { tag: "Wayland mouse wheel", device: { type: PointerDevice.TouchPad }, pixels: none, zoom: 1, move: 0 }
            ]
        }

        function test_touchpadScrollCanMoveThePhotoInstead(data) {
            const viewport = createControl(imageViewportComponent)
            tryCompare(viewport, "imageStatus", Image.Ready, 5000)
            viewport.touchpadScrollZooms = data.zooms === true
            viewport.wheelNamesItsDevice = data.x11 === true
            const zoomSpy = createSpy(viewport, "zoomRequested")
            const scrollSpy = createSpy(viewport, "scrollRequested")
            viewport.handleWheel({
                phase: data.phase || Qt.NoScrollPhase, device: data.device || null,
                modifiers: data.ctrl ? Qt.ControlModifier : Qt.NoModifier,
                pixelDelta: data.pixels, angleDelta: Qt.point(0, 120)
            }, 100, 100)
            compare(zoomSpy.count, data.zoom)
            compare(scrollSpy.count, 1 - data.zoom)
            if (scrollSpy.count > 0)
                compare(scrollSpy.signalArguments[0][1], data.move)
        }

        function test_imageWheelHonorsInteractionBlocking() {
            const viewport = createControl(imageViewportComponent)
            tryCompare(viewport, "imageStatus", Image.Ready, 5000)
            const zoomSpy = createSpy(viewport, "zoomRequested")
            viewport.interactionBlocked = true

            mouseMove(viewport, 100, 100)
            mouseWheel(viewport, 100, 100, 0, 120, Qt.NoButton)
            wait(20)
            compare(zoomSpy.count, 0)
        }

        function test_animatedImageAdvancesBeyondTheFirstFrame() {
            const viewport = createControl(animatedViewportComponent)
            tryCompare(viewport, "imageStatus", Image.Ready, 5000)
            tryVerify(function() { return viewport.animationFrameCount > 1 }, 5000)
            tryCompare(viewport, "activeImageSlot", -1, 5000)
            compare(viewport.pendingImageSlot, -1)

            const firstFrame = viewport.animationCurrentFrame
            tryVerify(function() {
                return viewport.animationCurrentFrame !== firstFrame
            }, 3000)
        }
    }
}
