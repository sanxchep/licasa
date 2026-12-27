import QtQuick
import QtTest
import "../qml"
import "support"

// Side panels, and what Main leaves until a photo is shown.
Item {
    width: 640
    height: 480

    PreloadTestCase {
        name: "ImagePreloadPanels"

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
    }
}
