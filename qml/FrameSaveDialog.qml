/*!
    FrameSaveDialog.qml
    -------------------
    Lazily loaded Save As dialog for a captured Motion Photo frame.
*/

import QtQuick
import QtQuick.Dialogs
import "DialogRuntime.js" as DialogRuntime

FileDialog {
    id: dialog
    objectName: "frameSaveDialog"

    required property var formatSupport
    required property url suggestedFile
    readonly property string suffixHint: "png"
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

    title: qsTr("Save current frame as")
    fileMode: FileDialog.SaveFile
    // DestinationConfirmation asks before a file is replaced; the picker must not ask too.
    // Qt 6.4's type data omits these options.
    options: FileDialog.DontConfirmOverwrite // qmllint disable type property
    nameFilters: formatSupport.saveNameFilters
    // Qt 6.4 appends defaultSuffix after its fallback overwrite check.
    defaultSuffix: ""

    Component.onCompleted: selectedFile = suggestedFile
    onAccepted: DialogRuntime.acceptExplicitDestination(dialog)
    onRejected: retrySelection = null
}
