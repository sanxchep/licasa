// The question asked before a save or export replaces an existing file. A new
// file is written without it.
//
// Licasa builds it itself: the buttons of Qt's MessageDialog ignore the
// accessibility Press action on Qt 6.4, and it reopens with the last used button
// still focused, where one Space would replace a file. The sizes and colours are
// those of the Qt 6.4 message dialog it replaces.

import QtQuick
import QtQuick.Controls
import "FileUrls.js" as FileUrls

Dialog {
    id: question

    required property url destination
    readonly property string text: qsTr("Replace this file?")
    readonly property string informativeText:
        qsTr("This file already exists and will be replaced:\n%1").arg(FileUrls.localPath(destination))
    property bool saveClicked: false

    // Only a click on Save is consent, so callers listen for these two signals.
    signal confirmed()
    signal declined()

    // Save, Cancel, Escape and a click outside all end by closing the dialog.
    function answer() {
        const save = saveClicked
        saveClicked = false
        if (save)
            confirmed()
        else
            declined()
    }

    objectName: "destinationConfirmation"
    title: qsTr("Confirm destination")
    anchors.centerIn: parent
    width: parent ? Math.min(320, parent.width - 16) : 320
    leftPadding: 20
    rightPadding: 20
    spacing: 16
    // Keeps the background's border visible around the header.
    leftInset: -1
    rightInset: -1
    topInset: -1
    bottomInset: -1
    focus: true
    standardButtons: Dialog.Save | Dialog.Cancel

    // Cancel takes the focus each time, before the dialog can receive a key.
    onAboutToShow: standardButton(Dialog.Cancel).forceActiveFocus(Qt.TabFocusReason)
    onClosed: answer()

    background: Rectangle {
        implicitWidth: 320
        implicitHeight: 160
        color: question.palette.window
        border.color: question.palette.dark
    }

    header: Pane {
        palette.window: question.palette.light
        padding: 20
        contentItem: Label {
            text: question.title
            horizontalAlignment: Text.AlignHCenter
            elide: Text.ElideRight
            font.bold: true
        }
    }

    contentItem: Column {
        padding: 10
        spacing: 16

        Label {
            width: question.availableWidth - 20
            text: question.text
            wrapMode: Text.Wrap
        }
        Label {
            width: question.availableWidth - 20
            text: question.informativeText
            textFormat: Text.PlainText
            wrapMode: Text.Wrap
        }
    }

    footer: DialogButtonBox {
        alignment: Qt.AlignRight
        spacing: 12
        padding: 20
        topPadding: 0
        delegate: Button {
            // Focus from the popup or a window activation draws no ring by itself.
            onFocusReasonChanged: {
                if (focusReason === Qt.PopupFocusReason || focusReason === Qt.ActiveWindowFocusReason)
                    focusReason = Qt.TabFocusReason
            }
            Accessible.onPressAction: clicked()
        }
        // Emitted before the dialog closes.
        onClicked: function(button) { question.saveClicked = button === question.standardButton(Dialog.Save) }
    }
}
