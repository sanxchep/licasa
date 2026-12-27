pragma ComponentBehavior: Bound

import QtQuick
import QtQuick.Window
import "components"
import "ShortcutCatalog.js" as ShortcutCatalog

FocusScope {
    id: root
    objectName: "keyboardShortcutsDialog"
    required property Item backdropSource
    property bool smoothMotionEnabled: true
    property bool opened: false
    property bool closing: false
    // The row the keys are on while the list has focus.
    property int currentRow: 0
    readonly property bool blurAvailable: GraphicsInfo.api !== GraphicsInfo.Software
        && GraphicsInfo.api !== GraphicsInfo.Unknown
    readonly property int motionDuration: smoothMotionEnabled ? 140 : 0
    signal dismissed()

    anchors.fill: parent
    focus: true
    opacity: opened ? 1 : 0

    function closeHelp() {
        if (closing) return
        closing = true
        opened = false
        dismissTimer.restart()
    }

    function scrollBy(amount) {
        list.contentY = Math.max(0, Math.min(Math.max(0, list.contentHeight - list.height),
            list.contentY + amount))
    }

    // Each row takes keyboard focus in turn, so a screen reader reads one
    // shortcut at a time.
    function shortcutRows() {
        const rows = []
        for (let i = 0; i < categories.count; ++i) {
            const items = categories.itemAt(i).children
            for (let j = 0; j < items.length; ++j)
                if (items[j].objectName === "shortcutRow") rows.push(items[j])
        }
        return rows
    }

    function rowTop(row) { return row.parent.y + row.y }

    function revealRow(row) {
        let top = rowTop(row)
        const bottom = top + row.height
        // A category's first row brings its heading into view when both fit.
        if (row.index === 0 && bottom - row.parent.y <= list.height) top = row.parent.y
        if (top < list.contentY) list.contentY = top
        else if (bottom > list.contentY + list.height) list.contentY = Math.min(top, bottom - list.height)
    }

    function focusRow(index) {
        const rows = shortcutRows()
        const row = rows[Math.max(0, Math.min(rows.length - 1, index))]
        row.forceActiveFocus(Qt.TabFocusReason)
        revealRow(row)
    }

    function stepRow(step) {
        const row = shortcutRows()[currentRow]
        const top = rowTop(row)
        // A row taller than a tiny window is scrolled through before moving on.
        const unread = step > 0 ? top + row.height > list.contentY + list.height + 1 : top < list.contentY - 1
        if (row.height > list.height && unread) scrollBy(step * 48)
        else focusRow(currentRow + step)
    }

    function pageRows(direction) {
        const rows = shortcutRows()
        const page = list.height * 0.8
        const from = rowTop(rows[currentRow])
        let index = currentRow
        while (rows[index + direction] && Math.abs(rowTop(rows[index + direction]) - from) <= page) index += direction
        scrollBy(direction * page)
        focusRow(index === currentRow ? currentRow + direction : index)
    }

    // Accept the override as well as the key: Window shortcuts are resolved
    // before ordinary key handling, including during the closing transition.
    Keys.onShortcutOverride: function(event) { event.accepted = true }
    Keys.onPressed: function(event) {
        event.accepted = true
        const inList = listFocus.activeFocus
        if (event.key === Qt.Key_Escape) {
            if (!event.isAutoRepeat) closeHelp()
        } else if (event.key === Qt.Key_Tab || event.key === Qt.Key_Backtab) {
            if (closeButton.activeFocus) listFocus.forceActiveFocus(Qt.TabFocusReason)
            else closeButton.forceActiveFocus(Qt.BacktabFocusReason)
        } else if (event.key === Qt.Key_PageDown || event.key === Qt.Key_Space) {
            if (inList) pageRows(1)
            else scrollBy(list.height * 0.8)
        } else if (event.key === Qt.Key_PageUp) {
            if (inList) pageRows(-1)
            else scrollBy(-list.height * 0.8)
        } else if (event.key === Qt.Key_Down) {
            if (inList) stepRow(1)
            else scrollBy(48)
        } else if (event.key === Qt.Key_Up) {
            if (inList) stepRow(-1)
            else scrollBy(-48)
        } else if (event.key === Qt.Key_Home) {
            if (inList) focusRow(0)
            else list.contentY = 0
        } else if (event.key === Qt.Key_End) {
            if (inList) focusRow(shortcutRows().length - 1)
            else list.contentY = Math.max(0, list.contentHeight - list.height)
        }
    }

    Behavior on opacity { NumberAnimation { duration: root.motionDuration } }
    Timer { id: dismissTimer; interval: Math.max(1, root.motionDuration); onTriggered: root.dismissed() }

    ShaderEffectSource {
        id: capture
        objectName: "shortcutsBackdropCapture"
        visible: false
        sourceItem: root.blurAvailable ? root.backdropSource : null
        live: false
        textureSize.width: Math.max(1, Math.round(root.width * Math.min(1, 640 / Math.max(1, root.width), 384 / Math.max(1, root.height))))
        textureSize.height: Math.max(1, Math.round(root.height * Math.min(1, 640 / Math.max(1, root.width), 384 / Math.max(1, root.height))))
        onTextureSizeChanged: if (root.blurAvailable) scheduleUpdate()
    }
    ShaderEffect {
        anchors.fill: parent
        visible: root.blurAvailable
        property var source: capture
        property vector2d texelStep: Qt.vector2d(1 / capture.textureSize.width, 1 / capture.textureSize.height)
        fragmentShader: "qrc:/Licasa/assets/shaders/shortcuts-blur.frag.qsb"
    }
    Rectangle { anchors.fill: parent; color: root.blurAvailable ? "#A6000000" : "#C4000000" }
    MouseArea {
        anchors.fill: parent
        acceptedButtons: Qt.AllButtons
        onWheel: function(wheel) { wheel.accepted = true }
    }

    Rectangle {
        id: card
        objectName: "shortcutsCard"
        width: Math.max(1, Math.min(720, root.width - (root.width < 480 ? 24 : 64)))
        height: Math.max(1, Math.min(680, root.height - (root.height < 480 ? 24 : 64)))
        anchors.centerIn: parent
        radius: 22
        color: "#202020"
        border.width: 1
        border.color: "#40FFFFFF"
        clip: true
        Accessible.role: Accessible.Dialog
        Accessible.name: qsTr("Keyboard shortcuts")
        Accessible.description: qsTr("Browse shortcuts by category. Escape closes this dialog and returns to your previous view.")

        MouseArea {
            anchors.fill: parent
            acceptedButtons: Qt.AllButtons
            onWheel: function(wheel) { root.scrollBy(-(wheel.pixelDelta.y || wheel.angleDelta.y / 120 * 72)); wheel.accepted = true }
        }
        Item {
            id: header
            objectName: "shortcutsHeader"
            x: 20
            width: parent.width - 40
            height: Math.max(68, heading.implicitHeight + 32)
            Text {
                id: heading
                anchors.left: parent.left
                anchors.right: closeButton.left
                anchors.rightMargin: 12
                anchors.verticalCenter: parent.verticalCenter
                text: qsTr("Keyboard shortcuts")
                maximumLineCount: 2
                elide: Text.ElideRight
                wrapMode: Text.Wrap
                color: "white"
                font.pixelSize: 21
                font.weight: Font.DemiBold
                Accessible.ignored: true
            }
            RoundIconButton {
                id: closeButton
                objectName: "closeKeyboardShortcutsButton"
                width: 36
                height: 36
                anchors.right: parent.right
                anchors.verticalCenter: parent.verticalCenter
                iconName: "close"
                accessibleName: qsTr("Close keyboard shortcuts")
                animationDuration: root.motionDuration
                onClicked: root.closeHelp()
            }
        }
        Rectangle { x: 20; y: header.height; width: parent.width - 40; height: 1; color: "#24FFFFFF" }
        FocusScope {
            id: listFocus
            objectName: "shortcutsListFocus"
            x: 12
            y: header.height + 9
            width: parent.width - 24
            height: Math.max(1, parent.height - y - 12)
            activeFocusOnTab: true
            Accessible.role: Accessible.List
            Accessible.name: qsTr("Shortcut categories")
            Accessible.description: qsTr("Use the arrow keys or Page Up and Page Down to move through the shortcuts.")
            Accessible.focusable: true
            Accessible.focused: activeFocus
            Flickable {
                id: list
                objectName: "shortcutsList"
                anchors.fill: parent
                anchors.margins: 8
                anchors.rightMargin: 18
                clip: true
                boundsBehavior: Flickable.StopAtBounds
                contentWidth: width
                contentHeight: groups.height
                Column {
                    id: groups
                    width: list.width
                    spacing: 24
                    Repeater {
                        id: categories
                        model: ShortcutCatalog.groups()
                        delegate: Column {
                            id: category
                            required property var modelData
                            required property int index
                            width: groups.width
                            spacing: 8
                            Accessible.role: Accessible.Grouping
                            Accessible.name: modelData.title + (modelData.note ? ". " + modelData.note : "")
                            Text {
                                width: parent.width
                                text: category.modelData.title
                                color: "#E8FFFFFF"
                                font.pixelSize: 13
                                font.weight: Font.DemiBold
                                wrapMode: Text.Wrap
                                Accessible.role: Accessible.Heading
                                Accessible.name: text + (category.modelData.note ? ". " + category.modelData.note : "")
                            }
                            Text {
                                width: parent.width
                                visible: text.length > 0
                                text: category.modelData.note || ""
                                color: "#BBBBBB"
                                font.pixelSize: 12
                                wrapMode: Text.Wrap
                                Accessible.ignored: true
                            }
                            Repeater {
                                model: category.modelData.rows
                                delegate: Rectangle {
                                    id: entry
                                    objectName: "shortcutRow"
                                    required property var modelData
                                    required property int index
                                    width: category.width
                                    height: rowContents.height + 20
                                    radius: 10
                                    color: activeFocus ? "#353535" : "#292929"
                                    border.width: activeFocus ? 1 : 0
                                    border.color: "#B8FFFFFF"
                                    // Focus entering the list lands here until the keys pick another row.
                                    focus: category.index === 0 && index === 0
                                    onActiveFocusChanged: if (activeFocus) {
                                        root.currentRow = root.shortcutRows().indexOf(entry)
                                        root.revealRow(entry)
                                    }
                                    // Client is the role Orca 46 and 51 both read cleanly: with
                                    // StaticText, 46 reads the whole category on entry; with
                                    // ListItem, 51 announces a wrong list size.
                                    Accessible.role: Accessible.Client
                                    Accessible.name: modelData.action + ". " + modelData.keys.map(ShortcutCatalog.spokenKey).join(", ")
                                        + (modelData.note ? ". " + modelData.note : "")
                                    Accessible.focusable: true
                                    Accessible.focused: activeFocus
                                    Column {
                                        id: rowContents
                                        x: 12
                                        y: 10
                                        width: parent.width - 24
                                        spacing: 6
                                        Accessible.ignored: true
                                        Text {
                                            width: parent.width
                                            text: entry.modelData.action
                                            color: "white"
                                            font.pixelSize: 13
                                            wrapMode: Text.Wrap
                                            Accessible.ignored: true
                                        }
                                        Flow {
                                            width: parent.width
                                            spacing: 5
                                            Repeater {
                                                model: entry.modelData.keys
                                                delegate: Rectangle {
                                                    id: keycap
                                                    objectName: "shortcutKeycap"
                                                    required property string modelData
                                                    readonly property string displayedKey: ShortcutCatalog.displayKey(modelData, formattedKey.nativeText)
                                                    // Measured unwrapped: keyLabel wraps to this width, so it can't also set it.
                                                    width: Math.min(rowContents.width, keyNatural.implicitWidth + 16)
                                                    height: keyLabel.implicitHeight + 8
                                                    color: "#383838"
                                                    radius: 5
                                                    border.width: 1
                                                    border.color: "#28FFFFFF"
                                                    Accessible.ignored: true
                                                    Shortcut { id: formattedKey; enabled: false; sequence: keycap.modelData }
                                                    Text {
                                                        id: keyNatural
                                                        visible: false
                                                        text: keycap.displayedKey
                                                        font: keyLabel.font
                                                    }
                                                    Text {
                                                        id: keyLabel
                                                        x: 8
                                                        y: 4
                                                        width: parent.width - 16
                                                        text: keycap.displayedKey
                                                        color: "#EBEBEB"
                                                        font.pixelSize: 12
                                                        wrapMode: Text.Wrap
                                                        Accessible.ignored: true
                                                    }
                                                }
                                            }
                                        }
                                        Text {
                                            width: parent.width
                                            visible: text.length > 0
                                            text: entry.modelData.note
                                            color: "#BBBBBB"
                                            font.pixelSize: 12
                                            wrapMode: Text.Wrap
                                            Accessible.ignored: true
                                        }
                                    }
                                }
                            }
                        }
                    }
                }
            }
            InteractiveScrollBar {
                anchors.right: parent.right
                anchors.top: list.top
                anchors.bottom: list.bottom
                flickable: list
            }
        }
    }
    Component.onCompleted: {
        opened = true
        closeButton.forceActiveFocus(Qt.PopupFocusReason)
        if (blurAvailable) capture.scheduleUpdate()
    }
}
