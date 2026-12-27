import QtQuick
import QtTest
import "../qml"
import "../qml/FileUrls.js" as FileUrls
import "support"

// Next and Previous through a folder.
Item {
    width: 640
    height: 480

    PreloadTestCase {
        name: "ImagePreloadBrowsing"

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
    }
}
