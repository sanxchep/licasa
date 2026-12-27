/*!
    SaveDialog.qml
    --------------
    Lazily loaded Save As dialog for edited images.
*/

import QtQuick
import QtQuick.Dialogs
import "DialogRuntime.js" as DialogRuntime
import "FileUrls.js" as FileUrls

FileDialog {
    id: dialog
    objectName: "saveDialog"

    required property var formatSupport
    required property url suggestedFile
    property string fileFormat: ""
    readonly property string suffixHint: FileUrls.parts(suggestedFile).suffix || "png"
    property url pendingDestination: ""
    property var retrySelection: null
    readonly property bool confirmationPending: String(pendingDestination).length > 0
    property DestinationConfirmation confirmation: DestinationConfirmation {
        destination: dialog.pendingDestination
        onConfirmed: {
            const destination = dialog.pendingDestination
            dialog.pendingDestination = ""
            dialog.fileChosen(destination)
        }
        onDeclined: dialog.pendingDestination = ""
    }

    signal fileChosen(url fileUrl)
    signal openFailed(string message)
    signal destinationRejected(string message)

    function openSafely() {
        return DialogRuntime.openDestination(dialog)
    }

    function selectSuggestedFormat() {
        const suffix = FileUrls.parts(suggestedFile).suffix
        for (let index = 0; index < nameFilters.length; ++index) {
            if (String(nameFilters[index]).split(/[\s()]+/).indexOf("*." + suffix) >= 0) {
                selectedNameFilter.index = index
                break
            }
        }
    }

    title: qsTr("Save as a copy")
    fileMode: FileDialog.SaveFile
    // DestinationConfirmation asks before a file is replaced; the picker must not ask too.
    // Qt 6.4's type data omits these options.
    options: FileDialog.DontConfirmOverwrite // qmllint disable type property
    nameFilters: fileFormat.length > 0
        ? formatSupport.saveNameFilters.filter(function(filter) {
            return String(filter).indexOf("*." + FileUrls.parts(suggestedFile).suffix) >= 0
                && String(filter) !== formatSupport.allWritableNameFilter
        }) : formatSupport.saveNameFilters
    defaultSuffix: ""

    Component.onCompleted: {
        selectedFile = suggestedFile
        selectSuggestedFormat()
    }
    onSuggestedFileChanged: {
        selectedFile = suggestedFile
        selectSuggestedFormat()
    }
    onAccepted: DialogRuntime.acceptExplicitDestination(dialog)
    onRejected: retrySelection = null
}
