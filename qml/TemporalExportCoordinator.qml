import QtQuick
import "FileUrls.js" as FileUrls

// Lazy Item 12 presentation coordinator. Main.qml instantiates this only on
// an explicit export request for a Motion Photo or animated image, keeping
// the ordinary JPEG/PNG startup path free of export-specific QML objects.
TemporalExportEndpoint {
    id: coordinator

    required property url sourceUrl
    required property bool imageAnimated
    required property var motionExportService
    required property var animationExportService
    property int sourceGeneration: 0
    property url motionSourceAtOpen: ""
    property url animationSourceAtOpen: ""
    property var motionServiceAtOpen: null
    property var animationServiceAtOpen: null
    property int motionGenerationAtOpen: -1
    property int animationGenerationAtOpen: -1

    dialogVisible: Boolean(
        (motionExportDialogLoader.active && !motionExportDialogLoader.dialog && motionExportDialogLoader.status !== Loader.Error)
        || (animationExportDialogLoader.active && !animationExportDialogLoader.dialog && animationExportDialogLoader.status !== Loader.Error)
        || (motionExportDialogLoader.dialog && (motionExportDialogLoader.dialog.visible || motionExportDialogLoader.dialog.confirmationPending))
        || (animationExportDialogLoader.dialog && (animationExportDialogLoader.dialog.visible || animationExportDialogLoader.dialog.confirmationPending)))

    onMotionExportRequested: openMotionExportDialog()
    onAnimationExportRequested: openAnimationExportDialog()

    function resetFailedDialog(loader: Loader) {
        if (loader.status !== Loader.Error)
            return
        dialogFailed(qsTr("The export picker could not be loaded. Check the installation and try again."))
        failedDialogResetTimer.pendingLoaders = failedDialogResetTimer.pendingLoaders.concat([loader])
        failedDialogResetTimer.restart()
    }

    Timer {
        id: failedDialogResetTimer
        property var pendingLoaders: []
        interval: 0
        repeat: false
        onTriggered: {
            const failed = pendingLoaders
            pendingLoaders = []
            for (let index = 0; index < failed.length; ++index) {
                const loader = failed[index]
                if (loader && loader.status === Loader.Error) {
                    loader.active = false
                    loader.source = ""
                }
            }
        }
    }

    visible: false

    function suggestedMotionExportUrl() {
        const service = motionExportService
        if (!FileUrls.isLocal(sourceUrl)
                || !service
                || !service.available
                || service.suggestedSuffix.length === 0) {
            return ""
        }

        return FileUrls.suggestedCopy(sourceUrl, "motion", service.suggestedSuffix)
    }

    function exportMotionCopy(destinationUrl) {
        const service = motionExportService
        if (!FileUrls.isLocal(destinationUrl)
                || !service
                || !service.available
                || service.busy) {
            return
        }
        service.exportCopy(destinationUrl)
    }

    function acceptMotionDestination(destinationUrl) {
        if (String(sourceUrl) === String(motionSourceAtOpen)
                && sourceGeneration === motionGenerationAtOpen
                && motionExportService === motionServiceAtOpen)
            exportMotionCopy(destinationUrl)
        else
            destinationRejected(qsTr("The photo changed. Open the export dialog again. No file was saved."))
    }

    function openMotionExportDialog() {
        const service = motionExportService
        if (dialogVisible || (motionExportDialogLoader.active && !motionExportDialogLoader.dialog)
                || (animationExportDialogLoader.active && !animationExportDialogLoader.dialog)
                || !FileUrls.isLocal(sourceUrl)
                || !service
                || !service.available
                || service.busy
                || service.suggestedSuffix.length === 0) {
            return
        }

        const suggestion = suggestedMotionExportUrl()
        if (motionExportDialogLoader.dialog && (String(motionSourceAtOpen) !== String(sourceUrl)
                || motionGenerationAtOpen !== sourceGeneration || motionServiceAtOpen !== service))
            motionExportDialogLoader.dialog.retrySelection = null
        motionSourceAtOpen = sourceUrl
        motionGenerationAtOpen = sourceGeneration
        motionServiceAtOpen = service
        const suffix = service.suggestedSuffix
        if (motionExportDialogLoader.dialog) {
            motionExportDialogLoader.dialog.suggestedFile = suggestion
            motionExportDialogLoader.dialog.suggestedSuffix = suffix
            motionExportDialogLoader.dialog.openSafely()
            return
        }

        if (!motionExportDialogLoader.active) {
            motionExportDialogLoader.setSource(
                "qrc:/Licasa/qml/MotionExportDialog.qml",
                {
                    "suggestedFile": suggestion,
                    "suggestedSuffix": suffix
                }
            )
            motionExportDialogLoader.active = true
        }
    }

    function currentAnimationExportSuffix() {
        if (!imageAnimated
                || !FileUrls.isLocal(sourceUrl)) {
            return ""
        }

        return FileUrls.parts(sourceUrl).suffix
    }

    function suggestedAnimationExportUrl() {
        const suffix = currentAnimationExportSuffix()
        if (suffix.length === 0)
            return ""

        return FileUrls.suggestedCopy(sourceUrl, "animation", suffix)
    }

    function exportAnimationCopy(destinationUrl) {
        const service = animationExportService
        if (!imageAnimated
                || !FileUrls.isLocal(sourceUrl)
                || !FileUrls.isLocal(destinationUrl)
                || !service
                || service.busy) {
            return
        }
        service.exportCopy(sourceUrl, destinationUrl)
    }

    function acceptAnimationDestination(destinationUrl) {
        if (String(sourceUrl) === String(animationSourceAtOpen)
                && sourceGeneration === animationGenerationAtOpen
                && animationExportService === animationServiceAtOpen)
            exportAnimationCopy(destinationUrl)
        else
            destinationRejected(qsTr("The photo changed. Open the export dialog again. No file was saved."))
    }

    function openAnimationExportDialog() {
        const service = animationExportService
        if (dialogVisible || (animationExportDialogLoader.active && !animationExportDialogLoader.dialog)
                || (motionExportDialogLoader.active && !motionExportDialogLoader.dialog)
                || !imageAnimated || !service || service.busy)
            return

        const suffix = currentAnimationExportSuffix()
        const suggestion = suggestedAnimationExportUrl()
        if (suffix.length === 0 || !FileUrls.isLocal(suggestion))
            return

        if (animationExportDialogLoader.dialog && (String(animationSourceAtOpen) !== String(sourceUrl)
                || animationGenerationAtOpen !== sourceGeneration || animationServiceAtOpen !== service))
            animationExportDialogLoader.dialog.retrySelection = null
        animationSourceAtOpen = sourceUrl
        animationGenerationAtOpen = sourceGeneration
        animationServiceAtOpen = service

        if (animationExportDialogLoader.dialog) {
            animationExportDialogLoader.dialog.suggestedFile = suggestion
            animationExportDialogLoader.dialog.suggestedSuffix = suffix
            animationExportDialogLoader.dialog.openSafely()
            return
        }

        if (!animationExportDialogLoader.active) {
            animationExportDialogLoader.setSource(
                "qrc:/Licasa/qml/AnimationExportDialog.qml",
                {
                    "suggestedFile": suggestion,
                    "suggestedSuffix": suffix
                }
            )
            animationExportDialogLoader.active = true
        }
    }

    Connections {
        target: coordinator.motionExportService

        function onExportCompleted(sourceUrl, destinationUrl) {
            if (FileUrls.isLocal(coordinator.sourceUrl)
                    && sourceUrl.toString() === String(coordinator.sourceUrl)) {
                console.info(qsTr("Exported Motion Photo video:"), destinationUrl.toString())
            }
        }

        function onExportFailed(sourceUrl, message) {
            if (FileUrls.isLocal(coordinator.sourceUrl)
                    && sourceUrl.toString() === String(coordinator.sourceUrl)) {
                console.warn(qsTr("Motion Photo export failed:"), message)
            }
        }
    }

    Connections {
        target: coordinator.animationExportService

        function onExportCompleted(sourceUrl, destinationUrl) {
            if (FileUrls.isLocal(coordinator.sourceUrl)
                    && sourceUrl.toString() === String(coordinator.sourceUrl)) {
                console.info(qsTr("Exported animation copy:"), destinationUrl.toString())
            }
        }

        function onExportFailed(sourceUrl, message) {
            if (FileUrls.isLocal(coordinator.sourceUrl)
                    && sourceUrl.toString() === String(coordinator.sourceUrl)) {
                console.warn(qsTr("Animation export failed:"), message)
            }
        }
    }

    Loader {
        id: motionExportDialogLoader
        objectName: "motionExportDialogLoader"
        onStatusChanged: coordinator.resetFailedDialog(motionExportDialogLoader)
        readonly property var dialog: item
        active: false
        asynchronous: true

        onLoaded: {
            if (dialog) {
                dialog.fileChosen.connect(coordinator.acceptMotionDestination)
                dialog.openFailed.connect(coordinator.dialogFailed)
                dialog.destinationRejected.connect(coordinator.destinationRejected)
                dialog.accepted.connect(function() {
                    if (!dialog.confirmationPending) coordinator.dialogClosed()
                })
                dialog.rejected.connect(coordinator.dialogClosed)
                dialog.confirmation.accepted.connect(coordinator.dialogClosed)
                dialog.confirmation.rejected.connect(coordinator.dialogClosed)
                if (String(coordinator.sourceUrl) === String(coordinator.motionSourceAtOpen)
                        && coordinator.sourceGeneration === coordinator.motionGenerationAtOpen
                        && coordinator.motionExportService === coordinator.motionServiceAtOpen)
                    dialog.openSafely()
                else {
                    coordinator.destinationRejected(qsTr("The photo changed. Open the export dialog again. No file was saved."))
                    coordinator.dialogClosed()
                }
            }
        }
    }

    Loader {
        id: animationExportDialogLoader
        objectName: "animationExportDialogLoader"
        onStatusChanged: coordinator.resetFailedDialog(animationExportDialogLoader)
        readonly property var dialog: item
        active: false
        asynchronous: true

        onLoaded: {
            if (dialog) {
                dialog.fileChosen.connect(coordinator.acceptAnimationDestination)
                dialog.openFailed.connect(coordinator.dialogFailed)
                dialog.destinationRejected.connect(coordinator.destinationRejected)
                dialog.accepted.connect(function() {
                    if (!dialog.confirmationPending) coordinator.dialogClosed()
                })
                dialog.rejected.connect(coordinator.dialogClosed)
                dialog.confirmation.accepted.connect(coordinator.dialogClosed)
                dialog.confirmation.rejected.connect(coordinator.dialogClosed)
                if (String(coordinator.sourceUrl) === String(coordinator.animationSourceAtOpen)
                        && coordinator.sourceGeneration === coordinator.animationGenerationAtOpen
                        && coordinator.animationExportService === coordinator.animationServiceAtOpen)
                    dialog.openSafely()
                else {
                    coordinator.destinationRejected(qsTr("The photo changed. Open the export dialog again. No file was saved."))
                    coordinator.dialogClosed()
                }
            }
        }
    }
}
