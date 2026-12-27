.pragma library
.import "FileUrls.js" as FileUrls
.import Licasa.DialogSupport 1.0 as DialogSupport

function destinationUrl(selection) {
    // Qt 6.4's fallback save picker returns an absolute path for typed names.
    const value = String(selection)
    return value.startsWith("/") ? FileUrls.fromLocalPath(value) : selection
}

function destinationExists(destination) {
    return DialogSupport.DestinationPicker.exists(destination)
}

function acceptExplicitDestination(dialog) {
    const destination = destinationUrl(dialog.selectedFile)
    // The fallback picker can accept a typed name without applying defaultSuffix
    // or checking the eventual suffixed file for overwrite. Never append here.
    if (!FileUrls.isLocal(destination) || !FileUrls.parts(destination).suffix) {
        dialog.retrySelection = FileUrls.isLocal(destination)
            ? { destination: destination, suggestion: String(dialog.suggestedFile) } : null
        dialog.destinationRejected(qsTr("Choose the destination again and include a file extension, such as .%1. No file was saved.").arg(dialog.suffixHint))
        return
    }
    dialog.retrySelection = null
    // Only a replacement is asked about: a new file is written as soon as it is chosen.
    if (!destinationExists(destination)) {
        dialog.fileChosen(destination)
        return
    }
    dialog.pendingDestination = destination
    dialog.confirmation.parent = DialogSupport.DestinationPicker.hostItem(dialog)
    dialog.confirmation.open()
}

function openDestination(dialog) {
    const retry = dialog.retrySelection
    const selection = retry && retry.suggestion === String(dialog.suggestedFile)
        ? retry.destination : DialogSupport.DestinationPicker.freeName(dialog.suggestedFile)
    dialog.retrySelection = null
    dialog.currentFolder = FileUrls.fromLocalPath(FileUrls.parts(selection).folder)
    dialog.selectedFile = selection
    if (!open(dialog))
        return false
    DialogSupport.DestinationPicker.syncFileName(dialog, selection)
    return true
}

// Probe the fallback dependency before Qt 6.4 FileDialog enters its native
// open path. Its C++ fallback dereferences a null implementation if this import
// fails, so Loader.Error and JavaScript exceptions around open() are too late.
// Keep this lazy: ordinary image viewing does not need the file-picker plugin.
function open(dialog) {
    let probe = null
    try {
        probe = Qt.createQmlObject(
            'import QtQml; import Qt.labs.folderlistmodel; FolderListModel { folder: "" }',
            dialog, "LicasaFileDialogPreflight")
    } catch (error) {
        const message = qsTr("The file picker could not be loaded. Your image and edits are safe. Check the installation and restart Licasa before trying again. (Qt.labs.folderlistmodel)")
        console.warn("[Licasa] File dialog preflight failed:", String(error))
        dialog.openFailed(message)
        return false
    }
    probe.destroy()
    dialog.open()
    return true
}
