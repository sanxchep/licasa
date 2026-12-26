import QtQuick
import QtQuick.Controls as Controls
import QtQuick.Dialogs
import QtTest
import Qt.labs.folderlistmodel
import Licasa.DialogSupport 1.0
import "../qml"
import "support"

TestCase {
    id: test
    name: "DestinationDialogSafety"
    when: windowShown
    Component { id: viewerComponent; EditorWindow {} }
    Component { id: coordinatorComponent; TemporalExportCoordinator {} }
    Component { id: saveDialogComponent; SaveDialog {} }
    Component { id: confirmationComponent; DestinationConfirmation {} }
    function respondToConfirmation(viewer, dialog, accept) {
        const question = dialog.confirmation
        tryCompare(question, "opened", true)
        compare(question.parent, viewer.contentItem)
        const button = question.standardButton(accept ? Controls.Dialog.Save : Controls.Dialog.Cancel)
        verify(button && button.enabled)
        // The accessibility action itself, which is all a screen reader can use.
        verify(testEditor.press(button))
        tryCompare(question, "visible", false)
    }
    Component {
        id: receiverComponent
        QtObject {
            property bool canSaveFrame: true
            property bool available: true
            property bool busy: false
            property string suggestedSuffix: "mp4"
            property url motionSource
            property bool realFrameWriter: false
            property var requests: []
            signal exportCompleted(url source, url destination)
            signal exportFailed(url source, string message)
            function record(source, destination) {
                requests = requests.concat([{source: source, destination: destination,
                    written: testEditor.writeDialogOutput(source, destination)}])
            }
            function saveCurrentFrame(source, destination, options, owner) {
                if (realFrameWriter)
                    requests = requests.concat([{source: source, destination: destination,
                        written: testEditor.writeDialogFrame(source, destination)}])
                else record(source, destination)
            }
            function exportCopy(source, destination) {
                if (destination === undefined) record(motionSource, source)
                else record(source, destination)
            }
        }
    }
    function test_frameLoaderDoesNotReplacePendingSession() {
        const source = testEditor.image("dialog-frame-load-source.png")
        const receiver = createTemporaryObject(receiverComponent, test, {motionSource: source})
        const viewer = createTemporaryObject(viewerComponent, test, {realFiles: true})
        viewer.width = 900; viewer.height = 650
        viewer.motionPhotoFrameSaveCoordinator = receiver
        viewer.show(); viewer.requestActivate()
        tryCompare(viewer, "active", true)
        viewer.loadImageUrl(source, true)
        tryCompare(findChild(viewer, "infoOverlays"), "currentFileName", "dialog-frame-load-source.png")
        const loader = findChild(viewer, "frameSaveDialogLoader")
        viewer.openFrameSaveAsDialog()
        verify(loader.active && !loader.item)
        const generation = viewer.frameSaveGenerationAtOpen
        viewer.imageSessionGeneration += 1
        viewer.openFrameSaveAsDialog()
        compare(viewer.frameSaveGenerationAtOpen, generation)
        tryVerify(function() { return loader.item !== null })
        compare(loader.item.visible, false)
        viewer.acceptFrameDestination(testEditor.destination("stale-frame.png"))
        compare(receiver.requests.length, 0)
        verify(!testEditor.exists(testEditor.destination("stale-frame.png")))
        loader.item.close()
    }
    function test_editedLoaderRejectsStaleSession() {
        const first = testEditor.image("stale-loader-first.png")
        const second = testEditor.image("stale-loader-second.png", 83, 53)
        const destination = testEditor.image("stale-loader-existing.png", 19, 17)
        const before = testEditor.digest(destination)
        const viewer = createTemporaryObject(viewerComponent, test, {realFiles: true})
        viewer.width = 900; viewer.height = 650
        viewer.show(); viewer.requestActivate()
        tryCompare(viewer, "active", true)
        viewer.loadImageUrl(first, true)
        tryCompare(findChild(viewer, "infoOverlays"), "currentFileName", "stale-loader-first.png")
        const loader = findChild(viewer, "saveDialogLoader")
        viewer.openSaveAsDialog()
        verify(loader.active && !loader.item)
        const intent = viewer.pendingCopyIntent
        verify(intent)
        viewer.openSaveAsDialog(true)
        compare(viewer.pendingCopyIntent, intent)
        viewer.loadImageUrl(second, true)
        viewer.pendingCopyIntent = null
        tryVerify(function() { return loader.item !== null })
        compare(loader.item.visible, false)
        loader.item.fileChosen(destination)
        compare(viewer.imageSaveService.pending, null)
        compare(testEditor.digest(destination), before)
        tryCompare(findChild(viewer, "infoOverlays"), "currentFileName", "stale-loader-second.png")
        viewer.openSaveAsDialog()
        tryCompare(loader.item, "visible", true)
        viewer.imageSessionGeneration += 1
        loader.item.fileChosen(destination)
        compare(viewer.imageSaveService.pending, null)
        compare(testEditor.digest(destination), before)
        loader.item.close()
    }
    function test_temporalLoaderRejectsStaleSession_data() {
        return [{tag: "motion", kind: "motion"}, {tag: "animation", kind: "animation"}]
    }
    function test_temporalLoaderRejectsStaleSession(data) {
        const receiver = createTemporaryObject(receiverComponent, test)
        const viewer = createTemporaryObject(viewerComponent, test)
        const coordinator = createTemporaryObject(coordinatorComponent, viewer.contentItem, {
            sourceUrl: "file:///tmp/first.gif", imageAnimated: true,
            motionExportService: receiver, animationExportService: receiver
        })
        if (data.kind === "motion") coordinator.openMotionExportDialog()
        else coordinator.openAnimationExportDialog()
        const loader = findChild(coordinator, data.kind + "ExportDialogLoader")
        verify(loader.active && !loader.item)
        coordinator.sourceUrl = "file:///tmp/second.gif"
        coordinator.sourceGeneration += 1
        if (data.kind === "motion") coordinator.openMotionExportDialog()
        else coordinator.openAnimationExportDialog()
        tryVerify(function() { return loader.item !== null })
        compare(loader.item.visible, false)
        compare(receiver.requests.length, 0)
        if (data.kind === "motion") coordinator.openMotionExportDialog()
        else coordinator.openAnimationExportDialog()
        tryCompare(loader.item, "visible", true)
        loader.item.close()
    }
    function test_editedPickerRejectsSuffixlessBeforeExistingFile() {
        const source = testEditor.image("dialog-edited/source.png")
        const destination = testEditor.image("dialog-edited/other/chosen.png", 23, 19)
        const folder = testEditor.destination("dialog-edited/other")
        const digest = testEditor.digest(destination)
        const viewer = createTemporaryObject(viewerComponent, test, {realFiles: true})
        viewer.width = 900; viewer.height = 650
        viewer.show(); viewer.requestActivate()
        tryCompare(viewer, "active", true)
        const dialog = createTemporaryObject(saveDialogComponent, viewer, {
            formatSupport: viewer.formatSupport, suggestedFile: source, parentWindow: viewer
        })
        verify(dialog.options & FileDialog.DontConfirmOverwrite)
        let selected = ""
        let rejection = ""
        dialog.fileChosen.connect(function(url) { selected = String(url) })
        dialog.destinationRejected.connect(function(message) { rejection = message })
        verify(dialog.openSafely())
        let picker
        tryVerify(function() { picker = testEditor.visibleFilePicker(viewer); return picker && picker.opened })
        tryCompare(findChild(picker, "fileDialogListView").model, "status", FolderListModel.Ready)
        navigateToOther(picker, folder)
        const field = findChild(picker, "fileNameTextField")
        field.forceActiveFocus()
        testEditor.key(field.Window.window, Qt.Key_A, Qt.ControlModifier)
        testEditor.text(field.Window.window, "chosen")
        compare(field.text, "chosen")
        testEditor.key(field.Window.window, Qt.Key_Tab)
        const box = testEditor.filePickerButtonBox(picker)
        mouseClick(box.standardButton(Controls.DialogButtonBox.Save) || box.standardButton(Controls.DialogButtonBox.Open))
        tryCompare(dialog, "visible", false)
        compare(selected, "")
        verify(rejection.indexOf("extension") >= 0)
        compare(testEditor.digest(destination), digest)
        for (const accept of [false, true]) {
            verify(dialog.openSafely())
            tryVerify(function() { picker = testEditor.visibleFilePicker(viewer); return picker && picker.opened })
            tryCompare(findChild(picker, "fileDialogListView").model, "status", FolderListModel.Ready)
            const name = findChild(picker, "fileNameTextField")
            if (!accept) {
                compare(String(dialog.currentFolder), String(folder))
                compare(name.text, "chosen")
            }
            navigateToOther(picker, folder)
            name.forceActiveFocus()
            testEditor.key(name.Window.window, Qt.Key_A, Qt.ControlModifier)
            testEditor.text(name.Window.window, "chosen.png")
            testEditor.key(name.Window.window, Qt.Key_Tab)
            const buttons = testEditor.filePickerButtonBox(picker)
            mouseClick(buttons.standardButton(Controls.DialogButtonBox.Save) || buttons.standardButton(Controls.DialogButtonBox.Open))
            const pickerConfirmation = findChild(picker, "confirmationDialog")
            verify(!pickerConfirmation || !pickerConfirmation.visible)
            respondToConfirmation(viewer, dialog, accept)
            compare(selected, accept ? String(destination) : "")
            compare(testEditor.digest(destination), digest)
        }
    }
    function navigateToOther(picker, folder) {
        const list = findChild(picker, "fileDialogListView")
        if (String(list.model.folder) === String(folder)) return
        // The picker's header can get its height one frame after the picker opens, which
        // moves the list. A click aimed before that lands on the folder breadcrumbs.
        waitForRendering(list)
        let index = -1
        tryVerify(function() {
            for (let i = 0; i < list.model.count; ++i)
                if (list.model.get(i, "fileName") === "other") index = i
            return index >= 0
        })
        list.positionViewAtIndex(index, ListView.Contain)
        let item
        tryVerify(function() { item = list.itemAtIndex(index); return item && item.visible })
        mouseDoubleClickSequence(item, item.width / 2, item.height / 2, Qt.LeftButton)
        tryCompare(list.model, "folder", folder)
        tryCompare(list.model, "status", FolderListModel.Ready)
    }
    function test_editedOwnerRetryAndNewSession() {
        const source = testEditor.image("dialog-edited-owner/source.png")
        verify(testEditor.exists(testEditor.image("dialog-edited-owner/other/sentinel.png")))
        const folder = testEditor.destination("dialog-edited-owner/other")
        const viewer = createTemporaryObject(viewerComponent, test, {realFiles: true})
        viewer.width = 900; viewer.height = 650
        viewer.show(); viewer.requestActivate()
        tryCompare(viewer, "active", true)
        viewer.loadImageUrl(source, true)
        tryCompare(findChild(viewer, "infoOverlays"), "currentFileName", "source.png")
        function openPicker() {
            viewer.openSaveAsDialog()
            const loader = findChild(viewer, "saveDialogLoader")
            tryVerify(function() { return loader && loader.item && loader.item.visible })
            let picker
            tryVerify(function() { picker = testEditor.visibleFilePicker(viewer); return picker && picker.opened })
            tryCompare(findChild(picker, "fileDialogListView").model, "status", FolderListModel.Ready)
            return {dialog: loader.item, picker: picker, field: findChild(picker, "fileNameTextField"),
                    buttons: testEditor.filePickerButtonBox(picker)}
        }
        function reject(p) {
            navigateToOther(p.picker, folder)
            p.field.forceActiveFocus()
            testEditor.key(p.field.Window.window, Qt.Key_A, Qt.ControlModifier)
            testEditor.text(p.field.Window.window, "renamed")
            testEditor.key(p.field.Window.window, Qt.Key_Tab)
            const save = p.buttons.standardButton(Controls.DialogButtonBox.Save) || p.buttons.standardButton(Controls.DialogButtonBox.Open)
            tryVerify(function() { return save && save.enabled })
            mouseClick(save)
            tryCompare(p.dialog, "visible", false)
        }
        let p = openPicker()
        reject(p)
        compare(viewer.pendingCopyIntent, null)
        p = openPicker()
        compare(String(p.dialog.currentFolder), String(folder))
        compare(p.field.text, "renamed")
        mouseClick(p.buttons.standardButton(Controls.DialogButtonBox.Cancel))
        p = openPicker()
        reject(p)
        viewer.imageSessionGeneration += 1
        p = openPicker()
        verify(p.field.text !== "renamed")
        verify(String(p.dialog.currentFolder) !== String(folder))
        mouseClick(p.buttons.standardButton(Controls.DialogButtonBox.Cancel))
    }
    // Escape closes the picker while the name field still has focus. Qt 6.8 then commits
    // the old name as the next photo's selection while the picker reopens.
    function test_escapedNameStaysWithItsPhoto() {
        const first = testEditor.image("dialog-escape/first.png")
        const second = testEditor.image("dialog-escape/second.png", 83, 53)
        const viewer = createTemporaryObject(viewerComponent, test, {realFiles: true})
        viewer.width = 900; viewer.height = 650
        viewer.show(); viewer.requestActivate()
        tryCompare(viewer, "active", true)
        function openPicker() {
            viewer.openSaveAsDialog()
            const loader = findChild(viewer, "saveDialogLoader")
            tryVerify(function() { return loader && loader.item && loader.item.visible })
            let picker
            tryVerify(function() { picker = testEditor.visibleFilePicker(viewer); return picker && picker.opened })
            tryCompare(findChild(picker, "fileDialogListView").model, "status", FolderListModel.Ready)
            return {dialog: loader.item, field: findChild(picker, "fileNameTextField")}
        }
        viewer.loadImageUrl(first, true)
        tryCompare(findChild(viewer, "infoOverlays"), "currentFileName", "first.png")
        let p = openPicker()
        p.field.forceActiveFocus()
        testEditor.key(p.field.Window.window, Qt.Key_A, Qt.ControlModifier)
        testEditor.text(p.field.Window.window, "renamed.png")
        testEditor.key(p.field.Window.window, Qt.Key_Escape)
        tryCompare(p.dialog, "visible", false)
        viewer.loadImageUrl(second, true)
        tryCompare(findChild(viewer, "infoOverlays"), "currentFileName", "second.png")
        p = openPicker()
        compare(p.field.text, "second-edited.png")
        verify(String(p.dialog.selectedFile).endsWith("/second-edited.png"),
               String(p.dialog.selectedFile))
        p.dialog.close()
    }
    function test_retry_data() {
        return [{tag: "frame", kind: "frame", suffix: "png"},
                {tag: "motion", kind: "motion", suffix: "mp4"},
                {tag: "animation", kind: "animation", suffix: "gif"}]
    }
    // A picker's default name must never be one that Save would replace.
    function test_suggestedNamesSkipExistingFiles() {
        const unused = testEditor.destination("names/holiday-edited.png")
        compare(String(DestinationPicker.freeName(unused)), String(unused))
        verify(!DestinationPicker.exists(unused))
        const first = testEditor.image("names/holiday-edited.png")
        verify(DestinationPicker.exists(first))
        compare(String(DestinationPicker.freeName(first)),
                String(testEditor.destination("names/holiday-edited-2.png")))
        testEditor.image("names/holiday-edited-2.png")
        compare(String(DestinationPicker.freeName(first)),
                String(testEditor.destination("names/holiday-edited-3.png")))
        const shortened = DestinationPicker.freeName(testEditor.destination("names/" + "a".repeat(300) + ".png"))
        const name = decodeURIComponent(String(shortened).split("/").pop())
        compare(name.length, 248)
        verify(name.endsWith(".png"))

        // The question about a file that exists says it will be replaced.
        const replacing = createTemporaryObject(confirmationComponent, test, { destination: first })
        compare(replacing.text, "Replace this file?")
        verify(replacing.informativeText.indexOf("will be replaced") >= 0)
    }

    Component { id: bareWindowComponent; Window { width: 640; height: 480 } }
    function test_onlyAClickOnSaveConsents() {
        // A bare window: the viewer's own Escape shortcut would take the key here.
        const viewer = createTemporaryObject(bareWindowComponent, test)
        viewer.show(); viewer.requestActivate()
        tryCompare(viewer, "active", true)
        const question = createTemporaryObject(confirmationComponent, test,
            { parent: viewer.contentItem, destination: testEditor.destination("consent.png") })
        let confirmed = 0
        let declined = 0
        question.confirmed.connect(function() { ++confirmed })
        question.declined.connect(function() { ++declined })
        question.open()
        respondToConfirmation(viewer, {confirmation: question}, true)
        compare(confirmed, 1)
        compare(declined, 0)

        // An earlier click on Save must not count for the next question.
        question.open()
        tryCompare(question, "opened", true)
        testEditor.key(viewer, Qt.Key_Escape)
        tryCompare(question, "visible", false)
        compare(confirmed, 1)
        compare(declined, 1)

        question.open()
        tryCompare(question, "opened", true)
        mouseClick(viewer.contentItem, 5, 5)
        tryCompare(question, "visible", false)
        compare(confirmed, 1)
        compare(declined, 2)

        // accepted() without a click is not consent either.
        question.open()
        tryCompare(question, "visible", true)
        question.accepted()
        question.close()
        compare(confirmed, 1)
        compare(declined, 3)

        question.open()
        respondToConfirmation(viewer, {confirmation: question}, false)
        compare(confirmed, 1)
    }

    // The button used last must not keep the focus: one more Space or Enter would
    // then replace a file that nobody confirmed.
    function test_everyQuestionStartsOnCancel() {
        const viewer = createTemporaryObject(bareWindowComponent, test)
        viewer.show(); viewer.requestActivate()
        tryCompare(viewer, "active", true)
        const question = createTemporaryObject(confirmationComponent, test,
            { parent: viewer.contentItem, destination: testEditor.destination("focus.png") })
        let confirmed = 0
        let declined = 0
        question.confirmed.connect(function() { ++confirmed })
        question.declined.connect(function() { ++declined })
        const save = question.standardButton(Controls.Dialog.Save)
        const cancel = question.standardButton(Controls.Dialog.Cancel)

        function openOnCancel() {
            question.open()
            tryCompare(question, "opened", true)
            compare(cancel.activeFocus, true)
            compare(cancel.visualFocus, true)
            // The ring survives a window activation, as after the file picker closes.
            cancel.focusReason = Qt.ActiveWindowFocusReason
            compare(cancel.visualFocus, true)
        }
        function confirmFromKeyboard() {
            for (let i = 0; i < 3 && !save.activeFocus; ++i)
                testEditor.key(viewer, Qt.Key_Tab)
            compare(save.activeFocus, true)
            testEditor.key(viewer, Qt.Key_Space)
            tryCompare(question, "visible", false)
        }

        openOnCancel()
        confirmFromKeyboard()
        compare(confirmed, 1)

        openOnCancel()
        testEditor.key(viewer, Qt.Key_Space)
        tryCompare(question, "visible", false)
        compare(confirmed, 1)
        compare(declined, 1)

        // Cancel was used last; it still shows the focus.
        openOnCancel()
        mouseClick(save)
        tryCompare(question, "visible", false)
        compare(confirmed, 2)
        openOnCancel()
        testEditor.key(viewer, Qt.Key_Space)
        tryCompare(question, "visible", false)
        compare(declined, 2)

        // A style may animate the dialog in: a key pressed meanwhile reaches Cancel.
        openOnCancel()
        confirmFromKeyboard()
        compare(confirmed, 3)
        question.enter = slowEnter.createObject(question)
        question.open()
        compare(question.opened, false)
        testEditor.key(viewer, Qt.Key_Space)
        tryCompare(question, "visible", false)
        compare(confirmed, 3)
        compare(declined, 3)
    }

    Component {
        id: slowEnter
        Transition { NumberAnimation { property: "opacity"; from: 0; to: 1; duration: 300 } }
    }

    function test_coordinatorLoadRetainsSourceSession() {
        const source = testEditor.image("dialog-load-source.png")
        const replacement = testEditor.image("dialog-load-replacement.png", 83, 53)
        const receiver = createTemporaryObject(receiverComponent, test, {motionSource: source})
        const viewer = createTemporaryObject(viewerComponent, test, {realFiles: true})
        viewer.width = 900; viewer.height = 650
        viewer.show(); viewer.requestActivate()
        tryCompare(viewer, "active", true)
        viewer.motionPhotoExportService = receiver
        viewer.loadImageUrl(source, true)
        tryCompare(findChild(viewer, "infoOverlays"), "currentFileName", "dialog-load-source.png")
        const loader = findChild(viewer, "temporalExportCoordinatorLoader")
        verify(loader && !loader.item)
        loader.requestExport("motion")
        verify(!loader.item)
        const originalSource = String(loader.pendingExportSource)
        const originalGeneration = loader.pendingExportGeneration
        viewer.loadImageUrl(replacement, true)
        loader.requestExport("animation")
        compare(loader.pendingExportKind, "motion")
        compare(String(loader.pendingExportSource), originalSource)
        compare(loader.pendingExportGeneration, originalGeneration)
        tryVerify(function() { return loader.item !== null })
        compare(loader.item.dialogVisible, false)
        compare(receiver.requests.length, 0)
        // The replacement can finish loading afterwards and put its own notice in the toast.
        const notice = findChild(viewer, "notificationCenter")
        verify(notice.notifications.some(entry => entry.detail.indexOf("photo changed") >= 0))
    }
    function test_pendingOpenPickerExcludesExports() {
        const source = testEditor.image("pending-open-source.png")
        const receiver = createTemporaryObject(receiverComponent, test, {motionSource: source})
        const viewer = createTemporaryObject(viewerComponent, test, {realFiles: true})
        viewer.width = 900; viewer.height = 650
        viewer.motionPhotoFrameSaveCoordinator = receiver
        viewer.motionPhotoExportService = receiver
        viewer.show(); viewer.requestActivate()
        tryCompare(viewer, "active", true)
        viewer.loadImageUrl(source, true)
        tryCompare(findChild(viewer, "infoOverlays"), "currentFileName", "pending-open-source.png")
        const open = findChild(viewer, "openDialogLoader")
        const save = findChild(viewer, "saveDialogLoader")
        const frame = findChild(viewer, "frameSaveDialogLoader")
        const temporal = findChild(viewer, "temporalExportCoordinatorLoader")
        viewer.openFileDialog()
        verify(open.active && !open.item && viewer.fileDialogVisible)
        viewer.openSaveAsDialog()
        viewer.openFrameSaveAsDialog()
        temporal.requestExport("motion")
        verify(!save.active && !frame.active && !temporal.active)
        // The harness's stand-in for OpenDialog.qml fails only when it is created,
        // after the requests above. That failure must also release the pending
        // slot and permit another picker to open.
        tryVerify(function() { return !open.active })
        tryVerify(function() { return !viewer.fileDialogVisible })
        viewer.openSaveAsDialog()
        tryVerify(function() { return save.item && save.item.visible })
        save.item.close()
    }
    function test_pendingPickerExcludesOtherTypes_data() {
        return [{tag: "save", kind: "save"}, {tag: "frame", kind: "frame"},
                {tag: "temporal", kind: "temporal"}]
    }
    function test_pendingPickerExcludesOtherTypes(data) {
        const first = testEditor.image("pending-" + data.kind + "-first.png")
        const second = testEditor.image("pending-" + data.kind + "-second.png", 83, 53)
        const receiver = createTemporaryObject(receiverComponent, test, {motionSource: first})
        const viewer = createTemporaryObject(viewerComponent, test, {realFiles: true})
        viewer.width = 900; viewer.height = 650
        viewer.motionPhotoFrameSaveCoordinator = receiver
        viewer.motionPhotoExportService = receiver
        viewer.animationExportService = receiver
        viewer.show(); viewer.requestActivate()
        tryCompare(viewer, "active", true)
        viewer.loadImageUrl(first, true)
        tryCompare(findChild(viewer, "infoOverlays"), "currentFileName", "pending-" + data.kind + "-first.png")
        const save = findChild(viewer, "saveDialogLoader")
        const frame = findChild(viewer, "frameSaveDialogLoader")
        const temporal = findChild(viewer, "temporalExportCoordinatorLoader")
        if (data.kind === "save") viewer.openSaveAsDialog()
        else if (data.kind === "frame") viewer.openFrameSaveAsDialog()
        else temporal.requestExport("motion")
        const owner = data.kind === "save" ? save : data.kind === "frame" ? frame : temporal
        verify(owner.active && !owner.item)
        verify(viewer.fileDialogVisible)
        viewer.openSaveAsDialog()
        viewer.openFrameSaveAsDialog()
        temporal.requestExport("motion")
        temporal.requestExport("animation")
        compare(save.active, data.kind === "save")
        compare(frame.active, data.kind === "frame")
        compare(temporal.active, data.kind === "temporal")
        viewer.loadImageUrl(second, true)
        tryVerify(function() { return owner.item !== null })
        if (data.kind === "temporal")
            compare(owner.item.dialogVisible, false)
        else
            compare(owner.item.visible, false)
        compare(receiver.requests.length, 0)
        tryVerify(function() { return !viewer.fileDialogVisible })
        tryCompare(findChild(viewer, "infoOverlays"), "currentFileName", "pending-" + data.kind + "-second.png")
        if (data.kind === "temporal") {
            temporal.requestExport("motion")
            const inner = findChild(temporal.item, "motionExportDialogLoader")
            verify(inner.active && !inner.item)
            verify(viewer.fileDialogVisible)
            viewer.openSaveAsDialog()
            viewer.openFrameSaveAsDialog()
            compare(save.active, false)
            compare(frame.active, false)
            tryVerify(function() { return inner.item && inner.item.visible })
            inner.item.close()
            tryVerify(function() { return !viewer.fileDialogVisible })
        }
        viewer.openSaveAsDialog()
        tryVerify(function() { return save.item && save.item.visible })
        save.item.close()
    }
    function test_retry(data) {
        const folder = "dialog-retry-" + data.kind
        const sourceName = folder + "/source-" + data.kind + ".png"
        // The frame case sizes its window to the loaded image. Leave room for
        // the picker and toast on a window that actually follows that geometry.
        let source = data.kind === "frame" ? testEditor.image(sourceName, 900, 650)
                                          : testEditor.image(sourceName)
        if (data.kind === "animation")
            source = testEditor.copy(Qt.resolvedUrl("test-assets/animated/gif/standard-transparent-320x240.gif"), folder + "/source-animation.gif")
        verify(testEditor.exists(source))
        const sourceDigest = testEditor.digest(source)
        const sentinel = testEditor.image(folder + "/other/sentinel-" + data.kind + ".png", 23, 19)
        const retryFolder = testEditor.destination(folder + "/other")
        const name = "chosen-" + data.kind
        const destination = testEditor.destination(folder + "/other/" + name + "." + data.suffix)
        verify(testEditor.writeDialogOutput(sentinel, destination))
        const before = testEditor.digest(destination)
        const receiver = createTemporaryObject(receiverComponent, test, {
            motionSource: source, suggestedSuffix: data.suffix, realFrameWriter: data.kind === "frame"
        })
        const viewer = createTemporaryObject(viewerComponent, test, {realFiles: true})
        viewer.width = 900; viewer.height = 650; viewer.fullScreenMode = false
        viewer.show(); viewer.requestActivate()
        tryCompare(viewer, "active", true)
        viewer.motionPhotoFrameSaveCoordinator = receiver
        const coordinator = createTemporaryObject(coordinatorComponent, viewer.contentItem, {
            sourceUrl: source, imageAnimated: data.kind === "animation",
            motionExportService: receiver, animationExportService: receiver
        })
        if (data.kind === "frame") {
            viewer.loadImageUrl(source, true)
            tryCompare(findChild(viewer, "infoOverlays"), "currentFileName", "source-frame.png")
        }
        let rejection = ""
        coordinator.destinationRejected.connect(function(message) { rejection = message })
        function openPicker() {
            if (data.kind === "frame") viewer.openFrameSaveAsDialog()
            else if (data.kind === "motion") coordinator.openMotionExportDialog()
            else coordinator.openAnimationExportDialog()
            const owner = data.kind === "frame" ? viewer : coordinator
            const loader = findChild(owner, data.kind + (data.kind === "frame" ? "Save" : "Export") + "DialogLoader")
            tryVerify(function() { return loader && loader.item && loader.item.visible })
            let picker
            tryVerify(function() { picker = testEditor.visibleFilePicker(viewer); return picker && picker.opened })
            tryCompare(findChild(picker, "fileDialogListView").model, "status", FolderListModel.Ready)
            const field = findChild(picker, "fileNameTextField")
            return {dialog: loader.item, picker: picker, field: field,
                    buttons: testEditor.filePickerButtonBox(picker), window: field.Window.window}
        }
        function choose(p, text) {
            p.field.forceActiveFocus()
            testEditor.key(p.window, Qt.Key_A, Qt.ControlModifier)
            testEditor.text(p.window, text)
            compare(p.field.text, text)
            testEditor.key(p.window, Qt.Key_Tab)
            const save = p.buttons.standardButton(Controls.DialogButtonBox.Save) || p.buttons.standardButton(Controls.DialogButtonBox.Open)
            tryVerify(function() { return save && save.enabled })
            mouseClick(save)
        }
        let picker = openPicker()
        navigateToOther(picker.picker, retryFolder)
        choose(picker, name)
        tryCompare(picker.dialog, "visible", false)
        compare(receiver.requests.length, 0)
        compare(testEditor.digest(destination), before)
        if (data.kind === "frame") {
            const notice = findChild(viewer, "notificationCenter")
            verify(notice.visible && findChild(notice, "notificationToast").visible)
            verify(notice.toastDetail.indexOf("extension") >= 0)
        } else verify(rejection.indexOf("extension") >= 0)
        // Only DestinationConfirmation asks: newer Qt pickers have an overwrite
        // prompt of their own, which every save picker turns off.
        picker = openPicker()
        verify(picker.dialog.options & FileDialog.DontConfirmOverwrite)
        compare(String(picker.dialog.currentFolder), String(retryFolder))
        compare(picker.field.text, name)
        choose(picker, name + "." + data.suffix)
        let confirmation = findChild(picker.picker, "confirmationDialog")
        verify(!confirmation || !confirmation.visible)
        respondToConfirmation(viewer, picker.dialog, false)
        compare(receiver.requests.length, 0)
        compare(testEditor.digest(destination), before)
        picker = openPicker()
        navigateToOther(picker.picker, retryFolder)
        choose(picker, name + "." + data.suffix)
        confirmation = findChild(picker.picker, "confirmationDialog")
        verify(!confirmation || !confirmation.visible)
        respondToConfirmation(viewer, picker.dialog, true)
        tryVerify(function() { return receiver.requests.length === 1 })
        compare(String(receiver.requests[0].source), String(source))
        compare(String(receiver.requests[0].destination), String(destination))
        verify(receiver.requests[0].written)
        if (data.kind === "frame") verify(testEditor.samePixels(destination, source))
        else compare(testEditor.digest(destination), sourceDigest)
        compare(testEditor.digest(source), sourceDigest)
        // A new image session at the same URL cannot consume an old picker result:
        // not for a new name chosen in a picker opened before it, and not for a
        // replacement still being asked about. The picker reopens in `folder` here.
        const staleName = "stale-" + data.kind + "." + data.suffix
        const stale = testEditor.destination(folder + "/" + staleName)
        function newSession() {
            if (data.kind === "frame") viewer.imageSessionGeneration += 1
            else coordinator.sourceGeneration += 1
        }
        picker = openPicker()
        newSession()
        choose(picker, staleName)
        tryCompare(picker.dialog, "visible", false)
        compare(receiver.requests.length, 1)
        verify(!testEditor.exists(stale))
        verify(testEditor.writeDialogOutput(sentinel, stale))
        picker = openPicker()
        choose(picker, staleName)
        tryCompare(picker.dialog.confirmation, "visible", true)
        verify(data.kind === "frame" ? viewer.fileDialogVisible : coordinator.dialogVisible)
        newSession()
        respondToConfirmation(viewer, picker.dialog, true)
        tryCompare(picker.dialog, "visible", false)
        compare(receiver.requests.length, 1)
        compare(testEditor.digest(stale), before)
        picker = openPicker()
        navigateToOther(picker.picker, retryFolder)
        choose(picker, "abandoned")
        tryCompare(picker.dialog, "visible", false)
        newSession()
        picker = openPicker()
        verify(picker.field.text !== "abandoned")
        verify(String(picker.dialog.currentFolder) !== String(retryFolder))
        mouseClick(picker.buttons.standardButton(Controls.DialogButtonBox.Cancel))
    }

    function test_clearingCancelsTemporalExport_data() {
        return [{tag: "loading", opened: false}, {tag: "open", opened: true}]
    }

    function test_clearingCancelsTemporalExport(data) {
        const source = testEditor.image("clear-export-" + data.tag + ".png")
        const receiver = createTemporaryObject(receiverComponent, test, {motionSource: source})
        const viewer = createTemporaryObject(viewerComponent, test, {realFiles: true})
        viewer.width = 900; viewer.height = 650
        viewer.motionPhotoExportService = receiver
        viewer.show(); viewer.requestActivate()
        tryCompare(viewer, "active", true)
        viewer.loadImageUrl(source, true)
        tryCompare(findChild(viewer, "infoOverlays"), "currentFileName", "clear-export-" + data.tag + ".png")
        const temporal = findChild(viewer, "temporalExportCoordinatorLoader")
        temporal.requestExport("motion")
        verify(temporal.active)
        if (data.opened)
            tryVerify(function() {
                const loader = temporal.item && findChild(temporal.item, "motionExportDialogLoader")
                return loader && loader.item && loader.item.visible
            })
        viewer.clearImageState()
        verify(!temporal.active)
        tryVerify(function() { return !viewer.fileDialogVisible })
        compare(receiver.requests.length, 0)
    }

    function test_framePickerHoldsThePlayingFrame() {
        const source = testEditor.image("playing-frame-source.png")
        const receiver = createTemporaryObject(receiverComponent, test, {motionSource: source})
        const viewer = createTemporaryObject(viewerComponent, test, {realFiles: true})
        viewer.width = 900; viewer.height = 650
        viewer.motionPhotoFrameSaveCoordinator = receiver
        viewer.show(); viewer.requestActivate()
        tryCompare(viewer, "active", true)
        viewer.loadImageUrl(source, true)
        tryCompare(findChild(viewer, "infoOverlays"), "currentFileName", "playing-frame-source.png")
        const playback = Qt.createQmlObject(
            'import QtQuick; QtObject { property bool available: true; property bool active: true; '
            + 'property bool playing: true; property int pauseCalls: 0; '
            + 'function pause() { pauseCalls += 1; playing = false } function stop() {} }', viewer)
        viewer.motionPhotoSession = playback
        viewer.openFrameSaveAsDialog()
        compare(playback.pauseCalls, 1)
        const frame = findChild(viewer, "frameSaveDialogLoader")
        tryVerify(function() { return frame.item && frame.item.visible })
        frame.item.close()
        viewer.motionPhotoSession = null
    }
}
