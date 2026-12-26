pragma ComponentBehavior: Bound

import QtQuick
import "components"

Item {
    id: root

    property bool appVisible: true
    property bool fullScreenMode: true
    visible: appVisible && fullScreenMode
    onFullScreenModeChanged: {
        if (!fullScreenMode)
            historyOpen = false
    }
    property real cornerControlMargin: 24
    property real closeButtonSize: 48
    property bool historyOpen: false
    property bool sessionActive: true
    property bool toastVisible: false
    property string latestCategory: ""
    property string toastCategory: ""
    property string toastOperationKey: ""
    property string toastTitle: ""
    property string toastDetail: ""
    property string delayedToastKey: ""
    property var notifications: []
    readonly property int maximumHistoryEntries: 100
    readonly property int notificationCount: notifications.length
    readonly property bool anyLoading: {
        for (let index = 0; index < notifications.length; ++index) {
            if (notifications[index].ongoing)
                return true
        }
        return false
    }

    // A running operation's Cancel; its owner stops the work and reports the result.
    signal cancelRequested(string key)

    readonly property bool toastCancellable: {
        const index = toastVisible ? pendingIndex(toastOperationKey) : -1
        return index >= 0 && notifications[index].cancellable === true
    }

    function categoryColor(category) {
        if (category === "success")
            return "#42D99B"
        if (category === "error")
            return "#FF727B"
        if (category === "info")
            return "#9DB7FF"
        return "#F5C451"
    }

    function pendingIndex(key) {
        for (let index = 0; index < notifications.length; ++index) {
            const entry = notifications[index]
            if (entry.ongoing && entry.operationKey === key)
                return index
        }
        return -1
    }

    function isLoading(key) {
        return pendingIndex(key) >= 0
    }

    function retainRecent(entries) {
        let completed = 0
        return entries.filter(function(entry) {
            if (entry.ongoing)
                return true
            completed += 1
            return completed <= maximumHistoryEntries
        })
    }

    function clear() {
        hideTimer.stop()
        delayedToastTimer.stop()
        delayedToastKey = ""
        notifications = []
        historyOpen = false
        toastVisible = false
        latestCategory = ""
        toastCategory = ""
        toastOperationKey = ""
        toastTitle = ""
        toastDetail = ""
    }

    function endSession() {
        sessionActive = false
        clear()
    }

    function startSession() {
        if (sessionActive)
            return
        clear()
        sessionActive = true
    }

    function hideToast() {
        hideTimer.stop()
        toastVisible = false
        toastOperationKey = ""
    }

    function showToast(key, category, title, detail) {
        hideToast()
        toastCategory = category
        toastTitle = title
        toastDetail = detail
        if (category === "success")
            return
        toastOperationKey = key
        toastVisible = true
        // Longer messages stay longer. A toast with Cancel stays until its work ends.
        hideTimer.interval = Math.max(2000, Math.min(8000, (title.length + detail.length) * 45))
        if (!toastCancellable)
            hideTimer.restart()
    }

    function begin(key, title, detail, toastDelayMs, cancellable) {
        if (!sessionActive)
            return
        delayedToastTimer.stop()
        delayedToastKey = ""
        hideToast()
        const index = pendingIndex(key)
        if (index >= 0) {
            const entries = notifications.slice()
            entries[index] = Object.assign({}, entries[index], { "title": title, "detail": detail,
                "cancellable": cancellable === true, "cancelling": false })
            notifications = entries
        } else {
            const entries = notifications.slice()
            entries.unshift({
                "operationKey": key,
                "category": "warning",
                "title": title,
                "detail": detail,
                "timeText": Qt.formatTime(new Date(), "hh:mm"),
                "ongoing": true,
                "cancellable": cancellable === true,
                "cancelling": false
            })
            notifications = entries
        }
        latestCategory = "warning"
        if (toastDelayMs > 0) {
            delayedToastKey = key
            delayedToastTimer.interval = toastDelayMs
            delayedToastTimer.restart()
        } else {
            showToast(key, "warning", title, detail)
        }
    }

    function update(key, title, detail) {
        if (!sessionActive)
            return
        const index = pendingIndex(key)
        if (index < 0 || notifications[index].cancelling)
            return
        const entries = notifications.slice()
        entries[index] = Object.assign({}, entries[index], { "title": title, "detail": detail })
        notifications = entries
        if (toastVisible && toastOperationKey === key) {
            toastTitle = title
            toastDetail = detail
        }
    }

    // The work accepted a cancel; its result arrives later through finish().
    function markCancelling(key) {
        const index = pendingIndex(key)
        if (index < 0)
            return
        const title = qsTr("Cancelling…")
        const detail = qsTr("Waiting for the current step to finish.")
        const entries = notifications.slice()
        entries[index] = Object.assign({}, entries[index], { "title": title, "detail": detail,
            "cancellable": false, "cancelling": true })
        notifications = entries
        if (toastVisible && toastOperationKey === key) {
            toastTitle = title
            toastDetail = detail
        }
    }

    function finish(key, category, title, detail, showCompletionToast) {
        if (!sessionActive)
            return
        const index = pendingIndex(key)
        const entries = notifications.slice()
        if (index >= 0)
            entries.splice(index, 1)
        entries.unshift({
            "operationKey": key,
            "category": category,
            "title": title,
            "detail": detail,
            "timeText": Qt.formatTime(new Date(), "hh:mm"),
            "ongoing": false
        })
        notifications = retainRecent(entries)
        latestCategory = category
        if (showCompletionToast === false) {
            if (delayedToastKey === key) {
                delayedToastTimer.stop()
                delayedToastKey = ""
            }
            if (toastOperationKey === key)
                hideToast()
        } else {
            delayedToastTimer.stop()
            delayedToastKey = ""
            showToast(key, category, title, detail)
        }
    }

    function stop(key) {
        const index = pendingIndex(key)
        if (index < 0)
            return
        const entries = notifications.slice()
        entries[index] = Object.assign({}, entries[index], { "ongoing": false })
        notifications = retainRecent(entries)
        if (delayedToastKey === key) {
            delayedToastTimer.stop()
            delayedToastKey = ""
        }
        if (toastOperationKey === key)
            hideToast()
    }

    function scrollHistoryByPage(direction) {
        historyList.contentY = Math.max(0, Math.min(
            Math.max(0, historyList.contentHeight - historyList.height),
            historyList.contentY + direction * historyList.height * 0.8
        ))
    }

    Timer {
        id: hideTimer
        interval: 2000
        repeat: false
        onTriggered: root.hideToast()
    }

    Timer {
        id: delayedToastTimer
        repeat: false
        onTriggered: {
            const key = root.delayedToastKey
            root.delayedToastKey = ""
            const index = root.pendingIndex(key)
            if (index >= 0) {
                const entry = root.notifications[index]
                root.showToast(key, "warning", entry.title, entry.detail)
            }
        }
    }

    RoundIconButton {
        id: historyButton
        objectName: "notificationHistoryButton"
        width: root.fullScreenMode ? 42 : 34
        height: width
        x: root.fullScreenMode
            ? root.width - root.cornerControlMargin - root.closeButtonSize - 12 - width
            : 8
        y: root.fullScreenMode ? root.cornerControlMargin + 3 : 8
        visible: root.appVisible
        iconName: "notifications"
        accessibleName: qsTr("Notifications")
        checkable: true
        checked: root.historyOpen
        onClicked: root.historyOpen = !root.historyOpen

        Rectangle {
            objectName: "notificationIndicator"
            anchors.right: parent.right
            anchors.top: parent.top
            anchors.rightMargin: -3
            anchors.topMargin: -3
            width: 11
            height: width
            radius: width / 2
            visible: root.notificationCount > 0
            color: root.categoryColor(root.anyLoading ? "warning" : root.latestCategory)
            border.width: 2
            border.color: "#202126"
        }
    }

    Rectangle {
        id: toast
        objectName: "notificationToast"
        Accessible.role: Accessible.AlertMessage
        Accessible.name: root.toastTitle
        Accessible.description: root.toastDetail
        width: Math.max(0, Math.min(360, root.width - 16))
        height: toastContent.implicitHeight + 24
        x: root.fullScreenMode
            ? Math.max(8, historyButton.x + historyButton.width - width)
            : 8
        y: historyButton.y + historyButton.height + 10
        visible: root.appVisible && root.toastVisible && !root.historyOpen
            && root.width >= 180 && root.height >= 100
        radius: 16
        color: "#F21A1D22"
        border.width: 1
        border.color: root.categoryColor(root.toastCategory)

        Rectangle {
            x: 12
            y: 17
            width: 9
            height: width
            radius: width / 2
            color: root.categoryColor(root.toastCategory)
        }

        Column {
            id: toastContent
            x: 30
            y: 12
            width: parent.width - 42
            spacing: 3

            Text {
                width: parent.width
                text: root.toastTitle
                // File names and decoder messages are never markup.
                textFormat: Text.PlainText
                color: "#FFFFFF"
                font.pixelSize: 13
                font.weight: Font.DemiBold
                wrapMode: Text.Wrap
            }

            Text {
                width: parent.width
                text: root.toastDetail
                textFormat: Text.PlainText
                visible: text.length > 0
                color: "#C6CDD4"
                font.pixelSize: 11
                wrapMode: Text.Wrap
            }

            ActionChip {
                objectName: "notificationCancel"
                visible: root.toastCancellable
                text: qsTr("Cancel")
                onClicked: root.cancelRequested(root.toastOperationKey)
            }
        }
    }

    Rectangle {
        id: historyPanel
        objectName: "notificationHistoryPanel"
        width: Math.max(0, Math.min(380, root.width - 16))
        height: Math.max(0, Math.min(420, root.height - y - 8))
        x: root.fullScreenMode
            ? Math.max(8, historyButton.x + historyButton.width - width)
            : 8
        y: historyButton.y + historyButton.height + 10
        visible: root.appVisible && root.historyOpen
        radius: 18
        color: "#F21A1D22"
        border.width: 1
        border.color: "#4BFFFFFF"
        clip: true

        MouseArea {
            anchors.fill: parent
            acceptedButtons: Qt.AllButtons
        }

        Text {
            id: historyTitle
            anchors.left: parent.left
            anchors.top: parent.top
            anchors.margins: 18
            text: qsTr("Notifications")
            color: "white"
            font.pixelSize: 17
            font.weight: Font.DemiBold
        }

        Text {
            id: emptyHistory
            anchors.centerIn: parent
            visible: root.notificationCount === 0
            text: qsTr("No notifications yet")
            color: "#BAC1CA"
            font.pixelSize: 12
        }

        ListView {
            id: historyList
            anchors.left: parent.left
            anchors.right: parent.right
            anchors.top: historyTitle.bottom
            anchors.bottom: parent.bottom
            anchors.margins: 12
            anchors.topMargin: 14
            clip: true
            spacing: 7
            model: root.notifications

            delegate: Rectangle {
                id: notificationEntry
                required property var modelData
                width: ListView.view.width
                height: entryText.implicitHeight + 24
                radius: 12
                color: "#20FFFFFF"

                Rectangle {
                    x: 11
                    y: 15
                    width: 8
                    height: width
                    radius: width / 2
                    color: root.categoryColor(notificationEntry.modelData.category)
                }

                Column {
                    id: entryText
                    x: 28
                    y: 12
                    width: parent.width - 80
                    spacing: 3

                    Text {
                        width: parent.width
                        text: notificationEntry.modelData.title
                        textFormat: Text.PlainText
                        color: "white"
                        font.pixelSize: 12
                        font.weight: Font.DemiBold
                        wrapMode: Text.Wrap
                    }

                    Text {
                        width: parent.width
                        text: notificationEntry.modelData.detail
                        textFormat: Text.PlainText
                        visible: text.length > 0
                        color: "#C6CDD4"
                        font.pixelSize: 11
                        wrapMode: Text.Wrap
                    }

                    ActionChip {
                        objectName: "notificationHistoryCancel"
                        visible: notificationEntry.modelData.ongoing
                            && notificationEntry.modelData.cancellable === true
                        text: qsTr("Cancel")
                        onClicked: root.cancelRequested(notificationEntry.modelData.operationKey)
                    }
                }

                Text {
                    anchors.top: parent.top
                    anchors.right: parent.right
                    anchors.margins: 12
                    text: notificationEntry.modelData.timeText
                    color: "#9EA8B2"
                    font.pixelSize: 10
                }
            }
        }
    }
}
