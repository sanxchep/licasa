import QtQuick
import QtTest
import "../qml"
import "../qml/FileUrls.js" as FileUrls
import "support"

// Previews, full detail and their hand-off in the viewport.
Item {
    id: visualRoot
    width: 640
    height: 480

    PreloadTestCase {
        name: "ImagePreload"

        function test_webpSerialHandoffRequiresNativeEligibility() {
            verify(FileUrls.previewFirstFullResolution("file:///large.webp", 100000000, true))
            verify(!FileUrls.previewFirstFullResolution("file:///extended.webp", 100000000, false))
            verify(!FileUrls.previewFirstFullResolution("file:///unknown.webp", 100000000))
            verify(FileUrls.previewFirstFullResolution("file:///small.webp", 2000000, true))
            verify(!FileUrls.previewFirstFullResolution("file:///huge.webp", 104857601, true))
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
