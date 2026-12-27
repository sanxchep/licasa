import QtQuick
import QtTest
import "../../qml"
import "../../qml/FileUrls.js" as FileUrls

// The stand-in windows and viewport which the tst_image_preload*.qml files share, and
// cleanup which waits until every provider request is answered.
TestCase {
    when: windowShown

    readonly property Component viewportComponent: Component {
        ImageViewport {
            property url sourceFile: "file:///photo.png"
            width: 320
            height: 240
            fullScreenMode: false
            fullscreenBackdropOpacity: 0.7
            transparencyCheckerboardEnabled: false
            transparencyCheckerboardOpacity: 0.6
            windowedTransparencyCheckerboardEnabled: false
            windowedTransparencyOpacity: 0.6
            hasImage: true
            imageX: 0
            imageY: 0
            imageWidth: 640
            imageHeight: 480
            currentScale: 0.5
            providerSource: "image://previewtest/photo.png"
            previewPhase: true
            rawFastPhase: false
            rawPreviewFirst: false
            previewFirstPreloadEnabled: FileUrls.previewFirstFullResolution(sourceFile)
            parallelFullResolutionEnabled: !previewFirstPreloadEnabled
            previewSourceWidth: 160
            previewSourceHeight: 120
            fullScreenWheelSensitivity: 1.0015
            windowedWheelSensitivity: 1.0009
            maxWheelDeltaPerEvent: 120
            interactionBlocked: false
        }
    }

    readonly property Component exportServiceComponent: Component {
        QtObject {
            property bool busy: false
            property int progress: 0
            signal exportCompleted(url sourceUrl, url destinationUrl)
            signal exportFailed(url sourceUrl, string message)
            signal exportCancelled(url sourceUrl)
            property int cancelRequests: 0
            function cancel() {
                if (!busy)
                    return false
                cancelRequests += 1
                return true
            }
            function cancelled(source) {
                busy = false
                exportCancelled(source)
            }
            function complete(source, destination, error) {
                busy = false
                if (error) exportFailed(source, error)
                else exportCompleted(source, destination)
            }
        }
    }

    readonly property Component mainComponent: Component {
        Main {
            currentImageUrl: ""
            residentImageUrl: ""
            windowSession: QtObject {
                property url initialImageUrl: ""
                property bool startHidden: true
                property bool persistentShell: true
                signal openRequested(url source)
            }
            imageProbe: QtObject {
                property var info: ({ size: Qt.size(640, 480), withinBudget: true })
                function inspect(source) { return info }
            }
            photoAssetProbe: QtObject {
                function cancel() {}
                function request(source) {}
            }
            motionPhotoSession: null
            motionPhotoFrameSaveCoordinator: null
            formatSupport: QtObject {
                property var saveNameFilters: ["PNG image (*.png)", "JPEG image (*.jpg *.jpeg)",
                                               "All writable images (*.png *.jpg *.jpeg *.tiff)"]
                signal directoryIndexReady()
                function canOpen(source) { return true }
                property bool scanOnPrepare: false
                function prepareDirectoryIndex(source) {
                    prepared = prepared.concat([String(source)])
                    if (!indexKnown && !indexPending)
                        indexPending = scanOnPrepare
                }
                function hasDirectoryIndex(source) { return indexKnown }
                property bool indexPending: false
                property bool indexKnown: true
                property var prepared: []
                function directoryIndexPending(source) { return indexPending }
                property var folder: []
                function adjacentImage(source, direction) {
                    const index = folder.indexOf(String(source))
                    return index < 0 ? "" : folder[index + direction] || ""
                }
                function nearbyImages(source, radius, direction) {
                    return ["file:///prepared-neighbor.png"]
                }
            }
            imageSaveService: QtObject {
                property bool busy: false
                signal sizeEstimateReady(url sourceUrl, int requestId, int byteCount, string errorMessage, QtObject requestOwner)
                signal saveCompleted(url sourceUrl, url destinationUrl, QtObject requestOwner)
                signal saveFailed(url sourceUrl, string message, QtObject requestOwner)
                signal saveCancelled(url sourceUrl, QtObject requestOwner)
                signal frameSaveCancelled(url sourceUrl, QtObject requestOwner)
                signal frameSaveCompleted(url sourceUrl, url destinationUrl, QtObject requestOwner)
                signal frameSaveFailed(url sourceUrl, string message, QtObject requestOwner)
                property var pending: null
                property bool rejectImmediately: false
                property int cancelRequests: 0
                function cancelSave(requestOwner) {
                    if (!busy || !pending || pending.owner !== requestOwner)
                        return false
                    cancelRequests += 1
                    return true
                }
                function cancelled() {
                    const request = pending
                    pending = null
                    busy = false
                    if (request.frame)
                        frameSaveCancelled(request.source, request.owner)
                    else
                        saveCancelled(request.source, request.owner)
                }
                function save(source, destination, edits, options, requestOwner) {
                    if (busy || rejectImmediately) {
                        saveFailed(source, "Save refused", requestOwner || null)
                        return false
                    }
                    pending = { source: source, destination: destination,
                                edits: edits, options: options, owner: requestOwner || null }
                    busy = true
                    return true
                }
                function saveFrame(source, destination, requestOwner) {
                    if (rejectImmediately) {
                        frameSaveFailed(source, "Save refused", requestOwner || null)
                        return false
                    }
                    pending = { source: source, destination: destination, owner: requestOwner, frame: true }
                    busy = true
                    return true
                }
                function complete(error) {
                    const request = pending
                    pending = null
                    busy = false
                    if (request.frame && error)
                        frameSaveFailed(request.source, error, request.owner)
                    else if (request.frame)
                        frameSaveCompleted(request.source, request.destination, request.owner)
                    else if (error)
                        saveFailed(request.source, error, request.owner)
                    else
                        saveCompleted(request.source, request.destination, request.owner)
                }
                property var estimates: []
                function estimateSize(source, revision, edits, options, owner) {
                    estimates = estimates.concat([{ source: source, revision: revision, options: options, owner: owner }])
                }
                function cancelSizeEstimate(owner) {}
            }
            nativeWindowOps: QtObject {
                signal screensChanged()
                function gestureWindowSupported() { return false }
                function currentScreenGeometry(window) { return { x: 0, y: 0, width: 1360, height: 860 } }
                function currentWindowGeometry(window) {
                    return { x: window.x, y: window.y, width: window.width, height: window.height }
                }
                function windowDevicePixelRatio(window) { return 1 }
                function traceZoom(phase, scale) {}
                function releaseWindowResources(window) {}
                function trimProcessMemory() {}
                signal fullscreenMaximizationChanged(var window, bool maximized)
                function showWindow(window, fullScreen, showGnomeTopBar) { return true }
            }
            backgroundModeManager: QtObject {
                property bool enabled: false
                property bool supported: false
                signal errorOccurred(string message)
            }
            viewerPreferences: QtObject {
                property bool startInFullscreen: true
                property bool touchpadScrollZooms: true
                property real fullscreenBackgroundOpacity: 0.7
                property bool transparencyCheckerboardEnabled: false
                property real transparencyCheckerboardOpacity: 0.6
                property bool windowedTransparencyCheckerboardEnabled: false
                property real windowedTransparencyOpacity: 0.6
                property bool animatedImagePlaybackEnabled: true
                property real animationSpeed: 1
                property bool smoothImageScalingEnabled: true
                property bool mipmapImageScalingEnabled: false
                property bool pixelAlignedRenderingEnabled: false
                property bool fullResolutionRenderingEnabled: true
                property bool colorManagedRenderingEnabled: true
                property real cropShieldOpacity: 0.5
                property int maximumImageMemoryMiB: 8192
                property int minimumImageMemoryMiB: 384
                property int maximumImageMemoryLimitMiB: 32768
                property int maximumImageMegapixels: 512
                signal errorOccurred(string message)
            }
            windowManager: QtObject {
                property url defaultImageUrl: "file:///default.png"
                property var nearbyRequests: []
                property var prepared: ["file:///previous-neighbor.png"]
                signal navigationKeyReleased(var window, int direction)
                signal quitBlocked(string reason)
                property bool fullBaseKept: false
                function hasDecodedFullBase(source) { return fullBaseKept }
                function releasePictureResources() { prepared = [] }
                function releasePictureResourcesForNavigation(source) {}
                function prepareNearbyPreviews(sources, size, memory) {
                    nearbyRequests.push(sources)
                    prepared = sources
                }
            }
        }
    }

    property var viewport: null
    property var mainWindow: null
    property var otherMainWindow: null
    function init() { testPreviewRequests.reset() }

    function cleanup() {
        for (const main of [otherMainWindow, mainWindow]) {
            if (!main)
                continue
            main.clearImageState()
            // A test's source override outlives clearImageState(), so the request timer
            // would ask for it again and that answer is never released.
            const image = findChild(main, "imageViewport")
            if (image)
                image.sourceOverride = ""
        }
        // Deliver queued window events while the windows are still whole: one handed to
        // destroy() keeps receiving them, and its bindings then read null.
        if (mainWindow || otherMainWindow)
            wait(0)
        if (otherMainWindow) {
            otherMainWindow.destroy()
            otherMainWindow = null
        }
        if (mainWindow) {
            mainWindow.destroy()
            mainWindow = null
        }
        if (viewport)
            viewport.releaseStaticImages()
        tryVerify(function() {
            return testPreviewRequests.requests().every(function(request) {
                return request.finished
            })
        }, 5000)
        viewport = null
    }

    function makeMain() {
        mainWindow = mainComponent.createObject(null)
        verify(mainWindow)
        const image = findChild(mainWindow, "imageViewport")
        verify(image)
        // Keep the real Main hidden while the controlled provider and
        // explicit frameSwapped signal establish the presentation order.
        image.sourceOverride = "image://previewtest/main?licasa_stage=full"
        image.sourceOverrideSize = Qt.size(640, 480)
        image.animatedSource = ""
        for (let childIndex = 0; childIndex < mainWindow.data.length; ++childIndex) {
            const child = mainWindow.data[childIndex]
            if (!child.contentItem)
                continue
            for (let itemIndex = 0; itemIndex < child.contentItem.children.length; ++itemIndex) {
                const item = child.contentItem.children[itemIndex]
                if (item.animatedSource !== undefined)
                    item.animatedSource = ""
            }
        }
        return mainWindow
    }

    function requests(count) {
        tryVerify(function() { return testPreviewRequests.requests().length >= count }, 5000)
        return testPreviewRequests.requests()
    }

    function stage(request) { return FileUrls.queryValue(request.source, "licasa_stage") }

    // Reusing a still-loading slot sets its size before its source. Qt may
    // ask for the old source at the new size and cancel that at once.
    function previewsAtTheirOwnSize(list) {
        return list.filter(function(request) {
            return stage(request) === "preview"
                && Number(FileUrls.queryValue(request.source, "licasa_width")) === request.width
        })
    }

    function release(request, fail) {
        verify(testPreviewRequests.release(request.id, fail === true))
    }
}
