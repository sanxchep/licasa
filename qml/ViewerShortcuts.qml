import QtQuick
import "ShortcutCatalog.js" as ShortcutCatalog

// The keyboard shortcuts of one viewer window and the reference sheet that
// lists them. The viewer keeps the behaviour; this maps keys to it.
Item {
    id: keys

    required property var viewer
    required property var notifications
    required property var sidePanel
    required property var settingsMenu
    required property var cropBox
    required property Item backdrop

    property bool shortcutsVisible: false

    property real shortcutsSettingsPosition: 0

    property var shortcutsFocusTarget: null

    function openKeyboardShortcuts() {
        if (viewer.modalInteractionVisible || sidePanel.overwriteConfirmationOpen)
            return
        shortcutsFocusTarget = viewer.activeFocusItem
        shortcutsSettingsPosition = settingsMenu.scrollPosition
        shortcutsVisible = true
        shortcutsLoader.setSource("qrc:/Licasa/qml/ShortcutsDialog.qml", {
            backdropSource: backdrop,
            smoothMotionEnabled: viewer.smoothMenuMotionEnabled
        })
        shortcutsLoader.active = true
    }

    function dismissKeyboardShortcuts(restoreFocus) {
        const target = shortcutsFocusTarget
        shortcutsFocusTarget = null
        shortcutsLoader.active = false
        shortcutsLoader.source = ""
        shortcutsVisible = false
        if (restoreFocus) {
            Qt.callLater(function() {
                if (keys.shortcutsVisible || !viewer.visible)
                    return
                if (target && target.visible && target.enabled)
                    target.forceActiveFocus(Qt.PopupFocusReason)
                else if (settingsMenu.panelOpen)
                    settingsMenu.forceActiveFocus(Qt.PopupFocusReason)
                else
                    viewer.contentItem.forceActiveFocus(Qt.PopupFocusReason)
                if (settingsMenu.panelOpen)
                    settingsMenu.restoreScrollPosition(shortcutsSettingsPosition)
            })
        }
    }

    Shortcut {
        objectName: "keyboardShortcutsShortcut"
        sequence: ShortcutCatalog.sequence("help")
        enabled: !keys.viewer.modalInteractionVisible && !keys.sidePanel.overwriteConfirmationOpen
        autoRepeat: false
        onActivated: keys.openKeyboardShortcuts()
    }

    Shortcut { enabled: !keys.viewer.modalInteractionVisible; sequence: ShortcutCatalog.sequence("open"); onActivated: keys.viewer.openFileDialog() }

    Shortcut {
        enabled: !keys.viewer.modalInteractionVisible && !keys.sidePanel.panelVisible
        objectName: "settingsPreferencesShortcut"
        sequence: ShortcutCatalog.sequence("preferences")
        onActivated: keys.settingsMenu.panelOpen = !keys.settingsMenu.panelOpen
    }

    Shortcut {
        objectName: "overwriteSaveShortcut"
        enabled: !keys.viewer.modalInteractionVisible && keys.viewer.editorSourceAvailable
        sequence: ShortcutCatalog.sequence("save")
        onActivated: keys.viewer.requestImageOverwrite()
    }

    Shortcut { enabled: !keys.viewer.modalInteractionVisible && keys.viewer.editorSourceAvailable; sequence: ShortcutCatalog.sequence("saveCopy"); onActivated: keys.viewer.openSaveAsDialog() }

    Shortcut { enabled: !keys.viewer.modalInteractionVisible;
        sequence: ShortcutCatalog.sequence("escape")
        onActivated: {
            if (keys.sidePanel.overwriteConfirmationOpen) {
                keys.sidePanel.cancelSaveConfirmation()
                return
            }
            if (keys.notifications.historyOpen) {
                keys.notifications.historyOpen = false
                return
            }
            if (keys.viewer.editorCropMode) {
                keys.viewer.cancelCropMode()
                return
            }

            if (keys.viewer.editPanelOpen) {
                keys.viewer.setEditPanelOpen(false)
                return
            }

            if (keys.settingsMenu.panelOpen) {
                keys.settingsMenu.panelOpen = false
                return
            }

            if (keys.viewer.fullScreenMode) {
                keys.viewer.exitFullScreenToImage()
                return
            }

            keys.viewer.hideToBackground()
        }
    }

    Shortcut { sequence: ShortcutCatalog.sequence("fit"); enabled: !keys.viewer.modalInteractionVisible && (!keys.settingsMenu.panelOpen && !keys.notifications.historyOpen); onActivated: keys.viewer.fitToWindow() }

    Shortcut { sequence: ShortcutCatalog.sequence("actualSize"); enabled: !keys.viewer.modalInteractionVisible && (!keys.settingsMenu.panelOpen && !keys.notifications.historyOpen); onActivated: keys.viewer.actualSize() }

    Shortcut { enabled: !keys.viewer.modalInteractionVisible;
        sequence: ShortcutCatalog.sequence("crop")
        onActivated: {
            if (keys.viewer.fullScreenMode && keys.viewer.editPanelOpen && !keys.viewer.editorCropMode)
                keys.viewer.beginCropMode()
        }
    }

    Shortcut {
        sequence: ShortcutCatalog.sequence("applyCrop")
        enabled: !keys.viewer.modalInteractionVisible && (keys.viewer.editorCropMode)
        onActivated: {
            if (keys.viewer.editorCropMode)
                keys.viewer.applyDraftCrop()
        }
    }

    Shortcut { enabled: !keys.viewer.modalInteractionVisible; sequence: ShortcutCatalog.sequence("quit"); onActivated: keys.viewer.quitApp() }

    Shortcut { enabled: !keys.viewer.modalInteractionVisible;
        sequence: ShortcutCatalog.sequence("undo")
        onActivated: {
            if (keys.viewer.fullScreenMode && keys.viewer.editPanelOpen)
                keys.viewer.undoEditorChange()
        }
    }

    Shortcut { enabled: !keys.viewer.modalInteractionVisible;
        sequence: ShortcutCatalog.sequence("redo")
        onActivated: {
            if (keys.viewer.fullScreenMode && keys.viewer.editPanelOpen)
                keys.viewer.redoEditorChange()
        }
    }

    Shortcut { enabled: !keys.viewer.modalInteractionVisible; sequence: ShortcutCatalog.sequence("fullscreen"); onActivated: keys.viewer.toggleFullScreen() }

    Shortcut { sequence: ShortcutCatalog.sequence("zoomIn"); enabled: !keys.viewer.modalInteractionVisible && (!keys.settingsMenu.panelOpen && !keys.notifications.historyOpen); onActivated: keys.viewer.zoomFromKeyboard(1.15) }

    Shortcut { sequence: ShortcutCatalog.sequence("zoomInAlias"); enabled: !keys.viewer.modalInteractionVisible && (!keys.settingsMenu.panelOpen && !keys.notifications.historyOpen); onActivated: keys.viewer.zoomFromKeyboard(1.15) }

    Shortcut { sequence: ShortcutCatalog.sequence("zoomOut"); enabled: !keys.viewer.modalInteractionVisible && (!keys.settingsMenu.panelOpen && !keys.notifications.historyOpen); onActivated: keys.viewer.zoomFromKeyboard(1.0 / 1.15) }

    Shortcut {
        objectName: "editorShortcut"
        sequence: ShortcutCatalog.sequence("editor")
        enabled: keys.viewer.editorSourceAvailable && !keys.viewer.modalInteractionVisible && !keys.viewer.editorCropMode && !keys.settingsMenu.panelVisible
        onActivated: {
            if (keys.viewer.fullScreenMode && keys.viewer.hasAssignedImage())
                keys.viewer.setEditPanelOpen(!keys.viewer.editPanelOpen)
        }
    }

    Shortcut {
        objectName: "settingsShortcut"
        sequence: ShortcutCatalog.sequence("settings")
        enabled: !keys.viewer.modalInteractionVisible && !keys.viewer.editorCropMode && !keys.sidePanel.panelVisible
        onActivated: {
            if (keys.viewer.fullScreenMode) {
                keys.notifications.historyOpen = false
                keys.settingsMenu.panelOpen = !keys.settingsMenu.panelOpen
            }
        }
    }

    Shortcut {
        sequence: ShortcutCatalog.sequence("notifications")
        enabled: !keys.viewer.modalInteractionVisible && (keys.viewer.fullScreenMode && !keys.viewer.editPanelOpen && !keys.settingsMenu.panelOpen)
        onActivated: keys.notifications.historyOpen = !keys.notifications.historyOpen
    }

    Shortcut {
        sequence: ShortcutCatalog.sequence("pageDown")
        enabled: !keys.viewer.modalInteractionVisible && (keys.viewer.fullScreenMode && (keys.viewer.editPanelOpen || keys.settingsMenu.panelOpen
            || keys.notifications.historyOpen))
        onActivated: {
            if (keys.notifications.historyOpen)
                keys.notifications.scrollHistoryByPage(1)
            else if (keys.settingsMenu.panelOpen)
                keys.settingsMenu.scrollByPage(1)
            else
                keys.sidePanel.scrollByPage(1)
        }
    }

    Shortcut {
        sequence: ShortcutCatalog.sequence("pageUp")
        enabled: !keys.viewer.modalInteractionVisible && (keys.viewer.fullScreenMode && (keys.viewer.editPanelOpen || keys.settingsMenu.panelOpen
            || keys.notifications.historyOpen))
        onActivated: {
            if (keys.notifications.historyOpen)
                keys.notifications.scrollHistoryByPage(-1)
            else if (keys.settingsMenu.panelOpen)
                keys.settingsMenu.scrollByPage(-1)
            else
                keys.sidePanel.scrollByPage(-1)
        }
    }

    Shortcut {
        sequence: ShortcutCatalog.sequence("adjustTool")
        enabled: !keys.viewer.modalInteractionVisible && (keys.viewer.fullScreenMode && keys.viewer.editPanelOpen)
        onActivated: keys.sidePanel.activateTool("adjust")
    }

    Shortcut {
        sequence: ShortcutCatalog.sequence("cropTool")
        enabled: !keys.viewer.modalInteractionVisible && (keys.viewer.fullScreenMode && keys.viewer.editPanelOpen)
        onActivated: keys.sidePanel.activateTool("crop")
    }

    Shortcut {
        sequence: ShortcutCatalog.sequence("looksTool")
        enabled: !keys.viewer.modalInteractionVisible && (keys.viewer.fullScreenMode && keys.viewer.editPanelOpen)
        onActivated: keys.sidePanel.activateTool("looks")
    }

    Shortcut {
        sequence: ShortcutCatalog.sequence("exportTool")
        enabled: !keys.viewer.modalInteractionVisible && (keys.viewer.fullScreenMode && keys.viewer.editPanelOpen)
        onActivated: keys.sidePanel.activateTool("export")
    }

    Shortcut {
        sequence: ShortcutCatalog.sequence("previous")
        enabled: !keys.viewer.modalInteractionVisible && (keys.viewer.fullScreenMode && !keys.viewer.editPanelOpen && !keys.settingsMenu.panelOpen
            && !keys.notifications.historyOpen
            && !(keys.viewer.temporalControlsItem && keys.viewer.temporalControlsItem.keyboardFocusWithin))
        onActivated: keys.viewer.browseImage(-1)
    }

    Shortcut {
        sequence: ShortcutCatalog.sequence("next")
        enabled: !keys.viewer.modalInteractionVisible && (keys.viewer.fullScreenMode && !keys.viewer.editPanelOpen && !keys.settingsMenu.panelOpen
            && !keys.notifications.historyOpen
            && !(keys.viewer.temporalControlsItem && keys.viewer.temporalControlsItem.keyboardFocusWithin))
        onActivated: keys.viewer.browseImage(1)
    }

    Shortcut {
        sequence: ShortcutCatalog.sequence("zoomUp")
        enabled: !keys.viewer.modalInteractionVisible && (keys.viewer.fullScreenMode && !keys.viewer.editPanelOpen && !keys.settingsMenu.panelOpen
            && !keys.notifications.historyOpen
            && !(keys.viewer.temporalControlsItem && keys.viewer.temporalControlsItem.keyboardFocusWithin))
        onActivated: keys.viewer.zoomFromKeyboard(1.15)
    }

    Shortcut {
        sequence: ShortcutCatalog.sequence("zoomDown")
        enabled: !keys.viewer.modalInteractionVisible && (keys.viewer.fullScreenMode && !keys.viewer.editPanelOpen && !keys.settingsMenu.panelOpen
            && !keys.notifications.historyOpen
            && !(keys.viewer.temporalControlsItem && keys.viewer.temporalControlsItem.keyboardFocusWithin))
        onActivated: keys.viewer.zoomFromKeyboard(1.0 / 1.15)
    }

    Shortcut {
        sequence: ShortcutCatalog.sequence("panLeft")
        enabled: !keys.viewer.modalInteractionVisible && (keys.viewer.fullScreenMode && !keys.settingsMenu.panelOpen
            && !keys.notifications.historyOpen)
        onActivated: keys.viewer.moveImage(-48, 0)
    }

    Shortcut {
        sequence: ShortcutCatalog.sequence("panRight")
        enabled: !keys.viewer.modalInteractionVisible && (keys.viewer.fullScreenMode && !keys.settingsMenu.panelOpen
            && !keys.notifications.historyOpen)
        onActivated: keys.viewer.moveImage(48, 0)
    }

    Shortcut {
        sequence: ShortcutCatalog.sequence("panUp")
        enabled: !keys.viewer.modalInteractionVisible && (keys.viewer.fullScreenMode && !keys.settingsMenu.panelOpen
            && !keys.notifications.historyOpen)
        onActivated: keys.viewer.moveImage(0, -48)
    }

    Shortcut {
        sequence: ShortcutCatalog.sequence("panDown")
        enabled: !keys.viewer.modalInteractionVisible && (keys.viewer.fullScreenMode && !keys.settingsMenu.panelOpen
            && !keys.notifications.historyOpen)
        onActivated: keys.viewer.moveImage(0, 48)
    }

    Shortcut { sequence: ShortcutCatalog.sequence("cropLeft"); enabled: !keys.viewer.modalInteractionVisible && (keys.viewer.editorCropMode); onActivated: keys.cropBox.keyboardAdjust(-1, 0, false) }

    Shortcut { sequence: ShortcutCatalog.sequence("cropRight"); enabled: !keys.viewer.modalInteractionVisible && (keys.viewer.editorCropMode); onActivated: keys.cropBox.keyboardAdjust(1, 0, false) }

    Shortcut { sequence: ShortcutCatalog.sequence("cropUp"); enabled: !keys.viewer.modalInteractionVisible && (keys.viewer.editorCropMode); onActivated: keys.cropBox.keyboardAdjust(0, -1, false) }

    Shortcut { sequence: ShortcutCatalog.sequence("cropDown"); enabled: !keys.viewer.modalInteractionVisible && (keys.viewer.editorCropMode); onActivated: keys.cropBox.keyboardAdjust(0, 1, false) }

    Shortcut { sequence: ShortcutCatalog.sequence("cropResizeLeft"); enabled: !keys.viewer.modalInteractionVisible && (keys.viewer.editorCropMode); onActivated: keys.cropBox.keyboardAdjust(-1, 0, true) }

    Shortcut { sequence: ShortcutCatalog.sequence("cropResizeRight"); enabled: !keys.viewer.modalInteractionVisible && (keys.viewer.editorCropMode); onActivated: keys.cropBox.keyboardAdjust(1, 0, true) }

    Shortcut { sequence: ShortcutCatalog.sequence("cropResizeUp"); enabled: !keys.viewer.modalInteractionVisible && (keys.viewer.editorCropMode); onActivated: keys.cropBox.keyboardAdjust(0, -1, true) }

    Shortcut { sequence: ShortcutCatalog.sequence("cropResizeDown"); enabled: !keys.viewer.modalInteractionVisible && (keys.viewer.editorCropMode); onActivated: keys.cropBox.keyboardAdjust(0, 1, true) }

    Shortcut { enabled: !keys.viewer.modalInteractionVisible;
        sequence: ShortcutCatalog.sequence("reset")
        onActivated: {
            if (keys.viewer.fullScreenMode && keys.viewer.editorSourceAvailable)
                keys.viewer.resetEditorAdjustments()
        }
    }

    Shortcut { enabled: !keys.viewer.modalInteractionVisible;
        sequence: ShortcutCatalog.sequence("compare")
        onActivated: {
            if (keys.viewer.fullScreenMode && keys.viewer.editorSourceAvailable && !keys.viewer.editorCropMode) {
                keys.viewer.compareOriginal = !keys.viewer.compareOriginal
                keys.viewer.scheduleEditedPreviewRefresh()
            }
        }
    }

    Shortcut {
        objectName: "playPauseShortcut"
        sequence: ShortcutCatalog.sequence("playPause")
        enabled: !keys.viewer.modalInteractionVisible && keys.viewer.keyboardPlaybackAvailable
        autoRepeat: false
        onActivated: keys.viewer.togglePlaybackFromKeyboard()
    }

    Shortcut {
        objectName: "previousFrameShortcut"
        sequence: ShortcutCatalog.sequence("previousFrame")
        enabled: !keys.viewer.modalInteractionVisible && keys.viewer.keyboardFrameStepAvailable
        onActivated: keys.viewer.stepFrameFromKeyboard(-1)
    }

    Shortcut {
        objectName: "nextFrameShortcut"
        sequence: ShortcutCatalog.sequence("nextFrame")
        enabled: !keys.viewer.modalInteractionVisible && keys.viewer.keyboardFrameStepAvailable
        onActivated: keys.viewer.stepFrameFromKeyboard(1)
    }

    Loader {
        id: shortcutsLoader
        objectName: "shortcutsLoader"
        anchors.fill: parent
        z: 3000
        active: false
        onStatusChanged: {
            if (status === Loader.Error) {
                keys.dismissKeyboardShortcuts(true)
                keys.notifications.finish("shortcuts", "error", qsTr("Keyboard shortcuts unavailable"),
                    qsTr("The shortcut reference could not be opened. Check the installation and try again."))
            }
        }
    }

    Connections {
        target: shortcutsLoader.item
        function onDismissed() { keys.dismissKeyboardShortcuts(true) }
    }
}
