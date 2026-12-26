import QtQml

// Takes OpenDialog.qml's place in the QML tests. It loads but cannot be created,
// so a test sees the picker pending first and failed only afterwards.
QtObject {
    property var formatSupport
    required property bool neverProvided
}
