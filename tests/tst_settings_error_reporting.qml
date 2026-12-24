import QtQuick
import QtTest
import "support"

TestCase {
    id: test
    name: "SettingsErrorReporting"
    when: windowShown
    property var viewers: []

    Component { id: viewerComponent; EditorWindow {} }
    Component { id: spyComponent; SignalSpy {} }

    function cleanup() {
        for (const viewer of viewers) viewer.window.clearImageState()
        // Deliver queued window events while the windows are still whole: one handed to
        // destroy() keeps receiving them, and its bindings then read null.
        wait(0)
        for (const viewer of viewers) viewer.window.destroy()
        viewers = []
        testSettingsErrors.end()
    }

    function test_failures_data() {
        const rows = []
        for (const operation of ["viewer", "background"]) {
            for (const windows of [1, 2])
                rows.push({tag: operation + "-" + windows, operation: operation, windows: windows})
        }
        return rows
    }

    function toggleByTitle(item, title) {
        if (item.title === title && typeof item.toggled === "function")
            return item
        const children = item.children
        for (let i = 0; i < children.length; ++i) {
            const toggle = toggleByTitle(children[i], title)
            if (toggle)
                return toggle
        }
        return null
    }

    function test_failures(data) {
        if (Qt.platform.os !== "linux")
            skip("The test uses the Linux settings and autostart paths.")
        verify(testSettingsErrors.begin(data.operation))
        const preferences = testSettingsErrors.preferences()
        const background = testSettingsErrors.background()
        const isBackground = data.operation === "background"
        const operationKey = isBackground ? "background" : "settings"
        const title = isBackground ? "Background process error" : "Settings could not be saved"
        const prefix = isBackground ? "Failed to create autostart directory: "
            : "Failed to save viewer setting: viewer/startInFullscreen"
        const errorSpy = createTemporaryObject(spyComponent, test, {
            target: isBackground ? background : preferences, signalName: "errorOccurred"
        })
        verify(errorSpy.valid)

        for (let i = 0; i < data.windows; ++i) {
            const viewer = viewerComponent.createObject(test, {
                viewerPreferences: preferences, backgroundModeManager: background,
                realFiles: true, smoothMenuMotionEnabled: false
            })
            verify(viewer)
            const notice = findChild(viewer, "notificationCenter")
            viewers.push({window: viewer, notice: notice})
            viewer.show()
            viewer.loadImageUrl(testEditor.image("settings-error-" + i + ".png"), true)
            tryCompare(findChild(viewer, "imageViewport"), "imageStatus", Image.Ready, 10000)
            verify(notice && notice.visible)
            notice.clear()
        }

        let toggle = null
        const window = viewers[0].window
        verify(testEditor.press(findChild(window, "settingsMenuButton")))
        tryVerify(function() {
            const content = findChild(window, "settingsContent")
            if (content)
                toggle = isBackground ? findChild(content, "backgroundServiceRow")
                                      : toggleByTitle(content, "Open in fullscreen")
            return toggle && toggle.visible
        })

        const diagnosticCounts = []
        for (let attempt = 1; attempt <= 2; ++attempt) {
            verify(testEditor.press(toggle))

            compare(errorSpy.count, attempt)
            const message = String(errorSpy.signalArguments[attempt - 1][0])
            verify(message.startsWith(prefix), message)
            compare(message, String(errorSpy.signalArguments[0][0]))
            let visibleToasts = 0
            let noticeEntries = 0
            for (const viewer of viewers) {
                const notice = viewer.notice
                verify(notice.visible && notice.appVisible && notice.toastVisible && !notice.historyOpen)
                compare(notice.toastOperationKey, operationKey)
                compare(notice.toastCategory, "error")
                compare(notice.toastTitle, title)
                compare(notice.toastDetail, message)
                const entries = notice.notifications.filter(function(entry) {
                    return entry.operationKey === operationKey && entry.category === "error"
                })
                compare(entries.length, attempt)
                noticeEntries += entries.length
                ++visibleToasts
            }
            const lines = testSettingsErrors.diagnostics(message)
            diagnosticCounts.push(lines.length)
            verify(testSettingsErrors.blockerIntact())
            if (isBackground)
                compare(background.enabled, false)
            console.info("settings errors " + data.tag + " attempts=" + attempt + " persisted=" + lines.length
                         + " visibleToasts=" + visibleToasts + " notificationEntries=" + noticeEntries
                         + " diagnostics=[" + lines.join(" | ") + "]")
        }
        compare(diagnosticCounts, [1, 2])
    }
}
