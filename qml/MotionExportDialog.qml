/*!
    MotionExportDialog.qml
    ----------------------
    Lazily loaded destination picker for byte-identical Motion Photo video export.
*/

import QtQuick
import QtQuick.Dialogs
import "DialogRuntime.js" as DialogRuntime

FileDialog {
    id: dialog
    objectName: "motionExportDialog"

    required property url suggestedFile
    required property string suggestedSuffix
    readonly property string suffixHint: suggestedSuffix.toLowerCase()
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

    title: qsTr("Export motion as")
    fileMode: FileDialog.SaveFile
    // DestinationConfirmation asks before a file is replaced; the picker must not ask too.
    // Qt 6.4's type data omits these options.
    options: FileDialog.DontConfirmOverwrite // qmllint disable type property
    nameFilters: suggestedSuffix.toLowerCase() === "mov"
        ? [qsTr("QuickTime movie (*.mov)")]
        : [qsTr("MPEG-4 video (*.mp4)")]
    // Qt 6.4 appends defaultSuffix after its fallback overwrite check.
    defaultSuffix: ""

    Component.onCompleted: selectedFile = suggestedFile
    onAccepted: DialogRuntime.acceptExplicitDestination(dialog)
    onRejected: retrySelection = null
}
