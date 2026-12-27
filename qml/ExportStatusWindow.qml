import QtQuick
import QtQuick.Window
import "components"

// Results of saves and exports that were still running when their window was
// asked to close. ViewerSaveCoordinator owns that state and shows this window.
Window {
    id: statusWindow

    required property var hostWindow
    required property bool saveParticipated
    required property bool savePending
    required property bool motionPending
    required property bool animationPending
    required property bool savingFrame
    required property var results
    readonly property bool working: motionPending || animationPending || savePending

    signal dismissRequested()
    signal cancelRequested()

    objectName: "exportCloseWindow"
    flags: Qt.Dialog
    transientParent: hostWindow
    title: saveParticipated ? qsTr("Save and export status") : qsTr("Export status")
    width: 440
    height: 320
    minimumWidth: 440
    minimumHeight: 320
    color: "#1A1D22"
    onClosing: function(close) {
        close.accepted = false
        statusWindow.dismissRequested()
    }

    Column {
        anchors.fill: parent
        anchors.margins: 16
        spacing: 10
        Text {
            width: parent.width
            text: statusWindow.working
                ? (statusWindow.saveParticipated ? qsTr("Save or export in progress") : qsTr("Export in progress"))
                : (statusWindow.saveParticipated ? qsTr("Save and export results") : qsTr("Export results"))
            color: "white"
            font.pixelSize: 18
            font.bold: true
        }
        Text {
            width: parent.width
            text: statusWindow.working
                ? (statusWindow.saveParticipated ? qsTr("Wait for the save or export to finish, or cancel it, before closing the image window.")
                                                 : qsTr("Wait for the export to finish, or cancel it, before closing the image window."))
                : (statusWindow.saveParticipated ? qsTr("Work finished. Review the results below, then close this message.")
                                                 : qsTr("Exports finished. Review the results below, then close this message."))
            color: "white"
            wrapMode: Text.Wrap
        }
        Item {
            width: parent.width
            height: Math.max(50, parent.height - 135)
            Flickable {
                id: closeResultsView
                objectName: "exportCloseResults"
                anchors.fill: parent
                contentHeight: resultColumn.height
                clip: true
                flickableDirection: Flickable.VerticalFlick
                activeFocusOnTab: true
                Accessible.role: Accessible.Pane
                Accessible.name: qsTr("Export results")
                Keys.onPressed: function(event) {
                    if (event.key === Qt.Key_Down || event.key === Qt.Key_PageDown)
                        contentY = Math.min(Math.max(0, contentHeight - height), contentY + height * 0.8)
                    else if (event.key === Qt.Key_Up || event.key === Qt.Key_PageUp)
                        contentY = Math.max(0, contentY - height * 0.8)
                    else
                        return
                    event.accepted = true
                }
                Column {
                    id: resultColumn
                    width: parent.width - 16
                    spacing: 8
                    Text {
                        width: parent.width
                        visible: statusWindow.savePending
                        text: statusWindow.savingFrame ? qsTr("Saving frame…") : qsTr("Saving image…")
                        color: "#F5C451"
                        wrapMode: Text.Wrap
                    }
                    Text {
                        width: parent.width
                        visible: statusWindow.motionPending
                        text: qsTr("Exporting Motion Photo…")
                        color: "#F5C451"
                        wrapMode: Text.Wrap
                    }
                    Text {
                        width: parent.width
                        visible: statusWindow.animationPending
                        text: qsTr("Exporting animation…")
                        color: "#F5C451"
                        wrapMode: Text.Wrap
                    }
                    Repeater {
                        model: statusWindow.results
                        delegate: Text {
                            required property var modelData
                            width: parent ? parent.width : 0
                            text: modelData.title + ": " + modelData.detail
                            textFormat: Text.PlainText
                            color: "white"
                            wrapMode: Text.Wrap
                            Accessible.role: Accessible.StaticText
                            Accessible.name: text
                        }
                    }
                }
            }
            InteractiveScrollBar {
                flickable: closeResultsView
                anchors.right: parent.right
                anchors.top: parent.top
                anchors.bottom: parent.bottom
            }
        }
        Row {
            spacing: 8
            ActionChip {
                objectName: "exportCloseAcknowledge"
                text: qsTr("Close")
                enabled: !statusWindow.working
                onClicked: statusWindow.dismissRequested()
            }
            ActionChip {
                objectName: "exportCloseCancel"
                visible: statusWindow.working
                text: !statusWindow.savePending ? qsTr("Cancel export")
                    : statusWindow.motionPending || statusWindow.animationPending ? qsTr("Cancel both")
                    : qsTr("Cancel save")
                onClicked: statusWindow.cancelRequested()
            }
        }
    }
}
