import QtQuick

// The viewer can use this type while the export implementation stays URL-loaded.
Item {
    property bool dialogVisible: false

    signal motionExportRequested()
    signal animationExportRequested()
    signal dialogFailed(string message)
    signal destinationRejected(string message)
    signal dialogClosed()
}
