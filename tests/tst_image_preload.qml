import QtQuick
import QtTest
import "../qml"
import "../qml/FileUrls.js" as FileUrls

Item {
    id: visualRoot
    width: 640
    height: 480

    Component {
        id: viewportComponent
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

    Component {
        id: exportServiceComponent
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

    Component {
        id: mainComponent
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
                signal infoReady(url source, var info)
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

    TestCase {
        name: "ImagePreload"
        function test_webpSerialHandoffRequiresNativeEligibility() {
            verify(FileUrls.previewFirstFullResolution("file:///large.webp", 100000000, true))
            verify(!FileUrls.previewFirstFullResolution("file:///extended.webp", 100000000, false))
            verify(!FileUrls.previewFirstFullResolution("file:///unknown.webp", 100000000))
            verify(FileUrls.previewFirstFullResolution("file:///small.webp", 2000000, true))
            verify(!FileUrls.previewFirstFullResolution("file:///huge.webp", 104857601, true))
        }

        when: windowShown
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

        function makePanelWindow() {
            const main = makeMain()
            main.smoothMenuMotionEnabled = false
            main.currentImageUrl = "file:///panel.png"
            main.residentImageUrl = "file:///panel.png"
            return main
        }

        function test_settingsRejectEditorOpen() {
            const main = makePanelWindow()
            const settings = findChild(main, "settingsMenuButton").parent
            settings.panelOpen = true
            main.setEditPanelOpen(true)
            compare(main.editPanelOpen, false)
            compare(settings.panelOpen, true)
        }

        function test_settingsLayeringThroughDismissal_data() {
            return [{ tag: "animated", animated: true, reopen: false },
                    { tag: "interrupted-close", animated: true, reopen: true },
                    { tag: "reduced-motion", animated: false, reopen: false }]
        }

        function test_settingsLayeringThroughDismissal(data) {
            const main = makePanelWindow()
            const settings = findChild(main, "settingsMenuButton").parent
            const notices = findChild(main, "notificationCenter")
            verify(notices.z > settings.z)
            settings.panelOpen = true
            verify(settings.panelVisible)
            verify(notices.z < settings.z)
            main.smoothMenuMotionEnabled = data.animated
            settings.panelOpen = false
            if (data.animated) {
                verify(settings.panelVisible)
                verify(notices.z < settings.z,
                       "Notifications must stay behind the closing Settings panel")
                if (data.reopen) {
                    settings.panelOpen = true
                    verify(notices.z < settings.z)
                    settings.panelOpen = false
                }
            }
            tryCompare(settings, "panelVisible", false, 1000)
            verify(notices.z > settings.z,
                   "Notifications return to the foreground only after Settings is hidden")
        }

        function test_editorRejectsSettingsOpen() {
            const main = makePanelWindow()
            const settingsButton = findChild(main, "settingsMenuButton")
            main.setEditPanelOpen(true)
            settingsButton.clicked()
            compare(main.editPanelOpen, true)
            compare(settingsButton.parent.panelOpen, false)
        }

        function test_editorSuppressesInfoWithoutChangingPreference_data() {
            return [{ tag: "enabled", enabled: true }, { tag: "disabled", enabled: false }]
        }

        function test_editorSuppressesInfoWithoutChangingPreference(data) {
            const main = makePanelWindow()
            main.infoOverlayEnabled = data.enabled
            const info = findChild(main, "infoOverlays")
            const details = findChild(info, "imageInfoDetails")
            main.setEditPanelOpen(true)
            compare(info.editorPanelVisible, true)
            compare(details.hideProgress, 1)
            compare(details.visible, false)
            compare(main.infoOverlayEnabled, data.enabled)
            main.smoothMenuMotionEnabled = true
            main.setEditPanelOpen(false)
            // Remain tucked away until the closing editor has left the screen.
            compare(info.editorPanelVisible, true)
            compare(details.hideProgress, 1)
            tryCompare(info, "editorPanelVisible", false, 1000)
            tryCompare(details, "hideProgress", 0, 1000)
            compare(main.infoOverlayEnabled, data.enabled)
            compare(info.infoOverlayEnabled, data.enabled)
        }

        function test_oppositePanelShortcutsAreBlocked_data() {
            return [{ tag: "edit", shortcut: "editorShortcut", settings: true },
                    { tag: "settings", shortcut: "settingsShortcut", settings: false },
                    { tag: "preferences", shortcut: "settingsPreferencesShortcut", settings: false }]
        }

        function test_oppositePanelShortcutsAreBlocked(data) {
            const main = makePanelWindow()
            const settings = findChild(main, "settingsMenuButton").parent
            if (data.settings)
                settings.panelOpen = true
            else
                main.setEditPanelOpen(true)
            const shortcut = findChild(main, data.shortcut)
            verify(shortcut)
            compare(shortcut.enabled, false)
            // Even a stale/queued activation cannot replace the active drawer.
            shortcut.activated()
            compare(settings.panelOpen, data.settings)
            compare(main.editPanelOpen, !data.settings)
        }

        function test_closingPanelStillBlocksOppositeOpen_data() {
            return [{ tag: "settings-closing", settings: true },
                    { tag: "editor-closing", settings: false }]
        }

        function test_closingPanelStillBlocksOppositeOpen(data) {
            const main = makePanelWindow()
            const settings = findChild(main, "settingsMenuButton").parent
            const editor = findChild(main, "editorMenuButton").parent
            if (data.settings)
                settings.panelOpen = true
            else
                main.setEditPanelOpen(true)
            main.smoothMenuMotionEnabled = true
            if (data.settings)
                settings.panelOpen = false
            else
                main.setEditPanelOpen(false)
            compare(data.settings ? settings.panelVisible : editor.panelVisible, true)
            if (data.settings)
                main.setEditPanelOpen(true)
            else
                settings.panelOpen = true
            compare(settings.panelOpen, false)
            compare(main.editPanelOpen, false)
            const shortcut = findChild(main, data.settings ? "editorShortcut" : "settingsShortcut")
            compare(shortcut.enabled, false)
        }

        function test_mainDefersNeighborsUntilSelectedFrame() {
            const main = makeMain()
            const manager = main.windowManager
            main.loadImageUrl("file:///selected.png", true)
            main.formatSupport.directoryIndexReady()
            wait(0)
            compare(manager.nearbyRequests.length, 0)
            compare(manager.prepared.length, 1)
            main.frameSwapped()
            wait(0)
            compare(manager.nearbyRequests.length, 0)

            release(requests(1)[0])
            tryCompare(main, "nearbyPreviewsReadyForFrame", true, 5000)
            wait(0)
            compare(main.visible, false)
            compare(manager.nearbyRequests.length, 0)
            compare(manager.prepared[0], "file:///previous-neighbor.png")
            main.displayedFileName = "stale.png"
            main.frameSwapped()
            wait(0)
            compare(manager.nearbyRequests.length, 0)
            main.displayedFileName = main.currentFileName
            main.frameSwapped()
            tryCompare(main, "nearbyPreviewsAwaitingFrame", false)
            tryVerify(function() { return manager.nearbyRequests.length === 1 })
            compare(manager.prepared[0], "file:///prepared-neighbor.png")
        }

        function test_mainLateFullPreloadUsesReadyPromotionDelay_data() {
            return [
                { tag: "jpeg", suffix: "jpg", extent: 640, delay: 32 },
                { tag: "png", suffix: "png", extent: 640, delay: 32 },
                { tag: "jpeg-full-first", suffix: "jpg", extent: 640, delay: 32,
                  fullFirst: true },
                { tag: "jpeg-full-error", suffix: "jpg", extent: 640, delay: 32,
                  fullError: true },
                { tag: "png-full-error", suffix: "png", extent: 640, delay: 32,
                  fullError: true },
                { tag: "large-jpeg", suffix: "jpg", extent: 10000, delay: 220 },
                { tag: "large-tiff", suffix: "tiff", extent: 10000, delay: 120 }
            ]
        }

        function test_mainLateFullPreloadUsesReadyPromotionDelay(data) {
            const main = makeMain()
            // Hold automatic promotion while the real viewport/provider controls
            // the order. The cache snapshot is deliberately still unavailable.
            main.viewerPreferences.fullResolutionRenderingEnabled = false
            main.residentImageUrl = "file:///timing." + data.suffix
            main.naturalImageSize = Qt.size(data.extent, data.extent)
            main.previewPhase = true
            const image = findChild(main, "imageViewport")
            image.providerSource = "image://previewtest/timing." + data.suffix
            image.sourceOverride = ""
            image.previewFirstPreloadEnabled = data.suffix === "png"
            image.parallelFullResolutionEnabled = !image.previewFirstPreloadEnabled
            // Parallel preview/full requests may reach the controlled provider
            // in either order. Wait for the preview itself before selecting it.
            tryVerify(function() {
                return testPreviewRequests.requests().some(function(request) {
                    return stage(request) === "preview"
                })
            }, 5000)
            const preview = requests(1).filter(function(request) {
                return stage(request) === "preview"
            })[0]
            verify(preview)
            if (data.fullFirst) {
                const readyFull = requests(2).filter(function(request) {
                    return stage(request) === "full"
                })[0]
                release(readyFull)
                tryCompare(findChild(image, "staticImageC"), "status", Image.Ready, 5000)
            }
            release(preview)
            tryCompare(image, "imageStatus", Image.Ready, 5000)
            compare(main.decodedFullBaseReady, false)
            if (data.delay === 32 && !data.fullFirst) {
                compare(main.fullResUpgradeDelayMs, 32)
                // While editing, only a ready full raster shortens the wait.
                main.editorExposure = .2
                compare(main.fullResUpgradeDelayMs, 80)
                main.editorExposure = 0
            }
            const full = requests(2).filter(function(request) {
                return stage(request) === "full"
            })[0]
            verify(full)
            if (!data.fullFirst)
                release(full, data.fullError)
            tryCompare(findChild(image, "staticImageC"), "status",
                       data.fullError ? Image.Error : Image.Ready, 5000)
            compare(main.decodedFullBaseReady, false)
            compare(main.fullResUpgradeDelayMs, data.delay)
            verify(image.activeImageSlot !== 2)
            compare(testPreviewRequests.requests().length, 2)
            if (data.delay === 32) {
                // A ready full slot from a different request must not shorten
                // the new request's fallback delay, even before its next turn.
                image.providerSource = "image://previewtest/replacement." + data.suffix
                main.editorExposure = .2
                compare(main.fullResUpgradeDelayMs, 80)
            }
        }

        // Real browsing on the controlled provider: photo a is settled in full
        // detail, and Next selects the following file of the folder.
        function makeBrowsing(names, info) {
            const main = makeMain()
            const image = findChild(main, "imageViewport")
            main.width = 1920
            main.height = 1080
            // The hidden window does not lay its content out.
            image.anchors.fill = undefined
            image.width = 1920
            image.height = 1080
            main.formatSupport.folder = ["file:///browse-a.png"].concat(names.map(function(name) {
                return "file:///" + encodeURIComponent(name)
            }))
            main.fullScreenMode = true
            image.sourceOverride = ""
            image.providerSource = Qt.binding(function() {
                return main.renderedProviderSource.replace("image://licasa/", "image://previewtest/")
            })
            main.loadImageUrl(main.formatSupport.folder[0], true)
            settle(main)
            compare(main.displayedFileName, "browse-a.png")
            compare(main.previewSourceWidth(), 2304)
            verify(main.burstPreviewSize().width < 2304)
            main.imageProbe.info = Object.assign({ size: Qt.size(8000, 6000), withinBudget: true }, info || {})
            return main
        }
        // Finish every request until the shown photo is in full detail.
        function settle(main) {
            const image = findChild(main, "imageViewport")
            tryVerify(function() {
                testPreviewRequests.requests().forEach(function(request) {
                    if (!request.finished && !request.cancelled)
                        testPreviewRequests.release(request.id, false)
                })
                main.frameSwapped()
                return !main.previewPhase && !main.rawFastPhase && !image.decodePending
                    && main.displayedFileName === main.currentFileName
            }, 5000)
        }
        function requestsFor(name) {
            return testPreviewRequests.requests().filter(function(request) {
                return decodeURIComponent(request.source).indexOf("//" + name + "?") >= 0
            })
        }
        function stagesFor(name) { return requestsFor(name).map(stage).join(" ") }
        // Show the selected photo's first preview and present it.
        function presentNext(main, name) {
            tryVerify(function() { return requestsFor(name).length === 1 }, 5000)
            const preview = requestsFor(name)[0]
            compare(stage(preview), "preview")
            compare(preview.width, main.burstPreviewSize().width)
            release(preview)
            tryCompare(main, "browseImageReadyForFrame", true, 5000)
            compare(main.displayedFileName, name)
            main.frameSwapped()
            compare(main.browseAwaitingFrame, false)
        }

        function test_mainNextDecodesOnePreviewAndOneFull_data() {
            return [
                { tag: "jpeg", name: "next.jpg", size: Qt.size(4000, 3000) },
                { tag: "jpeg-large", name: "next.jpg", size: Qt.size(12000, 8400) },
                { tag: "jpeg-escaped", name: "next #?% \u00fc.jpg", size: Qt.size(4000, 3000) },
                { tag: "png", name: "next.png", size: Qt.size(4000, 3000) },
                { tag: "png-large", name: "next.png", size: Qt.size(12000, 8400) },
                { tag: "webp", name: "next.webp", size: Qt.size(4000, 3000) },
                { tag: "webp-reusable", name: "next.webp", size: Qt.size(12000, 8400),
                  info: { reusableWebpBase: true } },
                { tag: "avif", name: "next.avif", size: Qt.size(12000, 8400) },
                { tag: "heic", name: "next.heic", size: Qt.size(4000, 3000) },
                { tag: "heic-large", name: "next.heic", size: Qt.size(12000, 8400) },
                { tag: "tiff", name: "next.tiff", size: Qt.size(4000, 3000) },
                { tag: "tiff-large", name: "next.tiff", size: Qt.size(12000, 8400) },
                { tag: "small", name: "next.jpg", size: Qt.size(800, 600) },
                { tag: "raw", name: "next.dng", size: Qt.size(8000, 6000), full: "raw-interactive",
                  info: { previewFirst: true, previewSize: Qt.size(1616, 1080) } },
                { tag: "animated-playback-off", name: "next.gif", size: Qt.size(4000, 3000),
                  info: { animated: true } }
            ]
        }
        function test_mainNextDecodesOnePreviewAndOneFull(data) {
            const main = makeBrowsing([data.name], Object.assign({ size: data.size }, data.info || {}))
            const image = findChild(main, "imageViewport")
            main.viewerPreferences.animatedImagePlaybackEnabled = !(data.info && data.info.animated)
            main.browseImage(1)
            presentNext(main, data.name)
            const previewKey = image.activeRequestKey
            // The reader is told that a full request follows, so that it keeps
            // a raster it has to decode anyway. Animations have no such request.
            compare(FileUrls.queryValue(requestsFor(data.name)[0].source, "licasa_full_follows"),
                    data.info && data.info.animated ? "" : "1")
            // Promotion replaces the shown preview; no second preview may hold
            // the serial decoder in front of it.
            tryCompare(main, "previewPhase", false, 5000)
            tryVerify(function() { return requestsFor(data.name).length >= 2 }, 5000)
            compare(stagesFor(data.name), "preview " + (data.full || "full"))
            compare(image.activeRequestKey, previewKey)
            release(requestsFor(data.name)[1])
            tryCompare(image, "decodePending", false, 5000)
            wait(120)
            compare(stagesFor(data.name), "preview " + (data.full || "full"))
            verify(image.activeRequestKey.indexOf("licasa_stage=" + (data.full || "full")) >= 0)
        }

        function test_mainKeptRasterNeedsNoWait_data() {
            return [{ tag: "jpeg", name: "kept.jpg" }, { tag: "tiff", name: "kept.tiff" },
                    { tag: "png", name: "kept.png" }]
        }
        function test_mainKeptRasterNeedsNoWait(data) {
            const main = makeBrowsing([data.name], { size: Qt.size(12000, 8400) })
            main.windowManager.fullBaseKept = true
            main.browseImage(1)
            presentNext(main, data.name)
            // Nothing is left to decode, however large the photo is.
            compare(main.decodedFullBaseReady, true)
            compare(main.fullResUpgradeDelayMs, 32)
        }

        // The folder is still being scanned when Next is pressed.
        function pressBeforeIndex(main, direction) {
            main.formatSupport.indexPending = true
            main.formatSupport.indexKnown = false
            main.browseImage(direction)
        }
        function finishIndex(main) {
            main.formatSupport.indexPending = false
            main.formatSupport.indexKnown = true
            main.formatSupport.directoryIndexReady()
        }

        function test_mainEarlyNextWaitsForTheScan() {
            const main = makeBrowsing(["early-b.png", "early-c.png"])
            pressBeforeIndex(main, 1)
            wait(30)
            compare(main.displayedFileName, "browse-a.png")
            compare(requestsFor("early-b.png").length, 0)
            compare(main.browseAwaitingFrame, false)
            // Pressing again does not add steps, and the scan of another folder
            // neither answers nor drops the request.
            main.browseImage(1)
            main.formatSupport.directoryIndexReady()
            wait(30)
            compare(requestsFor("early-b.png").length, 0)
            finishIndex(main)
            presentNext(main, "early-b.png")
            compare(requestsFor("early-c.png").length, 0)
            main.formatSupport.directoryIndexReady()
            wait(0)
            compare(main.currentFileName, "early-b.png")
        }

        function test_mainEarlyNextCanBeReversed() {
            const main = makeBrowsing(["reverse-b.png", "reverse-c.png"])
            main.browseImage(1)
            presentNext(main, "reverse-b.png")
            settle(main)
            main.lastBrowseAtMs = 0
            pressBeforeIndex(main, 1)
            main.browseImage(-1)
            finishIndex(main)
            tryCompare(main, "currentFileName", "browse-a.png")
            compare(requestsFor("reverse-c.png").length, 0)
            settle(main)
        }

        function test_mainEarlyNextIsDropped_data() {
            return [{ tag: "another-photo", act: function(main) { main.loadImageUrl("file:///opened.png", true) } },
                    { tag: "editor", act: function(main) { main.setEditPanelOpen(true) },
                      undo: function(main) { main.setEditPanelOpen(false) } },
                    { tag: "window-mode", act: function(main) { main.fullScreenMode = false },
                      undo: function(main) { main.fullScreenMode = true } },
                    { tag: "cleared", act: function(main) { main.clearImageState() } }]
        }
        function test_mainEarlyNextIsDropped(data) {
            const main = makeBrowsing(["dropped-b.png"])
            pressBeforeIndex(main, 1)
            data.act(main)
            finishIndex(main)
            wait(30)
            compare(requestsFor("dropped-b.png").length, 0)
            // Nothing may come back later either.
            if (data.undo)
                data.undo(main)
            main.formatSupport.directoryIndexReady()
            wait(30)
            compare(requestsFor("dropped-b.png").length, 0)
        }

        function test_mainEarlyNextScansAgainWhenAnotherWindowTookTheScan() {
            const main = makeBrowsing(["taken-b.png"])
            pressBeforeIndex(main, 1)
            const before = main.formatSupport.prepared.length
            // One scanner serves all windows: theirs replaced ours.
            main.formatSupport.indexPending = false
            main.formatSupport.scanOnPrepare = true
            main.formatSupport.directoryIndexReady()
            compare(main.formatSupport.prepared.length, before + 1)
            compare(main.formatSupport.prepared[before], "file:///browse-a.png")
            compare(main.currentFileName, "browse-a.png")
            main.formatSupport.scanOnPrepare = false
            finishIndex(main)
            compare(main.currentFileName, "taken-b.png")
        }

        // The folder changed, so there is nothing to wait for: the second press moves
        // at once, and the first one must not move again when a scan ends.
        function test_mainEarlyNextIsAnsweredOnceByAnotherPress() {
            const main = makeBrowsing(["second-b.png", "second-c.png"])
            pressBeforeIndex(main, 1)
            main.formatSupport.indexPending = false
            main.browseImage(1)
            presentNext(main, "second-b.png")
            settle(main)
            main.lastBrowseAtMs = 0
            finishIndex(main)
            wait(30)
            compare(requestsFor("second-c.png").length, 0)
            compare(main.currentFileName, "second-b.png")
        }

        // Two windows in two folders with the real scanner: the second window's scan
        // replaces the first one's, and each press must still reach its own photo, once.
        function test_mainEarlyNextInTwoWindowsWithTheRealScanner() {
            if (typeof testFormatSupport === "undefined")
                skip("This test program does not provide the real scanner.")
            const folder = function(name) {
                return Qt.resolvedUrl("test-assets/formats/core-matrix/" + name)
            }
            const first = [folder("jpeg/full-hd-1920x1080.jpg"), folder("png/full-hd-1920x1080.png")]
            const expected = first.map(function(url) {
                return testFormatSupport.adjacentImage(url, 1)
            })
            const windows = first.map(function(url) {
                const main = makeBrowsing([])
                main.formatSupport = testFormatSupport
                main.loadImageUrl(url, true)
                settle(main)
                main.lastBrowseAtMs = 0
                return main
            })
            // Neither folder is indexed now.
            testFormatSupport.adjacentImage(folder("tiff/micro-1x1.tiff"), 1)
            for (let index = 0; index < 2; ++index) {
                verify(String(expected[index]).length > 0)
                verify(expected[index] !== first[index])
                testFormatSupport.prepareDirectoryIndex(first[index])
                verify(testFormatSupport.directoryIndexPending(first[index]))
                windows[index].browseImage(1)
                compare(windows[index].residentImageUrl, first[index])
            }
            verify(!testFormatSupport.directoryIndexPending(first[0]))
            for (let index = 0; index < 2; ++index)
                tryCompare(windows[index], "residentImageUrl", expected[index], 5000)
            wait(50)
            for (let index = 0; index < 2; ++index) {
                compare(windows[index].residentImageUrl, expected[index])
                compare(windows[index].browseIndexDirection, 0)
                settle(windows[index])
            }
        }

        function test_mainScanWithoutAPressMovesNothing() {
            const main = makeBrowsing(["unasked-b.png"])
            main.lastBrowseAtMs = 0
            const before = main.formatSupport.prepared.length
            finishIndex(main)
            wait(30)
            compare(main.currentFileName, "browse-a.png")
            compare(main.formatSupport.prepared.length, before)
        }

        function test_mainNextWithAnIndexMovesAtOnce() {
            const main = makeBrowsing(["ready-b.png"])
            main.browseImage(1)
            compare(main.currentFileName, "ready-b.png")
        }

        function test_mainBurstDecodesOneFullForTheLastPhoto() {
            const main = makeBrowsing(["burst-b.webp", "burst-c.webp", "burst-d.webp"])
            main.browseImage(1)
            presentNext(main, "burst-b.webp")
            main.browseImage(1)
            compare(main.browseBurstActive, true)
            presentNext(main, "burst-c.webp")
            main.browseImage(1)
            presentNext(main, "burst-d.webp")
            compare(main.browseBurstActive, true)
            tryCompare(main, "browseBurstActive", false, 5000)
            tryVerify(function() { return requestsFor("burst-d.webp").length >= 2 }, 5000)
            compare(stagesFor("burst-b.webp"), "preview")
            compare(stagesFor("burst-c.webp"), "preview")
            // Only the first photo may keep a raster; the rest are passed by. The
            // choice stays with the photo, or its preview would be decoded again.
            compare(FileUrls.queryValue(requestsFor("burst-b.webp")[0].source, "licasa_full_follows"), "1")
            compare(FileUrls.queryValue(requestsFor("burst-c.webp")[0].source, "licasa_full_follows"), "")
            compare(FileUrls.queryValue(requestsFor("burst-d.webp")[0].source, "licasa_full_follows"), "")
            compare(stagesFor("burst-d.webp"), "preview full")
            settle(main)
            compare(stagesFor("burst-d.webp"), "preview full")
        }

        function test_mainQueuedStepDoesNotRepeatThePendingPreview() {
            const main = makeBrowsing(["queued-b.png", "queued-c.png"])
            main.browseImage(1)
            tryVerify(function() { return requestsFor("queued-b.png").length === 1 }, 5000)
            // A second press queues while the first preview is still decoding.
            main.browseImage(1)
            compare(main.browseBurstActive, true)
            presentNextQueued(main, "queued-b.png")
            presentNextQueued(main, "queued-c.png")
            settle(main)
            compare(stagesFor("queued-b.png"), "preview")
            compare(stagesFor("queued-c.png"), "preview full")
        }
        function presentNextQueued(main, name) {
            tryVerify(function() { return requestsFor(name).length === 1 }, 5000)
            release(requestsFor(name)[0])
            tryCompare(main, "displayedFileName", name, 5000)
            main.frameSwapped()
        }

        function test_mainNextDuringPromotionDelaySkipsTheLeftPhoto() {
            const main = makeBrowsing(["delay-b.jpg", "delay-c.jpg"], { size: Qt.size(12000, 8400) })
            main.browseImage(1)
            presentNext(main, "delay-b.jpg")
            // Let the queued viewport work run, but stay inside the 220 ms delay.
            wait(30)
            compare(main.previewPhase, true)
            main.browseImage(1)
            presentNext(main, "delay-c.jpg")
            settle(main)
            compare(stagesFor("delay-b.jpg"), "preview")
            compare(stagesFor("delay-c.jpg"), "preview full")
        }

        function test_mainPreviewOnlyPhotosAreNotPromoted_data() {
            return [
                { tag: "limited", info: { withinBudget: false } },
                { tag: "full-resolution-off", fullResolutionOff: true }
            ]
        }
        function test_mainPreviewOnlyPhotosAreNotPromoted(data) {
            const main = makeBrowsing(["bounded.webp"], data.info)
            const image = findChild(main, "imageViewport")
            main.viewerPreferences.fullResolutionRenderingEnabled = !data.fullResolutionOff
            main.browseImage(1)
            presentNext(main, "bounded.webp")
            wait(300)
            compare(main.previewPhase, true)
            compare(image.promotionScheduled, false)
            compare(image.previewRefreshDeferred, false)
            compare(FileUrls.queryValue(requestsFor("bounded.webp")[0].source,
                                        "licasa_full_follows"), "")
            verify(stagesFor("bounded.webp").indexOf("full") < 0)
        }

        // Finish every request of a photo which never reaches full detail.
        function settlePreview(main) {
            const image = findChild(main, "imageViewport")
            tryVerify(function() {
                testPreviewRequests.requests().forEach(function(request) {
                    if (!request.finished && !request.cancelled)
                        testPreviewRequests.release(request.id, false)
                })
                main.frameSwapped()
                return !image.decodePending && main.displayedFileName === main.currentFileName
            }, 5000)
        }

        // Without full detail the preview is what stays on screen, so it must not
        // stay at the small size which browsing uses.
        function test_mainPreviewOnlyPhotosGetTheLargerPreview_data() {
            return [
                { tag: "limited", info: { withinBudget: false }, larger: true },
                { tag: "full-resolution-off", fullResolutionOff: true, larger: true },
                { tag: "both", info: { withinBudget: false }, fullResolutionOff: true, larger: true },
                { tag: "animated", info: { animated: true }, fullResolutionOff: true, larger: false }
            ]
        }
        function test_mainPreviewOnlyPhotosGetTheLargerPreview(data) {
            const main = makeBrowsing(["settled.webp", "further.webp"], data.info)
            const image = findChild(main, "imageViewport")
            main.viewerPreferences.fullResolutionRenderingEnabled = !data.fullResolutionOff
            main.browseImage(1)
            presentNext(main, "settled.webp")
            if (!data.larger) {
                wait(150)
                compare(stagesFor("settled.webp"), "preview")
                return
            }
            tryVerify(function() { return requestsFor("settled.webp").length === 2 }, 5000)
            compare(stagesFor("settled.webp"), "preview preview")
            compare(requestsFor("settled.webp")[1].width, 2304)
            compare(FileUrls.queryValue(requestsFor("settled.webp")[1].source,
                                        "licasa_full_follows"), "")
            // The small one stays on screen until the larger one is ready, once.
            compare(main.displayedFileName, "settled.webp")
            compare(image.imageStatus, Image.Ready)
            release(requestsFor("settled.webp")[1])
            tryCompare(image, "decodePending", false, 5000)
            main.frameSwapped()
            wait(300)
            compare(stagesFor("settled.webp"), "preview preview")
            compare(main.previewPhase, true)
            // Starting to browse must not fetch the small one again.
            main.browseBurstActive = true
            wait(50)
            main.browseBurstActive = false
            wait(50)
            compare(stagesFor("settled.webp"), "preview preview")
            // The same again for the next photo.
            main.lastBrowseAtMs = 0
            main.browseImage(1)
            presentNext(main, "further.webp")
            tryVerify(function() { return requestsFor("further.webp").length === 2 }, 5000)
            release(requestsFor("further.webp")[1])
            tryCompare(image, "decodePending", false, 5000)
        }

        // A photo which cannot be shown is not tried a second time.
        function test_mainFailedPreviewOnlyPhotoIsRequestedOnce() {
            const main = makeBrowsing(["broken.webp"], { withinBudget: false })
            main.browseImage(1)
            tryVerify(function() { return requestsFor("broken.webp").length === 1 }, 5000)
            release(requestsFor("broken.webp")[0], true)
            tryCompare(main, "browseAwaitingFrame", false, 5000)
            wait(100)
            compare(stagesFor("broken.webp"), "preview")
        }

        function test_mainPassedPreviewOnlyPhotosKeepTheSmallPreview() {
            const main = makeBrowsing(["passed.webp", "reached.webp"])
            main.viewerPreferences.fullResolutionRenderingEnabled = false
            main.browseImage(1)
            // Held here without the idle timer, which would end it in real time.
            main.browseBurstActive = true
            presentNext(main, "passed.webp")
            wait(100)
            compare(stagesFor("passed.webp"), "preview")
            main.browseImage(1)
            presentNext(main, "reached.webp")
            wait(100)
            compare(stagesFor("reached.webp"), "preview")
            main.browseBurstActive = false
            tryVerify(function() { return requestsFor("reached.webp").length === 2 }, 5000)
            compare(requestsFor("reached.webp")[1].width, 2304)
            compare(stagesFor("passed.webp"), "preview")
            settlePreview(main)
        }

        // The next press must not wait for the larger preview of the photo it leaves.
        function test_mainNextReplacesALargerPreview() {
            const main = makeBrowsing(["left.webp", "after.webp"])
            main.viewerPreferences.fullResolutionRenderingEnabled = false
            main.browseImage(1)
            presentNext(main, "left.webp")
            tryVerify(function() { return requestsFor("left.webp").length === 2 }, 5000)
            main.lastBrowseAtMs = 0
            main.browseImage(1)
            presentNext(main, "after.webp")
            compare(main.displayedFileName, "after.webp")
            settlePreview(main)
        }

        // Opened directly: its preview is shown, and nothing else is requested yet.
        function openDirect(name, info) {
            const main = makeBrowsing([name], info)
            main.loadImageUrl("file:///" + name, true)
            tryVerify(function() { return requestsFor(name).length >= 1 }, 5000)
            release(requestsFor(name)[0])
            tryCompare(main, "displayedFileName", name, 5000)
            return main
        }

        function test_mainUnchangedEditRefreshStillReachesFullDetail_data() {
            return [{ tag: "webp", name: "unchanged.webp" }, { tag: "avif", name: "unchanged.avif" },
                    { tag: "twice", name: "unchanged.webp", again: true }]
        }
        function test_mainUnchangedEditRefreshStillReachesFullDetail(data) {
            const main = openDirect(data.name)
            // Nothing is edited: the refresh asks for the picture already shown,
            // which reports no new image and so cannot resume the promotion.
            main.scheduleEditedPreviewRefresh()
            if (data.again) {
                wait(10)
                main.scheduleEditedPreviewRefresh()
            }
            wait(100)
            settle(main)
            compare(stagesFor(data.name).split(" ").pop(), "full")
            compare(stagesFor(data.name).indexOf("preview preview"), -1)
        }

        function test_mainUnchangedEditRefreshKeepsPreviewOnlyPhotos_data() {
            return [{ tag: "limited", info: { withinBudget: false } },
                    { tag: "full-resolution-off", fullResolutionOff: true }]
        }
        function test_mainUnchangedEditRefreshKeepsPreviewOnlyPhotos(data) {
            const main = makeBrowsing(["bounded.avif"], data.info)
            main.viewerPreferences.fullResolutionRenderingEnabled = !data.fullResolutionOff
            main.loadImageUrl("file:///bounded.avif", true)
            tryVerify(function() { return requestsFor("bounded.avif").length >= 1 }, 5000)
            release(requestsFor("bounded.avif")[0])
            tryCompare(main, "displayedFileName", "bounded.avif", 5000)
            main.scheduleEditedPreviewRefresh()
            wait(200)
            compare(main.previewPhase, true)
            compare(stagesFor("bounded.avif"), "preview")
        }

        function test_mainEditedPreviewStillComesBeforeFullDetail() {
            const main = openDirect("edit.avif")
            const unedited = requestsFor("edit.avif")[0].source.split("&licasa_stage")[0]
            main.editorExposure = .3
            main.scheduleEditedPreviewRefresh()
            // Only requests for the edited picture count: the unedited one may
            // have asked for its full detail just before.
            const edited = function() {
                return requestsFor("edit.avif").filter(function(request) {
                    return request.source.split("&licasa_stage")[0] !== unedited
                }).map(stage).join(" ")
            }
            tryVerify(function() { return edited().length > 0 }, 5000)
            // The edited preview is still decoding. No full request may replace it.
            wait(200)
            compare(edited(), "preview")
            settle(main)
            compare(edited(), "preview full")
        }

        // A drag changes the edit faster than a refresh waits, and faster than
        // some previews decode. It must still show previews before it rests.
        function test_mainEditDragShowsPreviews() {
            const main = openDirect("drag.avif")
            settle(main)
            const unedited = requestsFor("drag.avif")[0].source.split("&licasa_stage")[0]
            const edited = function() {
                return requestsFor("drag.avif").filter(function(request) {
                    return request.source.split("&licasa_stage")[0] !== unedited
                })
            }
            for (let step = 1; step <= 20; ++step) {
                main.editorExposure = step / 40
                main.scheduleEditedPreviewRefresh()
                wait(8)
            }
            // Asked for during the drag, and not replaced while it decodes.
            compare(edited().map(stage).join(" "), "preview")
            compare(edited()[0].cancelled, false)
            verify(Number(FileUrls.queryValue(edited()[0].source, "b")) < .5)
            release(edited()[0])
            // The newest value follows.
            tryVerify(function() { return edited().length > 1 }, 5000)
            compare(Number(FileUrls.queryValue(edited()[1].source, "b")), .5)
        }

        function test_mainUnchangedEditRefreshDoesNotPromoteInABurst() {
            const main = makeBrowsing(["pass.webp"])
            main.browseImage(1)
            // Held here without the idle timer, which would end it in real time.
            main.browseBurstActive = true
            presentNext(main, "pass.webp")
            main.scheduleEditedPreviewRefresh()
            wait(150)
            compare(main.browseBurstActive, true)
            compare(main.previewPhase, true)
            compare(stagesFor("pass.webp"), "preview")
            main.browseBurstActive = false
        }

        function test_mainWithdrawnPromotionRequestsTheLargerPreview() {
            const main = makeBrowsing(["edited.webp"])
            main.browseImage(1)
            presentNext(main, "edited.webp")
            // An edit refresh stops the promotion without changing the photo.
            main.scheduleEditedPreviewRefresh()
            tryVerify(function() { return requestsFor("edited.webp").length === 2 }, 5000)
            compare(stagesFor("edited.webp"), "preview preview")
            compare(requestsFor("edited.webp")[1].width, 2304)
            // While that preview decodes, the refresh must not promote past it.
            wait(150)
            compare(stagesFor("edited.webp"), "preview preview")
            settle(main)
            compare(stagesFor("edited.webp"), "preview preview full")
        }

        function test_mainResolutionSwitchedOffDuringPromotionDelay() {
            const main = makeBrowsing(["switched.webp"])
            main.browseImage(1)
            presentNext(main, "switched.webp")
            main.viewerPreferences.fullResolutionRenderingEnabled = false
            // The promotion already under way still completes, as before.
            settle(main)
            compare(stagesFor("switched.webp"), "preview full")
        }

        function test_mainEditorAndSourceChangesStillRequestPreviews() {
            const main = makeBrowsing(["panel.webp"])
            main.browseImage(1)
            presentNext(main, "panel.webp")
            main.setEditPanelOpen(true)
            tryVerify(function() { return requestsFor("panel.webp").length === 2 }, 5000)
            compare(stagesFor("panel.webp"), "preview preview")
            compare(requestsFor("panel.webp")[1].width, 2304)
            verify(requestsFor("panel.webp")[1].source.indexOf("&ew=1") >= 0)
        }

        function test_mainResizeDuringBrowsing() {
            const main = makeBrowsing(["resized.webp"])
            const image = findChild(main, "imageViewport")
            main.browseImage(1)
            tryVerify(function() { return requestsFor("resized.webp").length === 1 }, 5000)
            // The size changes while the first preview is loading: that preview
            // was made for another window and is requested again, as before.
            image.width = 1600
            release(requestsFor("resized.webp")[0])
            const previews = function() { return previewsAtTheirOwnSize(requestsFor("resized.webp")) }
            tryVerify(function() { return previews().length === 2 }, 5000)
            compare(previews()[1].width, main.burstPreviewSize().width)
            release(previews()[1])
            tryCompare(main, "browseImageReadyForFrame", true, 5000)
            main.frameSwapped()
            // A further resize while promotion is due needs no third preview.
            image.width = 1500
            settle(main)
            compare(previews().length, 2)
            compare(requestsFor("resized.webp").filter(function(request) {
                return stage(request) === "full" }).length, 1)
        }

        function test_mainLifecycleStopLeavesNoDeferredRequest() {
            const main = makeBrowsing(["stopped.webp"])
            const image = findChild(main, "imageViewport")
            main.browseImage(1)
            presentNext(main, "stopped.webp")
            tryCompare(image, "previewRefreshDeferred", true, 5000)
            main.stopOptionalWorkForLifecycle()
            wait(300)
            compare(stagesFor("stopped.webp"), "preview")
            compare(image.decodePending, false)
        }

        function test_mainClearDuringPromotionDelay() {
            const main = makeBrowsing(["cleared.webp"])
            const image = findChild(main, "imageViewport")
            main.browseImage(1)
            presentNext(main, "cleared.webp")
            tryCompare(image, "previewRefreshDeferred", true, 5000)
            main.clearImageState()
            wait(300)
            compare(stagesFor("cleared.webp"), "preview")
            compare(image.previewRefreshDeferred, false)
            compare(image.readyPreviewSource, "")
        }

        function test_mainLoadAndClearRetirePendingNeighborRefresh() {
            const main = makeMain()
            const manager = main.windowManager
            main.loadImageUrl("file:///selected.png", true)
            release(requests(1)[0])
            tryCompare(main, "nearbyPreviewsReadyForFrame", true, 5000)
            main.formatSupport.directoryIndexReady()
            wait(0)
            compare(manager.nearbyRequests.length, 0)
            main.loadImageUrl("file:///replacement.png", true)
            compare(main.nearbyPreviewsReadyForFrame, false)
            main.frameSwapped()
            wait(0)
            compare(manager.nearbyRequests.length, 0)
            findChild(main, "imageViewport").sourceOverride =
                "image://previewtest/replacement?licasa_stage=full"
            tryVerify(function() {
                return testPreviewRequests.requests().some(function(request) {
                    return request.source.indexOf("replacement") >= 0
                        && !request.cancelled && !request.finished
                })
            }, 5000)
            release(testPreviewRequests.requests().filter(function(request) {
                return request.source.indexOf("replacement") >= 0
                    && !request.cancelled && !request.finished
            })[0])
            tryCompare(main, "nearbyPreviewsReadyForFrame", true, 5000)
            main.formatSupport.directoryIndexReady()
            wait(0)
            compare(main.nearbyPreviewsRefreshPending, true)
            compare(manager.nearbyRequests.length, 0)
            main.clearImageState()
            compare(main.nearbyPreviewsAwaitingFrame, false)
            compare(main.nearbyPreviewsRefreshPending, false)
            main.frameSwapped()
            wait(0)
            compare(manager.nearbyRequests.length, 0)
        }
        function make(sourceFile) {
            const source = sourceFile || "file:///photo.png"
            viewport = createTemporaryObject(viewportComponent, visualRoot, {
                sourceFile: source,
                providerSource: "image://previewtest/" + FileUrls.fileName(source)
            })
            verify(viewport)
            return viewport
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
        function readyPreview() {
            const preview = requests(1)[0]
            compare(stage(preview), "preview")
            release(preview)
            tryCompare(viewport, "imageStatus", Image.Ready, 5000)
            return requests(2)[1]
        }

        function test_formatPolicy_data() {
            return [
                { tag: "png", url: "file:///UPPER.PNG", previewFirst: true },
                { tag: "ppm", url: "file:///photo.ppm", previewFirst: true },
                { tag: "pnm", url: "file:///photo.pnm", previewFirst: true },
                { tag: "pgm", url: "file:///photo.pgm", previewFirst: true },
                { tag: "pbm", url: "file:///photo.pbm", previewFirst: true },
                { tag: "raw", url: "file:///photo.dng", previewFirst: false },
                { tag: "jpeg", url: "file:///photo.jpg", previewFirst: false }
            ]
        }
        function test_formatPolicy(data) {
            make(data.url)
            compare(viewport.previewFirstPreloadEnabled, data.previewFirst)
            const first = requests(data.previewFirst ? 1 : 2)
            if (data.previewFirst) {
                compare(first.length, 1)
                compare(stage(first[0]), "preview")
                compare(FileUrls.queryValue(first[0].source, "licasa_parallel"), "")
                compare(viewport.speculativeFullKey, "")
                compare(String(findChild(viewport, "staticImageC").source), "")
            } else {
                compare(first.length, 2)
                verify(first.some(function(request) {
                    return FileUrls.queryValue(request.source, "licasa_parallel") === "preview"
                }))
                verify(first.some(function(request) {
                    return FileUrls.queryValue(request.source, "licasa_parallel") === "full"
                }))
            }
        }

        function test_previewStartsFullBeforeReadySignalAndReusesC() {
            make()
            const c = findChild(viewport, "staticImageC")
            const readyStates = []
            viewport.imageReady.connect(function() {
                readyStates.push({ slot: viewport.activeImageSlot, full: String(c.source) })
            })
            const first = requests(1)
            compare(first.length, 1)
            compare(String(c.source), "")
            const full = readyPreview()
            compare(readyStates.length, 1)
            verify(readyStates[0].slot !== 2)
            compare(readyStates[0].full, viewport.fullRequestKey())
            compare(stage(full), "full")
            compare(FileUrls.queryValue(full.source, "licasa_parallel"), "")
            const key = viewport.fullRequestKey()
            release(full)
            tryCompare(c, "status", Image.Ready, 5000)
            verify(viewport.activeImageSlot !== 2)
            viewport.previewPhase = false
            compare(viewport.fullRequestKey(), key)
            tryCompare(viewport, "activeImageSlot", 2, 5000)
            compare(String(c.source), key)
            compare(testPreviewRequests.requests().length, 2)
            compare(viewport.activeParallelPairId, "")
        }

        function test_navigationCancelsOldPreloadAndIgnoresItsCompletion() {
            make()
            const oldFull = readyPreview()
            viewport.providerSource = "image://previewtest/next.png"
            const next = requests(3)[2]
            tryVerify(function() { return testPreviewRequests.requests()[1].cancelled }, 5000)
            verify(viewport.activeRequestKey.indexOf("photo.png") >= 0)
            release(next)
            tryVerify(function() { return viewport.activeRequestKey.indexOf("next.png") >= 0 }, 5000)
            const newFull = requests(4)[3]
            verify(newFull.source.indexOf("next.png") >= 0)
            verify(viewport.activeImageSlot !== 2)
            compare(FileUrls.queryValue(newFull.source, "licasa_parallel"), "")
            // Releasing an already cancelled response cannot activate its old C raster.
            testPreviewRequests.release(oldFull.id, false)
            verify(viewport.activeRequestKey.indexOf("next.png") >= 0)
            release(newFull)
            viewport.previewPhase = false
            tryCompare(viewport, "activeImageSlot", 2, 5000)
            verify(viewport.activeRequestKey.indexOf("next.png") >= 0)
        }

        function test_clearCancelsFullWithoutReopening() {
            make()
            readyPreview()
            viewport.releaseStaticImages()
            tryVerify(function() { return testPreviewRequests.requests()[1].cancelled }, 5000)
            compare(viewport.activeImageSlot, -1)
            compare(viewport.pendingImageSlot, -1)
            compare(viewport.speculativeFullKey, "")
            compare(String(findChild(viewport, "staticImageC").source), "")
            compare(viewport.imageStatus, Image.Loading)
            compare(testPreviewRequests.requests().length, 2)
        }

        function test_enablingAfterBrowsePreloadsWithoutRepeatingPreview() {
            make()
            viewport.previewFirstPreloadEnabled = false
            viewport.parallelFullResolutionEnabled = false
            const preview = requests(1)[0]
            release(preview)
            tryCompare(viewport, "imageStatus", Image.Ready, 5000)
            compare(testPreviewRequests.requests().length, 1)
            const key = viewport.activeRequestKey
            viewport.previewFirstPreloadEnabled = true
            const full = requests(2)[1]
            compare(stage(full), "full")
            compare(viewport.activeRequestKey, key)
            viewport.previewFirstPreloadEnabled = false
            tryVerify(function() { return testPreviewRequests.requests()[1].cancelled }, 5000)
            compare(testPreviewRequests.requests().length, 2)
            viewport.previewFirstPreloadEnabled = true
            const resumed = requests(3)[2]
            compare(stage(resumed), "full")
            compare(viewport.activeRequestKey, key)
            release(resumed)
            viewport.previewPhase = false
            tryCompare(viewport, "activeImageSlot", 2, 5000)
            compare(testPreviewRequests.requests().length, 3)
        }

        // Leaving browse mode changes the preview size and the hand-off flag of
        // a photo whose smaller preview is already shown.
        function readyBrowsePreview(sourceFile) {
            make(sourceFile || "file:///photo.jpg")
            viewport.parallelFullResolutionEnabled = false
            viewport.previewFirstPreloadEnabled = false
            release(requests(1)[0])
            tryCompare(viewport, "imageStatus", Image.Ready, 5000)
            compare(testPreviewRequests.requests().length, 1)
            viewport.promotionScheduled = true
            viewport.previewSourceWidth = 320
            viewport.previewSourceHeight = 240
            viewport.fullBaseHandoffEnabled = true
        }

        function test_scheduledPromotionKeepsTheShownPreview_data() {
            return [{ tag: "plain", name: "photo.jpg" }, { tag: "escaped", name: "a #?% \u00fc.jpg" }]
        }
        function test_scheduledPromotionKeepsTheShownPreview(data) {
            readyBrowsePreview("file:///" + encodeURIComponent(data.name))
            tryCompare(viewport, "previewRefreshDeferred", true, 5000)
            compare(testPreviewRequests.requests().length, 1)
            compare(viewport.decodePending, false)
            viewport.previewPhase = false
            viewport.promotionScheduled = false
            const full = requests(2)[1]
            compare(stage(full), "full")
            compare(viewport.previewRefreshDeferred, false)
            release(full)
            tryVerify(function() { return viewport.activeRequestKey.indexOf("stage=full") >= 0 }, 5000)
            compare(testPreviewRequests.requests().length, 2)
        }

        function test_withdrawnPromotionRequestsTheDeferredPreview() {
            readyBrowsePreview()
            tryCompare(viewport, "previewRefreshDeferred", true, 5000)
            viewport.promotionScheduled = false
            const larger = requests(2)[1]
            compare(stage(larger), "preview")
            compare(larger.width, 320)
            compare(viewport.previewRefreshDeferred, false)
            release(larger)
            tryVerify(function() { return viewport.activeRequestKey.indexOf("licasa_width=320") >= 0 }, 5000)
            // Scheduling or withdrawing again asks for nothing new.
            viewport.promotionScheduled = true
            viewport.promotionScheduled = false
            wait(50)
            compare(testPreviewRequests.requests().length, 2)
        }

        function test_scheduledPromotionStillRequestsOtherRasters_data() {
            return [
                { tag: "photo", change: function() { viewport.providerSource = "image://previewtest/other.jpg" },
                  stage: "preview" },
                { tag: "edit", change: function() { viewport.providerSource += "?e=1" }, stage: "preview" },
                { tag: "longer-name", change: function() { viewport.providerSource += "x" }, stage: "preview" },
                { tag: "raw-fast", change: function() { viewport.rawFastPhase = true }, stage: "raw-fast" },
                { tag: "override", change: function() {
                      viewport.sourceOverride = "image://previewtest/override?licasa_stage=preview"
                  }, stage: "preview" }
            ]
        }
        function test_scheduledPromotionStillRequestsOtherRasters(data) {
            readyBrowsePreview()
            tryCompare(viewport, "previewRefreshDeferred", true, 5000)
            data.change()
            const other = requests(2)[1]
            compare(stage(other), data.stage)
            compare(viewport.previewRefreshDeferred, false)
        }

        function test_scheduledPromotionNeedsAReadyPreview() {
            make("file:///photo.jpg")
            viewport.parallelFullResolutionEnabled = false
            const first = requests(1)[0]
            viewport.promotionScheduled = true
            viewport.previewSourceWidth = 320
            viewport.fullBaseHandoffEnabled = true
            // Nothing is shown yet, so the request for the new size goes out.
            tryVerify(function() {
                return previewsAtTheirOwnSize(testPreviewRequests.requests()).length === 2
            }, 5000)
            const larger = previewsAtTheirOwnSize(testPreviewRequests.requests())[1]
            compare(larger.width, 320)
            compare(viewport.previewRefreshDeferred, false)
            tryVerify(function() { return testPreviewRequests.requests()[0].cancelled }, 5000)
            verify(first.source !== larger.source)
        }

        function test_scheduledPromotionDoesNotHoldBackFullDetail() {
            readyBrowsePreview()
            tryCompare(viewport, "previewRefreshDeferred", true, 5000)
            viewport.previewPhase = false
            compare(stage(requests(2)[1]), "full")
            compare(viewport.promotionScheduled, true)
        }

        function test_scheduledPromotionLeavesALoadingRequestAlone() {
            readyBrowsePreview()
            tryCompare(viewport, "previewRefreshDeferred", true, 5000)
            viewport.promotionScheduled = false
            compare(requests(2)[1].width, 320)
            viewport.promotionScheduled = true
            viewport.previewSourceWidth = 480
            viewport.fullBaseHandoffEnabled = false
            tryVerify(function() {
                return previewsAtTheirOwnSize(testPreviewRequests.requests()).some(function(request) {
                    return request.width === 480
                })
            }, 5000)
            compare(viewport.previewRefreshDeferred, false)
        }

        function test_onlyAPreviewStandsInForThePreview_data() {
            return [{ tag: "full", rawFast: false }, { tag: "raw-fast", rawFast: true }]
        }
        function test_onlyAPreviewStandsInForThePreview(data) {
            make("file:///photo.jpg")
            viewport.parallelFullResolutionEnabled = false
            viewport.previewPhase = false
            viewport.rawFastPhase = data.rawFast
            release(requests(1)[0])
            tryCompare(viewport, "imageStatus", Image.Ready, 5000)
            compare(viewport.readyPreviewSource, "")
            viewport.promotionScheduled = true
            viewport.rawFastPhase = false
            viewport.previewPhase = true
            compare(stage(requests(2)[1]), "preview")
            compare(viewport.previewRefreshDeferred, false)
        }

        function test_clearForgetsTheDeferredPreview() {
            readyBrowsePreview()
            tryCompare(viewport, "previewRefreshDeferred", true, 5000)
            viewport.releaseStaticImages()
            compare(viewport.previewRefreshDeferred, false)
            compare(viewport.readyPreviewSource, "")
        }

        function test_failedFullKeepsTheShownPreview() {
            readyBrowsePreview()
            tryCompare(viewport, "previewRefreshDeferred", true, 5000)
            const key = viewport.activeRequestKey
            viewport.previewPhase = false
            viewport.promotionScheduled = false
            release(requests(2)[1], true)
            tryCompare(viewport, "pendingImageSlot", -1, 5000)
            compare(viewport.imageStatus, Image.Ready)
            compare(viewport.activeRequestKey, key)
        }

        function test_modeChangeWaitsForSameTurnSourcePublication() {
            make("file:///photo.jpg")
            viewport.parallelFullResolutionEnabled = false
            release(requests(1)[0])
            tryCompare(viewport, "imageStatus", Image.Ready, 5000)
            compare(testPreviewRequests.requests().length, 1)
            viewport.sourceFile = "file:///next.png"
            // Main publishes selected-file metadata before its new provider key.
            // That change must not synchronously preload the previous picture.
            compare(String(findChild(viewport, "staticImageC").source), "")
            viewport.providerSource = "image://previewtest/next.png"
            const next = requests(2)[1]
            verify(next.source.indexOf("next.png") >= 0)
            compare(stage(next), "preview")
            release(next)
            const full = requests(3)[2]
            verify(full.source.indexOf("next.png") >= 0)
            compare(stage(full), "full")
            release(full)
            viewport.previewPhase = false
            tryCompare(viewport, "activeImageSlot", 2, 5000)
        }

        function test_navigationPreviewIsUnpairedWithoutCurrentEagerFull() {
            make("file:///photo.dng")
            const pair = requests(2)
            const preview = pair.filter(function(request) { return stage(request) === "preview" })[0]
            release(preview)
            tryCompare(viewport, "imageStatus", Image.Ready, 5000)
            viewport.providerSource = "image://previewtest/next.dng"
            const next = requests(3)[2]
            compare(stage(next), "preview")
            compare(FileUrls.queryValue(next.source, "licasa_parallel"), "")
            compare(FileUrls.queryValue(next.source, "licasa_pair"), "")
            release(next)
            tryVerify(function() { return viewport.activeRequestKey.indexOf("next.dng") >= 0 }, 5000)
            compare(testPreviewRequests.requests().length, 3)
        }

        function test_sourceOverrideSizeChangeReloadsSameUrl() {
            make()
            viewport.providerSource = ""
            viewport.sourceOverride = "image://previewtest/override?licasa_stage=preview"
            viewport.sourceOverrideSize = Qt.size(160, 120)
            const initial = requests(1)[0]
            compare(initial.width, 160)
            compare(initial.height, 120)
            release(initial)
            tryCompare(viewport, "imageStatus", Image.Ready, 5000)
            const key = viewport.activeRequestKey
            viewport.sourceOverrideSize = Qt.size(320, 240)
            const replacement = requests(2)[1]
            compare(replacement.source, initial.source)
            compare(replacement.width, 320)
            compare(replacement.height, 240)
            release(replacement)
            tryVerify(function() { return viewport.pendingImageSlot === -1 }, 5000)
            compare(viewport.activeRequestKey, key)
            compare(testPreviewRequests.requests().length, 2)
        }

        function test_fullErrorFallsBackWhileKeepingReadyPreview() {
            make()
            const full = readyPreview()
            const previewSlot = viewport.activeImageSlot
            release(full, true)
            tryCompare(findChild(viewport, "staticImageC"), "status", Image.Error, 5000)
            viewport.previewPhase = false
            const fallback = requests(3)[2]
            compare(stage(fallback), "full")
            compare(viewport.activeImageSlot, previewSlot)
            compare(viewport.imageStatus, Image.Ready)
            release(fallback)
            tryVerify(function() { return viewport.pendingImageSlot === -1 }, 5000)
            verify(viewport.activeImageSlot !== previewSlot)
            compare(viewport.imageStatus, Image.Ready)
        }

        function test_promotedFullFailureKeepsPresentedPreview() {
            make()
            const full = readyPreview()
            const previewKey = viewport.activeRequestKey
            const previewSlot = viewport.activeImageSlot
            let failures = 0
            viewport.imageRequestFailed.connect(function() { failures += 1 })

            viewport.previewPhase = false
            tryCompare(viewport, "pendingImageSlot", 2, 5000)
            release(full, true)
            tryCompare(viewport, "pendingImageSlot", -1, 5000)
            compare(failures, 1)
            compare(viewport.imageStatus, Image.Ready)
            compare(viewport.activeRequestKey, previewKey)
            compare(viewport.activeImageSlot, previewSlot)
            compare(testPreviewRequests.requests().length, 2)
        }

        function test_failedReplacementKeepsPresentedPreviewAndAllowsNextOpen() {
            make()
            viewport.previewFirstPreloadEnabled = false
            viewport.parallelFullResolutionEnabled = false
            release(requests(1)[0])
            tryCompare(viewport, "imageStatus", Image.Ready, 5000)
            const previewKey = viewport.activeRequestKey
            let failures = 0
            viewport.imageRequestFailed.connect(function() { failures += 1 })

            viewport.providerSource = "image://previewtest/failed.png"
            const replacement = requests(2)[1]
            release(replacement, true)
            tryCompare(viewport, "pendingImageSlot", -1, 5000)
            compare(failures, 1)
            compare(viewport.imageStatus, Image.Ready)
            compare(viewport.activeRequestKey, previewKey)

            viewport.providerSource = "image://previewtest/retry.png"
            release(requests(3)[2])
            tryVerify(function() {
                return viewport.activeRequestKey.indexOf("retry.png") >= 0
            }, 5000)
            compare(viewport.imageStatus, Image.Ready)
            compare(failures, 1)
        }

        function test_newPreviewCanReuseFadingFullSlot() {
            make()
            release(readyPreview())
            viewport.previewPhase = false
            tryCompare(viewport, "activeImageSlot", 2, 5000)
            viewport.previewPhase = true
            viewport.providerSource = "image://previewtest/another.png"
            const preview = requests(3)[2]
            release(preview)
            const full = requests(4)[3]
            verify(viewport.activeImageSlot !== 2)
            verify(viewport.fadingImageSlot !== 2)
            verify(String(findChild(viewport, "staticImageC").source).indexOf("another.png") >= 0)
            release(full)
            viewport.previewPhase = false
            tryCompare(viewport, "activeImageSlot", 2, 5000)
            verify(viewport.activeRequestKey.indexOf("another.png") >= 0)
        }

        function test_presentedPairComesFromActiveRasterDespiteNewGeneration() {
            make("file:///photo.dng")
            const pair = requests(2)
            const preview = pair.filter(function(request) { return stage(request) === "preview" })[0]
            const presented = FileUrls.queryValue(preview.source, "licasa_pair")
            release(preview)
            tryCompare(viewport, "imageStatus", Image.Ready, 5000)
            compare(viewport.activeParallelPairId, presented)
            viewport.parallelPairGeneration += 7
            verify(viewport.parallelPairId !== presented)
            compare(viewport.activeParallelPairId, presented)
            viewport.releaseStaticImages()
            compare(viewport.activeParallelPairId, "")
        }
    }
}
