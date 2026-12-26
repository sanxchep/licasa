import QtQuick
import QtQuick.Controls as Controls
import QtTest
import "../qml"
import "support"

Item {
    width: 1400
    height: 1100
    Component { id: windowComponent; EditorWindow {} }
    Component { id: sessionComponent; EditorSession {} }
    Component { id: spyComponent; SignalSpy {} }
    TestCase {
        name: "EditorWorkflows"
        when: windowShown
        property var windows: []
        function cleanup() {
            tryCompare(testImageSaveService, "busy", false, 10000)
            for (const main of windows) main.clearImageState()
            // Deliver queued window events while the windows are still whole: one handed to
            // destroy() keeps receiving them, and its bindings then read null.
            wait(0)
            for (const main of windows) main.destroy()
            windows = []
            testPreviewRequests.reset()
        }
        function window(realFiles) {
            const main = windowComponent.createObject(null, { realFiles: !!realFiles })
            verify(main)
            windows.push(main)
            main.smoothMenuMotionEnabled = false
            main.viewerPreferences.fullResolutionRenderingEnabled = false
            const viewport = findChild(main, "imageViewport")
            if (!realFiles) {
                viewport.sourceOverride = "image://previewtest/editor-workflow?licasa_stage=full"
                main.currentImageUrl = "file:///fixture.png"
                main.residentImageUrl = "file:///fixture.png"
                main.naturalImageSize = Qt.size(640, 480)
            }
            main.width = 1400; main.height = 1100
            main.show(); main.requestActivate()
            tryCompare(main, "active", true)
            main.editPanelOpen = true
            return main
        }
        function input(main, name) {
            const row = findChild(main, "editor" + name + "Control")
            verify(row)
            const field = findChild(row, "adjustmentValueInput")
            verify(field)
            return field
        }
        function type(main, field, value) {
            field.forceActiveFocus()
            tryCompare(main, "activeFocusItem", field)
            field.selectAll()
            testEditor.key(main, Qt.Key_Backspace)
            testEditor.text(main, value)
            compare(field.text, value)
        }
        function spy(target, name) {
            return createTemporaryObject(spyComponent, this, { target: target, signalName: name })
        }
        function buttonNamed(item, text) {
            if (item.visible && item.text === text && typeof item.activate === "function") return item
            if (item.children) for (let i = 0; i < item.children.length; ++i) {
                const found = buttonNamed(item.children[i], text)
                if (found) return found
            }
            return null
        }
        function test_exportBottomAlignmentAndCropLayout_data() {
            return [{tag:"roomy",height:1100},{tag:"compact",height:640}]
        }
        function test_exportBottomAlignmentAndCropLayout(data) {
            const main = realWindow(testEditor.image("layout-" + data.tag + ".png", 997, 613))
            main.height = data.height
            const editor = findChild(main, "editorMenuButton").parent
            const scroll = findChild(main, "editorScrollArea")
            editor.activateTool("export")
            const content = findChild(main, "editorExportContent")
            const action = findChild(main, "editorExportButton")
            wait(0)
            if (data.height > 900) {
                tryVerify(function() { return scroll.contentHeight <= scroll.height + 1 }, 1000,
                    "Export should fit: content=" + scroll.contentHeight + ", viewport=" + scroll.height)
                fuzzyCompare(action.mapToItem(scroll, 0, action.height).y, scroll.height, 1)
            } else {
                verify(scroll.contentHeight > scroll.height)
                action.forceActiveFocus()
                tryVerify(function() {
                    const point = action.mapToItem(scroll, 0, 0)
                    return point.y >= 0 && point.y + action.height <= scroll.height + 1
                })
            }
            waitForRendering(action)
            verify(testEditor.screenshot(main, data.tag + "-export-bottom"))
            editor.activateTool("crop")
            const grid = findChild(main, "editorCropRatioGrid")
            verify(grid)
            const start = findChild(main, "editorStartCropButton")
            compare(start.subtitle, "")
            compare(start.height, 44)
            compare(findChild(main, "editorCropDimensions").color, Qt.color("#282828"))
            let count = 0
            for (let i = 0; i < grid.children.length; ++i) {
                const tile = grid.children[i]
                if (typeof tile.activate !== "function") continue
                verify(tile.x >= 0 && tile.x + tile.width <= grid.width + 1)
                compare(tile.height, 68)
                verify(testEditor.accessible(tile).name.length > 0)
                ++count
            }
            compare(count, 8)
            const custom = findChild(main, "editorCustomAspectChip")
            verify(testEditor.press(custom))
            const fields = findChild(main, "editorCustomAspectFields")
            tryCompare(fields, "visible", true)
            compare(fields.color, Qt.color("#282828"))
            const customApply = findChild(main, "editorApplyCustomAspectChip")
            const customWidth = findChild(main, "customAspectWidthInput")
            compare(customApply.textAlignment, Text.AlignHCenter)
            fuzzyCompare(customApply.mapToItem(fields, 0, customApply.height / 2).y,
                customWidth.mapToItem(fields, 0, customWidth.height / 2).y, 1)
            for (const name of ["customAspectWidthInput","customAspectHeightInput","editorApplyCustomAspectChip"]) {
                const field = findChild(main, name)
                const point = field.mapToItem(fields, 0, 0)
                verify(point.x >= 0 && point.x + field.width <= fields.width + 1)
            }
            scroll.contentY = 0
            waitForRendering(grid)
            verify(testEditor.screenshot(main, data.tag + "-crop-layout"))
            verify(testEditor.press(findChild(main, "editorStartCropButton")))
            compare(main.editorCropMode, true)
            waitForRendering(grid)
            verify(testEditor.screenshot(main, data.tag + "-crop-active"))
        }
        // Opening the panel reloads the photo to warm up the GPU while it moves.
        // The copy that fades out must move along, not stay behind as a double.
        function test_openingEditorKeepsTheReloadOnTheStage() {
            const main = window(true)
            main.editPanelOpen = false
            main.loadImageUrl(testEditor.image("panel-motion.png", 1600, 1200), true)
            const viewport = findChild(main, "imageViewport")
            tryCompare(viewport, "imageStatus", Image.Ready, 10000)
            tryCompare(viewport, "fadingImageSlot", -1)
            tryCompare(main, "editorSourceAvailable", true)
            main.smoothMenuMotionEnabled = true
            main.setEditPanelOpen(true)
            tryVerify(function() { return viewport.fadingImageSlot >= 0 }, 5000)
            const stage = findChild(viewport, "imageStage")
            const outgoing = findChild(viewport, "staticImage" + "ABC"[viewport.fadingImageSlot])
            main.panX += 40
            const expected = stage.mapToItem(viewport, 0, 0)
            const actual = outgoing.mapToItem(viewport, 0, 0)
            fuzzyCompare(actual.x, expected.x, 0.01)
            fuzzyCompare(actual.y, expected.y, 0.01)
            fuzzyCompare(outgoing.width, stage.width, 0.01)
            fuzzyCompare(outgoing.height, stage.height, 0.01)
        }

        function test_cropFooterCommitsOrCancelsDraft_data() {
            const rows = []
            for (const key of [0, Qt.Key_Return, Qt.Key_Space])
                for (const apply of [true, false])
                    rows.push({tag:(apply ? "apply-" : "cancel-") + key, apply:apply, key:key})
            return rows
        }
        function test_cropFooterCommitsOrCancelsDraft(data) {
            const source = testEditor.image("crop-footer-" + data.tag + ".png")
            const digest = testEditor.digest(source), main = realWindow(source)
            const editor = findChild(main, "editorMenuButton").parent
            editor.activateTool("crop")
            main.smoothMenuMotionEnabled = true
            verify(testEditor.press(findChild(main, "editorStartCropButton")))
            compare(main.editorCropMode, true)
            main.updateDraftCrop(.1, .2, .6, .5)
            const footer = findChild(main, "editorFooter")
            tryCompare(footer, "cropProgress", 1)
            const button = findChild(main, data.apply ? "editorApplyCropButton" : "editorCancelCropButton")
            if (data.key) {
                button.forceActiveFocus()
                compare(main.activeFocusItem, button)
                testEditor.key(main, data.key)
            } else {
                verify(testEditor.press(button))
            }
            compare(main.editorCropMode, false)
            tryCompare(footer, "cropProgress", 0)
            fuzzyCompare(main.editorCropX, data.apply ? .1 : 0, .000001)
            fuzzyCompare(main.editorCropY, data.apply ? .2 : 0, .000001)
            fuzzyCompare(main.editorCropWidth, data.apply ? .6 : 1, .000001)
            fuzzyCompare(main.editorCropHeight, data.apply ? .5 : 1, .000001)
            compare(main.editorHasAdjustments, data.apply)
            compare(findChild(main, "editorSaveCopyButton").enabled, true)
            if (data.apply) {
                main.undoEditorChange()
                compare(main.editorCropWidth, 1)
                compare(main.editorHasAdjustments, false)
            }
            compare(testEditor.digest(source), digest)
        }
        function test_realCropPresetPixels_data() {
            const rows = []
            for (const turn of [0, 1]) for (const pair of [["1:1",1],["4:3",4/3],["3:2",3/2],["4:5",4/5],["16:9",16/9],["Original",0]])
                rows.push({tag:pair[0]+"-turn"+turn,label:pair[0],ratio:pair[1],turn:turn})
            return rows
        }
        function test_realCropPresetPixels(data) {
            const source = testEditor.image("crop-" + data.label.replace(":", "-") + data.turn + ".png")
            const digest = testEditor.digest(source), main = realWindow(source)
            main.editorQuarterTurns = data.turn
            const panel = findChild(main, "editorMenuButton").parent
            panel.activateTool("crop")
            const button = buttonNamed(main.contentItem, data.label)
            verify(button, data.label); verify(testEditor.press(button))
            verify(main.editorCropMode)
            main.applyDraftCrop()
            const destination = testEditor.destination("crop-output.png")
            const expected = main.editorEditValues()
            main.saveEditedImage(destination)
            tryCompare(testImageSaveService, "busy", false, 10000)
            verify(testEditor.matchesEdits(source, destination, expected))
            const decoded = testEditor.decodedInfo(destination)
            verify(decoded.valid)
            const w = data.turn ? 61 : 97, h = data.turn ? 97 : 61
            const ratio = data.ratio || w/h
            const idealW = Math.min(w,h*ratio), idealH = Math.min(h,w/ratio)
            verify(Math.abs(decoded.width-idealW) <= 2 && Math.abs(decoded.height-idealH) <= 2)
            compare(testEditor.digest(source), digest)
        }
        function test_visibleLooksReachTheirOwnModel_data() {
            return [{tag:"Mono",label:"Mono",key:"saturation",value:-1}, {tag:"Pop",label:"Pop",key:"exposure",value:.06},
                {tag:"Vivid",label:"Vivid",key:"vibrance",value:.32}, {tag:"Cinema",label:"Cinema",key:"vignette",value:.22},
                {tag:"Soft",label:"Soft",key:"soften",value:.08}, {tag:"Original",label:"Original",key:"exposure",value:0}]
        }
        function test_visibleLooksReachTheirOwnModel(data) {
            const main = window(false)
            main.beginEditorInteraction(); main.editorExposure = .8; main.finishEditorInteraction()
            findChild(main, "editorMenuButton").parent.activateTool("looks")
            const button = buttonNamed(main.contentItem, data.label)
            verify(button); verify(testEditor.press(button))
            compare(main.editorEditValues()[data.key], data.value)
            main.undoEditorChange(); compare(main.editorExposure, .8)
            main.redoEditorChange(); compare(main.editorEditValues()[data.key], data.value)
        }
        function test_saveShortcutCommitsBeforeConsent() {
            const main = window(false)
            const field = input(main, "Exposure")
            type(main, field, "25")
            testEditor.key(main, Qt.Key_S, Qt.ControlModifier)
            compare(main.editorExposure, .25)
            const editor = findChild(main, "editorMenuButton").parent
            verify(editor.overwriteConfirmationOpen)
            compare(main.imageSaveService.pending, null)
            verify(testEditor.press(findChild(main, "editorOverwriteNoButton")))
            compare(main.imageSaveService.pending, null)
        }
        function test_accessibleCopyCapturesTypedDraft() {
            const main = window(false)
            type(main, input(main, "Exposure"), "25")
            verify(testEditor.press(findChild(main, "editorSaveCopyButton")))
            verify(main.pendingCopyIntent)
            compare(main.pendingCopyIntent.edits.exposure, .25)
        }
        function test_toolActivationCommitsTypedDraft() {
            const main = window(false)
            type(main, input(main, "Exposure"), "25")
            const editor = findChild(main, "editorMenuButton").parent
            editor.activateTool("export")
            compare(main.editorExposure, .25)
        }
        function test_extremeCropIsRejectedWithoutChangingDraft() {
            const session = createTemporaryObject(sessionComponent, this)
            session.beginCrop()
            session.applyCropRatio(1, 1000, 1000)
            const before = [session.draftCropX, session.draftCropY, session.draftCropWidth, session.draftCropHeight]
            compare(session.applyCropRatio(1000, 1000, 1000), false)
            compare([session.draftCropX, session.draftCropY, session.draftCropWidth, session.draftCropHeight], before)
        }
        function realWindow(source) {
            const main = window(true)
            main.imageSaveService = testImageSaveService
            main.loadImageUrl(source, true)
            const viewport = findChild(main, "imageViewport")
            tryCompare(viewport, "imageStatus", Image.Ready, 10000)
            main.editPanelOpen = true
            return main
        }
        function chooseFile(main, destination) {
            const loader = findChild(main, "saveDialogLoader")
            tryVerify(function() { return loader.item !== null }, 5000)
            const dialog = loader.item
            verify(dialog.visible)
            // Only a file that would be replaced is asked about.
            const replaces = testEditor.exists(destination)
            dialog.selectedFile = destination
            dialog.accepted()
            compare(dialog.confirmationPending, replaces)
            if (replaces) {
                tryCompare(dialog.confirmation, "visible", true)
                tryCompare(dialog.confirmation, "opened", true)
                verify(testEditor.press(dialog.confirmation.standardButton(Controls.Dialog.Save)))
                tryCompare(dialog.confirmation, "visible", false)
            }
            dialog.close()
        }
        function test_everyAdjustmentReachesTheCorrectModelAndSave_data() {
            const rows = []
            for (const name of ["Exposure", "Contrast", "Highlights", "Shadows", "Saturation", "Vibrance", "Warmth", "Tint", "Sharpen", "Soften", "Vignette"])
                rows.push({ tag: name, name: name, key: name === "Soften" ? "soften" : name.toLowerCase(), value: name === "Soften" || name === "Sharpen" || name === "Vignette" ? 13.7 : -13.7 })
            return rows
        }
        function test_everyAdjustmentReachesTheCorrectModelAndSave(data) {
            const main = window(false)
            type(main, input(main, data.name), String(data.value))
            testEditor.key(main, Qt.Key_Enter)
            const edits = main.editorEditValues()
            fuzzyCompare(edits[data.key], data.value / 100, .000001)
            for (const key of ["exposure", "contrast", "highlights", "shadows", "saturation", "vibrance", "warmth", "tint", "sharpen", "soften", "vignette"])
                if (key !== data.key) compare(edits[key], 0)
            testEditor.key(main, Qt.Key_Z, Qt.ControlModifier)
            compare(main.editorEditValues()[data.key], 0)
            testEditor.key(main, Qt.Key_Z, Qt.ControlModifier | Qt.ShiftModifier)
            fuzzyCompare(main.editorEditValues()[data.key], data.value / 100, .000001)
            main.saveEditedImage("file:///copy.png")
            fuzzyCompare(main.imageSaveService.pending.edits[data.key], data.value / 100, .000001)
            main.imageSaveService.complete("")
        }
        function test_resetAndSourceReplacementRetireDraft_data() {
            return [{ tag: "reset", reset: true }, { tag: "source", reset: false }]
        }
        function test_resetAndSourceReplacementRetireDraft(data) {
            const main = window(false)
            const field = input(main, "Exposure")
            type(main, field, "70")
            if (data.reset) main.resetEditorAdjustments()
            else main.clearEditorSessionState(true)
            compare(main.editorExposure, 0)
            compare(field.dirty, false)
            field.finishEditing(true)
            compare(main.editorExposure, 0)
            main.undoEditorChange()
            compare(main.editorExposure, 0)
        }
        function test_realAccessibleCopySavesTypedPixels() {
            const source = testEditor.image("accessible-source.png")
            const digest = testEditor.digest(source)
            const main = realWindow(source)
            type(main, input(main, "Exposure"), "100")
            verify(testEditor.press(findChild(main, "editorSaveCopyButton")))
            compare(main.pendingCopyIntent.edits.exposure, 1)
            const destination = testEditor.destination("accessible-copy.png")
            chooseFile(main, destination)
            tryCompare(testImageSaveService, "busy", false, 10000)
            verify(testEditor.exists(destination))
            compare(testEditor.pixel(destination, 0, 0), [60, 120, 180, 255])
            compare(testEditor.digest(source), digest)
        }
        function test_copyShortcutCancelAndReopenKeepsSnapshot() {
            const main = window(false)
            type(main, input(main, "Exposure"), "31")
            testEditor.key(main, Qt.Key_S, Qt.ControlModifier | Qt.ShiftModifier)
            verify(main.pendingCopyIntent)
            compare(main.pendingCopyIntent.edits.exposure, .31)
            const loader = findChild(main, "saveDialogLoader")
            tryVerify(function() { return loader.item !== null }, 5000)
            loader.item.rejected(); loader.item.close()
            compare(main.imageSaveService.pending, null)
            main.editorExposure = .7
            main.openSaveAsDialog()
            compare(main.pendingCopyIntent.edits.exposure, .7)
            main.editorExposure = .9
            compare(main.pendingCopyIntent.edits.exposure, .7)
            loader.item.rejected(); loader.item.close()
        }
        function test_realExportEveryFormat_data() {
            return testEditor.formats().map(function(f) { return { tag: f.key, format: f.key, suffix: f.suffix } })
        }
        function test_realExportEveryFormat(data) {
            const source = testEditor.image("export-" + data.format + "-source.png")
            const digest = testEditor.digest(source)
            const main = realWindow(source)
            main.editorExposure = .2
            main.editorExportFormat = data.format
            main.editorExportScale = .5
            findChild(main, "editorMenuButton").parent.activateTool("export")
            verify(testEditor.press(findChild(main, "editorExportButton")))
            const destination = testEditor.destination("workflow-export." + data.suffix)
            chooseFile(main, destination)
            tryCompare(testImageSaveService, "busy", false, 10000)
            verify(testEditor.exists(destination))
            const info = testEditor.decodedInfo(destination)
            verify(info.valid)
            compare(info.width, ["ico", "cur", "icns"].indexOf(data.format) >= 0 ? 64 : 49)
            compare(info.height, ["ico", "cur", "icns"].indexOf(data.format) >= 0 ? 64 : 31)
            compare(String(main.residentImageUrl), String(source))
            compare(main.editorExposure, .2)
            compare(testEditor.digest(source), digest)
        }
        function test_realCopyRetainsEligibleSourceFormat_data() { return test_realExportEveryFormat_data() }
        function test_realCopyRetainsEligibleSourceFormat(data) {
            const source = testEditor.formatImage("copy-source-" + data.format, data.format)
            verify(String(source).length > 0)
            const digest = testEditor.digest(source)
            if (data.format === "icns" && !testEditor.inspect(source).withinBudget) {
                // This reader cannot report ICNS dimensions before decoding. Admission
                // must remain bounded, even though exported ICNS readback succeeds.
                const destination = testEditor.destination("unsafe-icns-copy.icns")
                testImageSaveService.save(source, destination, {exposure:.2}, {format:"original",copyOnly:true}, this)
                tryCompare(testImageSaveService, "busy", false, 10000)
                verify(!testEditor.exists(destination))
                compare(testEditor.digest(source), digest)
                return
            }
            const main = realWindow(source)
            main.editorExposure = .2
            main.editorExportFormat = "jpeg"
            main.editorExportScale = 2
            const destination = testEditor.destination("copy-retained." + data.suffix)
            main.saveEditedImage(destination)
            tryCompare(testImageSaveService, "busy", false, 10000)
            verify(testEditor.exists(destination))
            const originalInfo = testEditor.inspect(source)
            const copyInfo = testEditor.inspect(destination)
            compare(copyInfo.width, originalInfo.width)
            compare(copyInfo.height, originalInfo.height)
            compare(copyInfo.format, originalInfo.format)
            compare(testEditor.digest(source), digest)
        }
        function test_realMultiwindowSaveProtectsPeer_data() {
            return ["overwrite", "copy", "export"].map(function(kind) { return {tag:kind, kind:kind} })
        }
        function test_realMultiwindowSaveProtectsPeer(data) {
            const source = testEditor.image("shared-" + data.kind + ".png")
            const before = testEditor.copy(source, "baseline-" + data.kind + ".png")
            const owner = realWindow(source)
            const peer = realWindow(source)
            owner.editorExposure = .2
            peer.beginEditorInteraction(); peer.editorExposure = .7; peer.finishEditorInteraction()
            if (data.kind === "overwrite") owner.saveCurrentImage()
            else {
                if (data.kind === "export") owner.pendingCopyIntent = { source: String(source), revision: owner.imageRevision, edits:owner.editorEditValues(), options:{format:"png",scale:1,copyOnly:true}, kind:"export" }
                owner.saveEditedImage(testEditor.destination("owner-" + data.kind + ".png"))
            }
            tryCompare(testImageSaveService, "busy", false, 10000)
            compare(peer.editorExposure, .7)
            if (data.kind === "overwrite") {
                verify(peer.editorSourceChanged)
                peer.undoEditorChange(); compare(peer.editorExposure, .7)
            } else {
                peer.undoEditorChange(); compare(peer.editorExposure, 0)
                peer.redoEditorChange(); compare(peer.editorExposure, .7)
            }
            const destination = testEditor.destination("peer-" + data.kind + ".png")
            peer.saveEditedImage(destination)
            tryCompare(testImageSaveService, "busy", false, 10000)
            if (data.kind === "overwrite") {
                verify(!testEditor.exists(destination), "A stale source must not silently receive peer edits a second time")
                verify(peer.editorSaveStatus.indexOf("changed") >= 0)
            } else {
                verify(testEditor.matchesEdits(before, destination, {exposure:.7}))
            }
        }
        function test_realLateSavePreservesNewerEditsAndRetry() {
            const source = testEditor.image("late-source.png")
            const main = realWindow(source)
            main.editorExposure = .2
            const destination = testEditor.destination("late-copy.png")
            main.saveEditedImage(destination)
            main.beginEditorInteraction(); main.editorExposure = .8; main.finishEditorInteraction()
            tryCompare(testImageSaveService, "busy", false, 10000)
            compare(main.editorExposure, .8)
            verify(testEditor.matchesEdits(source, destination, {exposure:.2}))
            const failed = testEditor.destination("missing/fail.png")
            main.saveEditedImage(failed)
            tryCompare(testImageSaveService, "busy", false, 10000)
            compare(main.editorExposure, .8)
            verify(!testEditor.exists(failed))
            main.saveEditedImage(testEditor.destination("retry.png"))
            tryCompare(testImageSaveService, "busy", false, 10000)
            verify(testEditor.exists(testEditor.destination("retry.png")))
        }
        function test_peerOverwriteRetainsUncommittedDraft() {
            const source = testEditor.image("peer-draft-source.png")
            const owner = realWindow(source), peer = realWindow(source)
            owner.editorExposure = .2
            type(peer, input(peer, "Contrast"), "25")
            compare(peer.editorContrast, 0)
            owner.saveCurrentImage()
            tryCompare(testImageSaveService, "busy", false, 10000)
            verify(peer.editorSourceChanged)
            compare(peer.editorContrast, .25)
            compare(input(peer, "Contrast").text, "+25")
            verify(!input(peer, "Contrast").dirty)
            compare(owner.editorContrast, 0)
        }
        function test_estimateFreshnessAndErrorRecovery() {
            const main = window(false)
            const panel = findChild(main, "editorMenuButton").parent
            panel.activateTool("export")
            const service = main.imageSaveService
            tryVerify(function() { return service.estimates.length > 0 }, 2000)
            const old = -main.exportEstimateRevision - 1
            service.sizeEstimateReady(main.residentImageUrl, old, 2048, "", main)
            verify(main.exportEstimateText.indexOf("2.0") >= 0)
            service.sizeEstimateReady(main.residentImageUrl, old, 999999, "", this)
            service.sizeEstimateReady("file:///wrong.png", old, 999999, "", main)
            verify(main.exportEstimateText.indexOf("2.0") >= 0)
            main.editorExportQuality = 72
            main.editorExportScale = .5
            main.editorExportFormat = "jpeg"
            compare(main.exportEstimateText, "Estimating…")
            service.sizeEstimateReady(main.residentImageUrl, old, -1, "stale error", main)
            compare(main.exportEstimateText, "Estimating…"); compare(main.editorSaveStatus, "")
            const current = -main.exportEstimateRevision - 1
            service.sizeEstimateReady(main.residentImageUrl, current, -1, "test estimate failure", main)
            compare(main.exportEstimateText, "Size unavailable"); compare(main.editorSaveStatus, "test estimate failure")
            service.sizeEstimateReady(main.residentImageUrl, current, 4096, "", main)
            compare(main.editorSaveStatus, "")
            verify(main.exportEstimateText.indexOf("4.0") >= 0)
            main.setEditPanelOpen(false)
            const closed = main.exportEstimateText
            service.sizeEstimateReady(main.residentImageUrl, current, 999999, "", main)
            compare(main.exportEstimateText, closed)
            main.setEditPanelOpen(true)
            compare(main.exportEstimateText, "Estimating…")
            service.sizeEstimateReady(main.residentImageUrl, current, 999999, "", main)
            compare(main.exportEstimateText, "Estimating…")
            tryVerify(function() { return service.estimates.length >= 2 }, 2000)
            const last = service.estimates[service.estimates.length - 1]
            compare(last.options.format, "jpeg"); compare(last.options.scale, .5)
            verify(last.owner === main)
            panel.activateTool("adjust")
            service.sizeEstimateReady(main.residentImageUrl, last.revision, 999999, "", main)
            compare(main.exportEstimateText, "")
        }
        function test_clipboardPrecisionAndTextUndo_data() {
            return [
                {tag:"negative-zero", draft:"-0.000", expected:0},
                {tag:"precision", draft:"12.3456", expected:.123},
                {tag:"comma-rejected", draft:"12,5", expected:.2},
                {tag:"overflow-rejected", draft:Array(400).join("9"), expected:.2},
                {tag:"trim", draft:"  -10.5  ", expected:-.105}
            ]
        }
        function test_clipboardPrecisionAndTextUndo(data) {
            const main = window(false), field = input(main, "Exposure")
            main.beginEditorInteraction(); main.editorExposure = .2; main.finishEditorInteraction()
            field.forceActiveFocus(); field.selectAll()
            testEditor.clipboard(data.draft); testEditor.key(main, Qt.Key_V, Qt.ControlModifier)
            compare(field.text, data.draft)
            compare(main.editorExposure, .2)
            testEditor.key(main, Qt.Key_Enter)
            fuzzyCompare(main.editorExposure, data.expected, .000001)
            const a11y = testEditor.accessible(field)
            compare(a11y.name, "Exposure"); compare(a11y.role, 42) // EditableText on both supported Qt versions.
            compare(a11y.value, field.text)
            compare(a11y.description, "-100 to 100%")
            verify(!a11y.invisible && !a11y.disabled)
            type(main, field, "99")
            testEditor.key(main, Qt.Key_Z, Qt.ControlModifier)
            fuzzyCompare(main.editorExposure, data.expected, .000001)
            testEditor.key(main, Qt.Key_Escape)
            fuzzyCompare(main.editorExposure, data.expected, .000001)
        }
        function test_drawerBoundsFocusWheelAndReversal_data() {
            return [{tag:"normal",w:1400,h:1000,smooth:true}, {tag:"short-narrow",w:420,h:480,smooth:false}]
        }
        function test_drawerBoundsFocusWheelAndReversal(data) {
            const main = realWindow(testEditor.image("layout-source.png"))
            main.width = data.w; main.height = data.h
            main.smoothMenuMotionEnabled = data.smooth
            const editor = findChild(main, "editorMenuButton").parent
            const frame = findChild(main, "editorPanel"), scroll = findChild(main, "editorScrollArea")
            tryCompare(frame, "revealProgress", 1)
            verify(findChild(main, "notificationCenter").z < editor.z)
            verify(frame.x >= 0 && frame.x + frame.width <= main.width + 1)
            tryVerify(function() { return frame.y >= 0 && frame.y + frame.height <= main.height + 1 }, 1000, [frame.y,frame.height,main.height].join(","))
            const names = {}
            input(main, "Exposure").forceActiveFocus()
            for (let i = 0; i < 100; ++i) {
                const focus = main.activeFocusItem
                if (focus && focus.objectName === "adjustmentValueInput") {
                    const label = testEditor.accessible(focus).name; names[label] = true
                    const point = focus.mapToItem(scroll, 0, 0)
                    verify(point.y >= -1 && point.y + focus.height <= scroll.height + 1, label + " must scroll into view")
                    verify(focus.width >= 60)
                }
                testEditor.key(main, Qt.Key_Tab)
            }
            for (const label of ["Exposure","Contrast","Highlights","Shadows","Saturation","Vibrance","Warmth","Tint","Sharpen","Soften","Vignette"]) verify(names[label], label + " reachable")
            const exposure = input(main, "Exposure")
            type(main, exposure, "22")
            testEditor.key(main, Qt.Key_Backtab)
            compare(main.editorExposure, .22); verify(main.activeFocusItem !== exposure)
            const zoom = main.currentScale
            scroll.contentY = 0
            mouseWheel(frame, 8, frame.height / 2, 0, 120, Qt.NoButton)
            compare(scroll.contentY, 0); compare(main.currentScale, zoom)
            scroll.contentY = Math.max(0, scroll.contentHeight - scroll.height)
            const bottom = scroll.contentY
            mouseWheel(frame, 8, frame.height / 2, 0, -120, Qt.NoButton)
            compare(scroll.contentY, bottom); compare(main.currentScale, zoom)
            main.requestImageOverwrite()
            verify(editor.overwriteConfirmationOpen)
            compare(main.activeFocusItem.objectName, "editorOverwriteNoButton")
            for (let i = 0; i < 6; ++i) {
                testEditor.key(main, Qt.Key_Tab)
                verify(["editorOverwriteYesButton","editorOverwriteNoButton"].indexOf(main.activeFocusItem.objectName) >= 0)
            }
            waitForRendering(frame)
            verify(testEditor.screenshot(main, data.tag + "-warning"))
            testEditor.key(main, Qt.Key_Escape); verify(!editor.overwriteConfirmationOpen)
            for (const tool of ["crop", "looks", "export", "adjust", "export"]) {
                editor.activateTool(tool); main.setEditPanelOpen(false); main.setEditPanelOpen(true)
                tryCompare(frame, "revealProgress", 1)
                compare(main.activeFocusItem.objectName, "editorToolTab_" + tool)
            }
            tryCompare(findChild(main, "editorFooter"), "visible", false)
            for (let i = 0; i < 80; ++i) {
                testEditor.key(main, Qt.Key_Tab)
                verify(main.activeFocusItem.objectName !== "editorSaveButton" && main.activeFocusItem.objectName !== "editorSaveCopyButton")
            }
            verify(testEditor.press(findChild(main, "editorExportAdvanced")))
            const dpi = findChild(main, "editorExportDpi")
            dpi.forceActiveFocus()
            waitForRendering(frame)
            tryVerify(function() {
                const point = dpi.mapToItem(scroll, 0, 0)
                return point.y >= -1 && point.y + dpi.height <= scroll.height + 1
            }, 1000, "Expanded Advanced must keep the focused DPI field in view")
            verify(testEditor.screenshot(main, data.tag + "-advanced"))
            const action = findChild(main, "editorExportButton")
            action.forceActiveFocus()
            waitForRendering(frame)
            verify(testEditor.screenshot(main, data.tag + "-export-focus"))
            mouseMove(action, action.width / 2, action.height / 2)
            waitForRendering(frame)
            verify(testEditor.screenshot(main, data.tag + "-export-hover"))
        }
        function test_sourceChangedWhileDialogOpenCannotSaveStaleIntent() {
            const source = testEditor.image("dialog-stale.png")
            const main = realWindow(source)
            main.editorExposure = .3
            main.openSaveAsDialog()
            const changed = testEditor.image("dialog-stale.png", 83, 51)
            const digest = testEditor.digest(changed)
            const destination = testEditor.destination("stale-dialog-copy.png")
            chooseFile(main, destination)
            tryCompare(testImageSaveService, "busy", false, 10000)
            verify(!testEditor.exists(destination)); compare(testEditor.digest(source), digest)
            compare(main.editorExposure, .3); verify(main.editorSourceChanged)
            main.loadImageUrl(source, true)
            tryCompare(main, "editorSourceChanged", false)
        }
        function navigationWindow(source) {
            const main = window(true)
            main.editPanelOpen = false
            main.formatSupport = testFormatSupport
            main.imageSaveService = testImageSaveService
            main.loadImageUrl(source, true)
            compare(main.fullScreenMode, true)
            tryCompare(findChild(main, "imageViewport"), "imageStatus", Image.Ready, 10000)
            return main
        }
        function test_customRatioEditorYieldsToOtherChoices() {
            const main = realWindow(testEditor.image("custom-then-preset.png", 120, 80))
            findChild(main, "editorMenuButton").parent.activateTool("crop")
            const custom = findChild(main, "editorCustomAspectChip")
            // Repeater delegates are visual children only, so look in the grid.
            const square = Array.prototype.find.call(findChild(main, "editorCropRatioGrid").children,
                function(tile) { return tile.objectName === "editorCropRatio_square" })
            const fields = findChild(main, "editorCustomAspectFields")
            verify(square)
            verify(testEditor.press(custom))
            tryCompare(fields, "visible", true)

            verify(testEditor.press(square))
            compare(main.cropAspectPreset, "square")
            compare(square.checked, true)
            compare(custom.checked, false)
            compare(fields.visible, false)

            // Leaving crop mode retires the editor too.
            verify(testEditor.press(custom))
            tryCompare(fields, "visible", true)
            main.cancelCropMode()
            compare(main.editorCropMode, false)
            tryCompare(fields, "visible", false)
            compare(custom.checked, false)
        }
        function test_customCropRatioThroughFields_data() {
            const decimal = Qt.locale().decimalPoint
            const rows = []
            for (const action of ["click", "enter-width", "enter-height"])
                rows.push({tag: "decimal-" + action, action: action, width: "1" + decimal + "5", height: "1", ratio: 1.5})
            rows.push(
                {tag: "integer", action: "click", width: "7", height: "5", ratio: 1.4},
                {tag: "grouped-integer", action: "click", width: "1" + Qt.locale().groupSeparator + "234", height: "1000", ratio: 1.234},
                {tag: "three-decimals", action: "click", width: "1" + decimal + "125", height: "1", ratio: 1.125},
                {tag: "lower-value-bound", action: "click", width: "0" + decimal + "01", height: "0" + decimal + "01", ratio: 1},
                {tag: "upper-value-bound", action: "click", width: "9999", height: "9999", ratio: 1},
                {tag: "image-ratio-bound", action: "click", width: "50", height: "1", ratio: 50}
            )
            for (const [tag, width, fieldAccepts] of [
                ["empty", "", false],
                ["zero", "0", false],
                ["malformed", "1" + decimal + "5" + decimal + "2", false],
                ["too-precise", "1" + decimal + "2345", false],
                ["below-minimum", "0" + decimal + "009", false],
                ["above-maximum", "10000", false],
                ["too-wide", "51", true]
            ]) {
                rows.push({tag: tag, action: "invalid", width: width, height: "1", fieldAccepts: fieldAccepts})
            }
            return rows
        }
        function test_customCropRatioThroughFields(data) {
            const main = realWindow(testEditor.image("custom-ratio-" + data.tag + ".png", 120, 120))
            const editor = findChild(main, "editorMenuButton").parent
            editor.activateTool("crop")
            verify(testEditor.press(findChild(main, "editorStartCropButton")))
            compare(main.editorCropMode, true)
            main.updateDraftCrop(.1, .2, .6, .5)
            const originalDraft = [main.draftCropX, main.draftCropY, main.draftCropWidth, main.draftCropHeight]
            const originalEdit = JSON.stringify(main.editorEditValues())
            const ratioSpy = spy(editor, "customCropAspectRatioRequested")
            verify(testEditor.press(findChild(main, "editorCustomAspectChip")))

            const width = findChild(main, "customAspectWidthInput")
            const height = findChild(main, "customAspectHeightInput")
            const apply = findChild(main, "editorApplyCustomAspectChip")
            tryCompare(main, "activeFocusItem", width)
            type(main, height, data.height)
            if (data.action === "invalid") {
                // Paste the candidate as a unit. A validator can reject part
                // of typed input and leave a valid prefix in the field.
                width.forceActiveFocus()
                width.selectAll()
                testEditor.key(main, Qt.Key_Backspace)
                testEditor.clipboard(data.width)
                if (data.width.length > 0)
                    testEditor.key(main, Qt.Key_V, Qt.ControlModifier)
            } else {
                type(main, width, data.width)
            }
            const widthAccepted = width.acceptableInput
            const heightAccepted = height.acceptableInput
            const applyEnabled = apply.enabled
            const inputText = width.text
            if (data.action === "click" || data.action === "invalid") {
                editor.revealFocusedItem(apply)
                verify(waitForRendering(apply))
                mouseClick(apply)
            }
            if (data.action !== "click") {
                const field = data.action === "enter-height" ? height : width
                field.forceActiveFocus()
                testEditor.key(main, data.action === "enter-height" ? Qt.Key_Enter : Qt.Key_Return)
            }
            const received = ratioSpy.count ? ratioSpy.signalArguments[0][0] : 0
            console.info("custom crop ratio " + data.tag + " Qt locale=" + Qt.locale().name
                         + " validators=" + width.validator.locale + "/" + height.validator.locale
                         + " width=" + inputText + " acceptable=" + widthAccepted + "/" + heightAccepted
                         + " Apply=" + applyEnabled + " ratio=" + received + " draftActive=" + main.editorCropMode)
            compare(width.validator.locale, Qt.locale().name)
            compare(height.validator.locale, width.validator.locale)
            compare(heightAccepted, true)
            if (data.action === "invalid") {
                compare(widthAccepted, data.fieldAccepts)
                compare(applyEnabled, false)
                compare(ratioSpy.count, 0)
                compare(main.editorCropMode, true)
                compare(main.cropAspectPreset, "free")
                compare([main.draftCropX, main.draftCropY, main.draftCropWidth, main.draftCropHeight], originalDraft)
                compare(JSON.stringify(main.editorEditValues()), originalEdit)
            } else {
                compare(widthAccepted, true)
                compare(applyEnabled, true)
                compare(ratioSpy.count, 1)
                fuzzyCompare(received, data.ratio, 0.000001)
                compare(main.cropAspectPreset, "custom")
                compare(main.editorCropMode, true)
                fuzzyCompare(main.draftCropWidth / main.draftCropHeight, data.ratio, 0.000001)
            }
        }
        function test_saveRefusedWhileAnotherWindowSaves_data() {
            return [{ tag: "copy-dialog", dialog: true }, { tag: "shortcut-save", dialog: false }]
        }
        function test_saveRefusedWhileAnotherWindowSaves(data) {
            // The save service is shared. A request that was already past its
            // picker or confirmation must not vanish while another window saves.
            const source = testEditor.image("busy-elsewhere/source.png")
            const first = testEditor.destination("busy-elsewhere/first.png")
            const refused = testEditor.destination("busy-elsewhere/refused.png")
            const digest = testEditor.digest(source)
            const owner = navigationWindow(source)
            const other = navigationWindow(source)
            other.editorExposure = 0.4
            if (data.dialog)
                other.openSaveAsDialog(true)
            verify(testEditor.holdProcessing())
            try {
                owner.saveEditedImage(first)
                compare(testImageSaveService.busy, true)
                if (data.dialog)
                    chooseFile(other, refused)
                else
                    other.saveCurrentImage()
                const results = findChild(other, "notificationCenter").notifications.filter(function(entry) {
                    return entry.operationKey === "save"
                })
                compare(results.length, 1)
                compare(results[0].category, "error")
                compare(results[0].title, "Image could not be saved")
                compare(results[0].detail, "Another image is still being saved.")
                compare(other.editorSaveStatus, "Another image is still being saved.")
                // The unsaved draft keeps this window from closing over it.
                other.close()
                verify(other.visible)
            } finally {
                testEditor.releaseProcessing()
            }
            tryCompare(testImageSaveService, "busy", false, 10000)
            verify(testEditor.exists(first))
            verify(!testEditor.exists(refused))
            compare(testEditor.digest(source), digest)
            compare(other.editorExposure, 0.4)
        }
        function test_colorManagementSettingReachesEveryWindow() {
            const first = window(false)
            const second = window(false)
            // Shared as in the application. The window destroyed last owns it.
            first.viewerPreferences = second.viewerPreferences
            second.viewerPreferences.colorManagedRenderingEnabled = false
            verify(first.renderedProviderSource.indexOf("&cm=0") >= 0, first.renderedProviderSource)
            verify(second.renderedProviderSource.indexOf("&cm=0") >= 0, second.renderedProviderSource)
            second.viewerPreferences.colorManagedRenderingEnabled = true
            verify(first.renderedProviderSource.indexOf("&cm=1") >= 0, first.renderedProviderSource)
        }
        function test_hiddenWindowShowsARefusedOpen() {
            const main = window(false)
            main.formatSupport = testFormatSupport
            findChild(main, "imageViewport").sourceOverride = ""
            // As closing to the background does it.
            main.clearImageState()
            main.visible = false
            verify(!main.hasAssignedImage())
            main.loadImageUrl(testEditor.destination("missing.png"))
            tryCompare(main, "visible", true)
            compare(findChild(main, "imageViewport").externalOpenFailed, true)
        }
        function test_localhostFileUrlOpens() {
            const source = String(testEditor.image("localhost.png"))
            const main = navigationWindow(source.replace("file:///", "file://localhost/"))
            compare(String(main.residentImageUrl), source)
        }
        // A wheel tick past the largest scale must not stop the zoom under way.
        function test_zoomTickAtTheLimitKeepsTheRunningZoom() {
            const main = navigationWindow(testEditor.image("zoom-limit.png"))
            tryVerify(function() { return main.hasImage() }, 5000)
            main.zoomByFactor(10000, 700, 550)
            // Still under way when the next tick, past the largest scale, arrives.
            verify(main.currentScale < main.maxScale)
            main.zoomByFactor(2, 700, 550)
            tryCompare(main, "currentScale", main.maxScale, 5000)
        }
        function test_fullscreenFitFollowsLateViewportSize() {
            // A window that has its final size when first shown (nested KWin)
            // sizes the viewport after the photo is ready, with no window resize.
            const source = testEditor.image("late-viewport.png", 1600, 1200)
            const main = window(true)
            main.editPanelOpen = false
            main.imageSaveService = testImageSaveService
            if (!main.fullScreenMode)
                main.setFullScreenState(true)
            tryCompare(main, "fullScreenMode", true)
            const viewport = findChild(main, "imageViewport")
            main.loadImageUrl(source, true)
            tryCompare(viewport, "imageStatus", Image.Ready, 10000)
            viewport.anchors.fill = undefined
            viewport.width = 0
            viewport.height = 0
            main.resetFullscreenView()
            verify(main.fitMode)
            // A one-pixel content area: the photo fits at one pixel wide.
            const tiny = main.currentScale
            compare(tiny, main.fitScaleFor(main.fitPadding))
            viewport.anchors.fill = viewport.parent
            tryCompare(viewport, "width", main.width)
            tryCompare(viewport, "height", main.height)
            verify(main.currentScale > tiny * 10)
            compare(main.currentScale, main.fitScaleFor(main.fitPadding))
        }
        function presentsCurrentRequest(viewport) {
            return decodeURIComponent(viewport.activeRequestKey) === decodeURIComponent(viewport.requestKey())
        }
        function verifyDisplayed(main, filename, color) {
            const viewport = findChild(main, "imageViewport")
            tryCompare(findChild(main, "infoOverlays"), "currentFileName", filename)
            tryVerify(function() {
                const point = viewport.mapToItem(null,
                    (viewport.visibleImageLeft + viewport.visibleImageRight) / 2,
                    (viewport.visibleImageTop + viewport.visibleImageBottom) / 2)
                return Qt.colorEqual(testEditor.windowPixel(main, point), color)
            }, 5000, "Expected rendered pixels from " + filename + " (" + color + ")")
        }
        function test_failedFullscreenNavigationCannotEditOrSaveUnseenFile() {
            const a = testEditor.image("failed-navigation/A.png", 97, 61, false, "#cc2233")
            const b = testEditor.damagedImage("failed-navigation/B.png")
            const aDigest = testEditor.digest(a)
            const bDigest = testEditor.digest(b)
            const main = navigationWindow(a)
            const viewport = findChild(main, "imageViewport")
            const failure = spy(viewport, "imageRequestFailed")
            const failedSave = spy(testImageSaveService, "saveFailed")
            const completed = spy(testImageSaveService, "saveCompleted")
            verify(!testEditor.decodedInfo(b).valid)
            compare(String(testFormatSupport.adjacentImage(a, 1)), String(b))
            verifyDisplayed(main, "A.png", "#cc2233")
            testEditor.key(main, Qt.Key_Right)
            tryVerify(function() { return failure.count > 0 && !main.browseAwaitingFrame }, 10000)
            verifyDisplayed(main, "A.png", "#cc2233")
            compare(main.currentFileName, "B.png")
            const launcher = findChild(main, "editorMenuButton")
            testEditor.key(main, Qt.Key_E)
            testEditor.key(main, Qt.Key_S, Qt.ControlModifier)
            testEditor.key(main, Qt.Key_S, Qt.ControlModifier | Qt.ShiftModifier)
            compare(main.editPanelOpen, false)
            compare(launcher.visible, false)
            compare(main.fileDialogVisible, false)
            compare(main.pendingCopyIntent, null)
            compare(findChild(main, "saveDialogLoader").active, false)
            compare(failedSave.count + completed.count, 0)
            const notice = findChild(main, "notificationCenter")
            compare(notice.toastCategory, "error")
            verify(notice.toastDetail.indexOf("B.png") >= 0)
            compare(testEditor.digest(a), aDigest)
            compare(testEditor.digest(b), bDigest)

            // The failed selection still anchors browsing. Returning to A must
            // make the editor available again, even though its name never changed.
            testEditor.key(main, Qt.Key_Left)
            tryCompare(main, "currentFileName", "A.png")
            tryCompare(launcher, "visible", true)
            verifyDisplayed(main, "A.png", "#cc2233")
            testEditor.key(main, Qt.Key_E)
            type(main, input(main, "Exposure"), "30")
            testEditor.key(main, Qt.Key_Enter)
            verify(testEditor.press(findChild(main, "editorSaveCopyButton")))
            const destination = testEditor.destination("failed-navigation-recovered.png")
            chooseFile(main, destination)
            tryCompare(completed, "count", 1, 10000)
            compare(failedSave.count, 0)
            compare(String(completed.signalArguments[0][0]), String(a))
            verify(testEditor.matchesEdits(a, destination, {exposure: .3}))
            compare(testEditor.digest(a), aDigest)
            compare(testEditor.digest(b), bDigest)
            console.info("failed load: no save for B; unchanged A/B SHA-256=" + aDigest
                         + "," + bDigest + "; recovered A copy " + testEditor.digest(destination))
        }

        function test_successfulFullscreenNavigationSavesBAndKeepsPeerIndependent() {
            const a = testEditor.image("good-navigation/A.png", 97, 61, false, "#cc2233")
            const b = testEditor.image("good-navigation/B.png", 87, 71, false, "#2255bb")
            const peerSource = testEditor.image("good-navigation/D.png", 83, 53, false, "#338844")
            const bBefore = testEditor.copy(b, "good-navigation-b-before.png")
            const aDigest = testEditor.digest(a)
            const bDigest = testEditor.digest(b)
            const peerDigest = testEditor.digest(peerSource)
            const peer = navigationWindow(peerSource)
            verifyDisplayed(peer, "D.png", "#338844")
            testEditor.key(peer, Qt.Key_E)
            type(peer, input(peer, "Exposure"), "20")
            testEditor.key(peer, Qt.Key_Enter)
            const main = navigationWindow(a)
            verifyDisplayed(main, "A.png", "#cc2233")
            testEditor.key(main, Qt.Key_Right)
            verifyDisplayed(main, "B.png", "#2255bb")
            testEditor.key(main, Qt.Key_E)
            type(main, input(main, "Exposure"), "30")
            testEditor.key(main, Qt.Key_Enter)
            const completed = spy(testImageSaveService, "saveCompleted")
            const failed = spy(testImageSaveService, "saveFailed")
            const save = findChild(main, "editorSaveButton")
            const no = findChild(main, "editorOverwriteNoButton")
            const yes = findChild(main, "editorOverwriteYesButton")
            verify(save.enabled)
            verify(testEditor.press(save))
            tryCompare(main, "activeFocusItem", no)
            verify(testEditor.press(no))
            compare(testEditor.digest(b), bDigest)
            verify(testEditor.press(save))
            verify(testEditor.holdProcessing())
            verify(testEditor.press(yes))
            tryCompare(testImageSaveService, "busy", true)
            compare(testEditor.digest(b), bDigest)
            compare(peer.editorExposure, .2)
            testEditor.releaseProcessing()
            tryCompare(completed, "count", 1, 10000)
            compare(failed.count, 0)
            compare(String(completed.signalArguments[0][0]), String(b))
            compare(String(completed.signalArguments[0][1]), String(b))
            compare(completed.signalArguments[0][2], main)
            verify(testEditor.digest(b) !== bDigest)
            verify(testEditor.matchesEdits(bBefore, b, {exposure: .3}))
            compare(testEditor.digest(a), aDigest)
            compare(testEditor.digest(peerSource), peerDigest)
            compare(peer.editorExposure, .2)
            compare(peer.displayedFileName, "D.png")
            const peerDestination = testEditor.destination("good-navigation-peer-copy.png")
            peer.requestActivate()
            tryCompare(peer, "active", true)
            verify(testEditor.press(findChild(peer, "editorSaveCopyButton")))
            chooseFile(peer, peerDestination)
            tryCompare(completed, "count", 2, 10000)
            compare(failed.count, 0)
            compare(String(completed.signalArguments[1][0]), String(peerSource))
            compare(String(completed.signalArguments[1][1]), String(peerDestination))
            compare(completed.signalArguments[1][2], peer)
            verify(testEditor.matchesEdits(peerSource, peerDestination, {exposure: .2}))
            compare(testEditor.digest(peerSource), peerDigest)
            compare(main.displayedFileName, "B.png")
            console.info("successful navigation: B SHA-256 " + bDigest + " -> " + testEditor.digest(b)
                         + "; A " + aDigest + "; D " + peerDigest
                         + "; D copy " + testEditor.digest(peerDestination))
        }
        function test_lateFullscreenNavigationCannotRetargetC() {
            const a = testEditor.image("late-navigation/A.png", 97, 61, false, "#cc2233")
            const b = testEditor.image("late-navigation/B.png", 87, 71, false, "#2255bb")
            const c = testEditor.image("late-navigation/C.png", 83, 53, false, "#6655bb")
            const hashes = [a, b, c].map(function(url) { return testEditor.digest(url) })
            const main = navigationWindow(a)
            const viewport = findChild(main, "imageViewport")
            viewport.sourceOverride = Qt.binding(function() {
                return main.currentFileName === "B.png"
                    ? "image://previewtest/late-B?licasa_stage=full" : ""
            })
            verifyDisplayed(main, "A.png", "#cc2233")
            testEditor.key(main, Qt.Key_Right)
            tryCompare(main, "currentFileName", "B.png")
            let requestId = 0
            tryVerify(function() {
                const request = testPreviewRequests.requests().find(function(entry) {
                    return entry.source.indexOf("late-B") >= 0 && !entry.finished
                })
                if (!request) return false
                requestId = request.id
                return true
            })
            verify(testPreviewRequests.holdAfterCancel(requestId))
            verifyDisplayed(main, "A.png", "#cc2233")
            // Arrow repeats are queued until a frame. Supersede the held request
            // at the same window's replacement entry point used by navigation.
            main.loadImageUrl(c, true)
            verifyDisplayed(main, "C.png", "#6655bb")
            // C's first preview has the smaller browsing size. Its frame ends the
            // browse step and C is asked for again at the size a photo at rest
            // gets. Take the key once the viewport presents that request.
            tryVerify(function() {
                return !main.browseAwaitingFrame && !main.browseBurstActive
                    && !viewport.decodePending && presentsCurrentRequest(viewport)
            }, 5000, "C presented at its at-rest preview size")
            const currentRequest = viewport.activeRequestKey
            verify(currentRequest.indexOf("C.png") >= 0, currentRequest)
            tryVerify(function() {
                return testPreviewRequests.requests().some(function(entry) {
                    return entry.id === requestId && entry.cancelled && !entry.finished
                })
            })
            verify(testPreviewRequests.release(requestId, false))
            tryVerify(function() {
                return testPreviewRequests.requests().some(function(entry) {
                    return entry.id === requestId && entry.finished
                })
            })
            verifyDisplayed(main, "C.png", "#6655bb")
            compare(viewport.activeRequestKey, currentRequest)

            testEditor.key(main, Qt.Key_E)
            type(main, input(main, "Exposure"), "30")
            testEditor.key(main, Qt.Key_Enter)
            testEditor.key(main, Qt.Key_4, Qt.ControlModifier)
            const completed = spy(testImageSaveService, "saveCompleted")
            const failed = spy(testImageSaveService, "saveFailed")
            const exportButton = findChild(main, "editorExportButton")
            verify(exportButton.enabled)
            verify(testEditor.press(exportButton))
            const destination = testEditor.destination("late-navigation-export.png")
            chooseFile(main, destination)
            tryCompare(completed, "count", 1, 10000)
            compare(failed.count, 0)
            compare(String(completed.signalArguments[0][0]), String(c))
            compare(String(completed.signalArguments[0][1]), String(destination))
            compare(completed.signalArguments[0][2], main)
            verify(testEditor.matchesEdits(c, destination, {exposure: .3}))
            compare([a, b, c].map(function(url) { return testEditor.digest(url) }), hashes)
            compare(main.displayedFileName, "C.png")
            console.info("late B: A/B/C SHA-256 " + hashes.join(",")
                         + "; C export " + testEditor.digest(destination))
        }
        // Leaving full screen with a double-click is not a move of the photo.
        function test_doubleClickOutOfFullScreenKeepsThePhotoFitted() {
            const main = navigationWindow(testEditor.image("double-click-out.png", 600, 400))
            const viewport = findChild(main, "imageViewport")
            verify(main.fitMode)
            mouseDoubleClickSequence(viewport, viewport.width / 2, viewport.height / 2, Qt.LeftButton)
            tryCompare(main, "fullScreenMode", false)
            compare(main.fullscreenSavedFitMode, true)
            // Another monitor.
            main.setFullScreenState(true)
            main.width = 1000
            main.height = 700
            tryCompare(main, "fitMode", true)
            compare(main.currentScale, main.fitScaleFor(main.openFitPadding))
            compare(main.panX, 0)
            compare(main.panY, 0)
        }
        // Zoom and position are pixels of the monitor they were set on. That monitor gets them
        // back; one of another size shows the whole photo, fitted and centred.
        function test_fullscreenViewReturnsOnlyAtItsOwnSize_data() {
            return [{ tag: "size arrives at once", late: false }, { tag: "size arrives late", late: true }]
        }
        function test_fullscreenViewReturnsOnlyAtItsOwnSize(data) {
            const main = navigationWindow(testEditor.image("two-monitors.png", 600, 400))
            const viewport = findChild(main, "imageViewport")
            function fullScreenOn(width, height) {
                main.setFullScreenState(true)
                // Until the compositor answers, the window keeps its floating size.
                if (data.late)
                    tryCompare(main, "fitMode", true)
                main.width = width
                main.height = height
                tryCompare(viewport, "width", width)
                tryCompare(viewport, "height", height)
            }
            mouseDrag(viewport, viewport.width / 2, viewport.height / 2, 90, 60, Qt.LeftButton)
            compare(main.fitMode, false)
            compare(main.panX, 90)
            compare(main.panY, 60)
            main.zoomByFactor(1.2, viewport.width / 2, viewport.height / 2)
            tryCompare(main, "currentScale", main.fullscreenTargetScale)
            const scale = main.currentScale
            const panX = main.panX
            const panY = main.panY
            verify(scale > main.fitScaleFor(main.openFitPadding))

            main.setFullScreenState(false)
            verify(main.width !== 1400)
            fullScreenOn(1400, 1100)
            tryCompare(main, "panX", panX)
            compare(main.panY, panY)
            compare(main.currentScale, scale)
            compare(main.fitMode, false)

            main.setFullScreenState(false)
            fullScreenOn(1000, 700)
            tryCompare(main, "fitMode", true)
            compare(main.currentScale, main.fitScaleFor(main.openFitPadding))
            compare(main.panX, 0)
            compare(main.panY, 0)
        }
        // Once the photo is fitted here, the view left on another monitor is no longer wanted.
        function test_fittingDropsTheViewLeftElsewhere_data() {
            return [{ tag: "fit" }, { tag: "editor" }]
        }
        function test_fittingDropsTheViewLeftElsewhere(data) {
            const main = navigationWindow(testEditor.image("fit-elsewhere.png", 600, 400))
            main.moveImage(90, 60)
            main.setFullScreenState(false)
            main.setFullScreenState(true)
            main.width = 1000
            main.height = 700
            tryCompare(main, "fitMode", true)
            if (data.tag === "fit")
                main.fitToWindow()
            else
                main.setEditPanelOpen(true)
            const padding = main.fitPadding
            verify(padding !== main.openFitPadding)
            main.width = 1400
            main.height = 1100
            tryCompare(findChild(main, "imageViewport"), "height", 1100)
            compare(main.fitMode, true)
            compare(main.fitPadding, padding)
            compare(main.panX, 0)
        }
        // Where clicks go while GNOME has not said where the mouse is.
        function test_restingPointerTargetIsThePhotoAndNothingElse() {
            const main = navigationWindow(testEditor.image("resting-pointer.png", 600, 400))
            const viewport = findChild(main, "imageViewport")
            const middle = Qt.point(viewport.width / 2, viewport.height / 2)
            compare(main.restingPointerTarget, middle)

            main.moveImage(viewport.width * 0.7, 0)
            verify(!viewport.pointHitsImage(middle.x, middle.y))
            const target = main.restingPointerTarget
            verify(viewport.pointHitsImage(target.x, target.y))
            verify(target.x < viewport.width)

            main.openKeyboardShortcuts()
            compare(main.restingPointerTarget, undefined)
            main.dismissKeyboardShortcuts(false)
            compare(main.restingPointerTarget, target)

            main.setEditPanelOpen(true)
            main.beginCropMode()
            compare(main.editorCropMode, true)
            compare(main.restingPointerTarget, undefined)
            main.cancelCropMode()
            verify(main.restingPointerTarget !== undefined)

            // The open button is in the middle of an empty window.
            main.clearImageState()
            compare(main.restingPointerTarget, undefined)
        }
        function test_copyAndExportStopMotionPlayback() {
            // A playing Motion Photo holds the processing gate that a copy or
            // export waits for; choosing the destination must stop it first.
            const source = testEditor.image("motion-copy-source.jpg")
            const digest = testEditor.digest(source)
            const main = realWindow(source)
            const playback = Qt.createQmlObject(
                'import QtQuick; QtObject { property bool available: true; property bool active: true; '
                + 'property int stopCalls: 0; function stop() { stopCalls += 1 } }', main)
            main.motionPhotoSession = playback
            main.openSaveAsDialog()
            verify(main.pendingCopyIntent.options.copyOnly)
            const originalCopy = testEditor.destination("motion-original-copy.jpg")
            chooseFile(main, originalCopy)
            compare(playback.stopCalls, 1)
            tryCompare(testImageSaveService, "busy", false, 10000)
            compare(testEditor.digest(originalCopy), digest)
            // The viewer moves to the saved copy, which stops playback once more.
            tryCompare(main, "currentFileName", "motion-original-copy.jpg")
            const stops = playback.stopCalls
            main.editorExportFormat = "png"
            main.openSaveAsDialog(true)
            const exported = testEditor.destination("motion-export.png")
            chooseFile(main, exported)
            compare(playback.stopCalls, stops + 1)
            tryCompare(testImageSaveService, "busy", false, 10000)
            verify(testEditor.exists(exported))
            compare(testEditor.digest(source), digest)
            main.motionPhotoSession = null
        }

        function test_realFailedSaveKeepsDraftWhenBrowsing() {
            const source = testEditor.image("browse-after-failure/A.png")
            testEditor.image("browse-after-failure/B.png")
            const destination = testEditor.destination("missing-save-output/draft.png")
            const main = navigationWindow(source)
            main.editorExposure = 0.4
            verify(main.editorHasAdjustments)
            verify(testEditor.holdProcessing())
            try {
                main.saveEditedImage(destination)
                compare(testImageSaveService.busy, true)
                main.browseImage(1)
                compare(String(main.residentImageUrl), String(source))
                compare(main.editorExposure, 0.4)
            } finally {
                testEditor.releaseProcessing()
            }
            tryCompare(testImageSaveService, "busy", false, 10000)
            verify(main.editorSaveStatus.length > 0)
            main.browseImage(1)
            compare(String(main.residentImageUrl), String(source))
            compare(main.editorExposure, 0.4)
            verify(main.editorHasAdjustments)
            verify(main.editPanelOpen)
        }

        function test_realSaveCompletesAfterNavigationBeforeClose_data() {
            return [{ tag: "success", failure: false }, { tag: "failure", failure: true }]
        }

        function test_realSaveCompletesAfterNavigationBeforeClose(data) {
            const source = testEditor.image("save-before-close-source.png")
            const next = testEditor.image("save-before-close-next.png")
            const destination = testEditor.destination(data.failure
                ? "missing-save-output/copy.png" : "save-before-close-copy.png")
            const main = navigationWindow(source)
            verify(testEditor.holdProcessing())
            try {
                main.saveEditedImage(destination)
                compare(testImageSaveService.busy, true)
                main.loadImageUrl(next, true)
                compare(main.pendingSaveKind, "")
                verify(!main.exportCloseFeedbackActive)
            } finally {
                testEditor.releaseProcessing()
            }
            const dialog = findChild(main, "exportCloseWindow")
            tryCompare(dialog, "visible", true, 10000)
            compare(main.closeExportResults.length, 1)
            compare(main.closeExportResults[0].title, data.failure ? "Image could not be saved" : "Image saved")
            if (data.failure) {
                verify(main.closeExportResults[0].detail.length > 0)
                verify(!testEditor.exists(destination))
            } else {
                compare(main.closeExportResults[0].detail, "save-before-close-copy.png")
                verify(testEditor.exists(destination))
            }
            const notice = findChild(main, "notificationCenter")
            const results = notice.notifications.filter(function(entry) {
                return entry.operationKey === "save"
            })
            compare(results.length, 1)
            compare(results[0].title, main.closeExportResults[0].title)
            compare(results[0].detail, main.closeExportResults[0].detail)
            compare(results[0].category, data.failure ? "error" : "success")
            verify(!notice.toastVisible || notice.toastOperationKey !== "save")
            main.close()
            verify(main.visible)
            dialog.close()
        }
    }
}
