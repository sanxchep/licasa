// The question asked before a save or export writes its chosen destination. It
// says whether an existing file will be replaced.

import QtQuick.Dialogs
import "DialogRuntime.js" as DialogRuntime
import "FileUrls.js" as FileUrls

MessageDialog {
    required property url destination
    readonly property bool replaces: String(destination).length > 0
        && DialogRuntime.destinationExists(destination)

    objectName: "destinationConfirmation"
    title: qsTr("Confirm destination")
    text: replaces ? qsTr("Replace this file?") : qsTr("Save to this file?")
    // The path comes second: Qt takes text for markup only from tags on its first line.
    informativeText: (replaces ? qsTr("This file already exists and will be replaced:\n%1")
                               : qsTr("A new file will be created:\n%1"))
                     .arg(FileUrls.localPath(destination))
    // Qt 6.4's type data omits this enum from MessageDialog.
    buttons: MessageDialog.Save | MessageDialog.Cancel // qmllint disable type
}
