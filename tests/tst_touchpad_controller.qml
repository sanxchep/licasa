import QtQuick
import QtTest
import "../qml"
import "../qml/ViewerMath.js" as ViewerMath

TestCase {
    name: "TouchpadController"

    QtObject {
        id: surface
    }

    QtObject {
        id: viewer
        property bool fullScreenMode: true
        property bool modalInteractionVisible: false
        property real fullscreenTargetScale: 1.0
        property real currentScale: fullscreenTargetScale
        property real panX: 0
        property real panY: 0
        property point lastPlace
        property int zooms: 0

        // The viewer ignores a change that is too small to see.
        function limited(from, factor) {
            const target = ViewerMath.clamp(from * factor, 0.02, 4.0)
            return Math.abs(target - from) < 0.0001 ? from : target
        }
        function zoomByFactor(factor, x, y) {
            zooms += 1
            lastPlace = Qt.point(x, y)
            if (fullScreenMode)
                fullscreenTargetScale = limited(fullscreenTargetScale, factor)
            else
                zoom.targetScale = limited(zoom.targetScale, factor)
        }
        function cancelZoomAnimations() {}
        function contentAreaLeft() { return 100 }
        function contentAreaTop() { return 0 }
        function contentAreaWidth() { return 800 }
        function contentAreaHeight() { return 600 }
        function imageWidth() { return 1000 }
        function imageHeight() { return 500 }
        function imageX() { return 100 + (800 - 1000 * currentScale) / 2 + panX }
        function imageY() { return (600 - 500 * currentScale) / 2 + panY }
    }

    QtObject {
        id: viewport
        property bool interactionBlocked: false
        property int imageStatus: Image.Ready
        function pointHitsImage(x, y) { return x < 900 }
    }

    QtObject {
        id: zoom
        property var gestureSurface: surface
        property bool gestureActive: false
        property rect gestureScreenGeometry: Qt.rect(1920, 0, 1920, 1080)
        property real targetScale: 1.0
        property point panned: Qt.point(0, 0)
        function currentNativeGeometry() { return Qt.rect(2020, 50, 640, 480) }
        function panBy(dx, dy) { panned = Qt.point(panned.x + dx, panned.y + dy) }
    }

    TouchpadController {
        id: touchpad
        viewer: viewer
        viewport: viewport
        zoomController: zoom
    }

    function init() {
        viewer.fullScreenMode = true
        viewer.modalInteractionVisible = false
        viewer.fullscreenTargetScale = 1.0
        viewer.panX = 0
        viewer.panY = 0
        viewer.zooms = 0
        viewport.interactionBlocked = false
        viewport.imageStatus = Image.Ready
        zoom.gestureActive = false
        zoom.targetScale = 1.0
        zoom.panned = Qt.point(0, 0)
    }

    function test_pinchFollowsTheFingers() {
        touchpad.pinch(viewer, Qt.point(30, 40), 1.5, true)
        touchpad.pinch(viewer, Qt.point(30, 40), 1.2, false)
        fuzzyCompare(viewer.fullscreenTargetScale, 1.8, 0.0001)
        compare(viewer.lastPlace, Qt.point(30, 40))
    }

    function test_slowPinchIsNotLost() {
        viewer.fullscreenTargetScale = 0.05
        for (let step = 0; step < 100; ++step)
            touchpad.pinch(viewer, Qt.point(30, 40), 1.001, step === 0)
        verify(viewer.fullscreenTargetScale > 0.05 * 1.09)
    }

    function test_turningBackAtTheLargestZoomWorksAtOnce() {
        viewer.fullscreenTargetScale = 4.0
        for (let step = 0; step < 20; ++step)
            touchpad.pinch(viewer, Qt.point(30, 40), 1.1, step === 0)
        touchpad.pinch(viewer, Qt.point(30, 40), 0.9, false)
        fuzzyCompare(viewer.fullscreenTargetScale, 3.6, 0.0001)
    }

    function test_pinchIsIgnored_data() {
        return [{ tag: "beside the photo", x: 950 },
                { tag: "over a panel", blocked: true },
                { tag: "behind a dialog", dialog: true },
                { tag: "without a photo", empty: true }]
    }

    function test_pinchIsIgnored(data) {
        viewport.interactionBlocked = data.blocked === true
        viewer.modalInteractionVisible = data.dialog === true
        viewport.imageStatus = data.empty ? Image.Null : Image.Ready
        const place = Qt.point(data.x || 30, 40)
        touchpad.pinch(viewer, place, 1.5, true)
        touchpad.pinch(viewer, place, 1.5, false)
        compare(viewer.zooms, 0)
    }

    function test_pinchGoesOnWhenTheWindowShrinksFromUnderIt() {
        viewer.fullScreenMode = false
        touchpad.pinch(viewer, Qt.point(890, 40), 0.9, true)
        touchpad.pinch(viewer, Qt.point(950, 40), 0.9, false)
        fuzzyCompare(zoom.targetScale, 0.81, 0.0001)
    }

    function test_pinchKeepsItsPlaceBetweenTheTwoWindows() {
        viewer.fullScreenMode = false
        touchpad.pinch(viewer, Qt.point(30, 40), 1.1, true)
        compare(viewer.lastPlace, Qt.point(30, 40))
        zoom.gestureActive = true
        touchpad.pinch(viewer, Qt.point(30, 40), 1.1, false)
        compare(viewer.lastPlace, Qt.point(130, 90))
        touchpad.pinch(surface, Qt.point(130, 90), 1.1, true)
        compare(viewer.lastPlace, Qt.point(130, 90))
        zoom.gestureActive = false
        touchpad.pinch(surface, Qt.point(130, 90), 1.1, false)
        compare(viewer.lastPlace, Qt.point(30, 40))
    }

    function test_scrollStopsAtTheEdges() {
        viewer.fullscreenTargetScale = 2.0
        touchpad.scroll(50, 0)
        compare(viewer.panX, 50)
        touchpad.scroll(5000, 5000)
        compare(viewer.imageX(), 100)
        compare(viewer.imageY(), 0)
        touchpad.scroll(-5000, -5000)
        compare(viewer.imageX(), 900 - 2000)
        compare(viewer.imageY(), 600 - 1000)
    }

    function test_scrollLeavesAPhotoThatFits() {
        viewer.fullscreenTargetScale = 0.5
        touchpad.scroll(30, 30)
        compare(viewer.panX, 0)
        compare(viewer.panY, 0)
    }

    function test_scrollMovesAFloatingPhoto() {
        viewer.fullScreenMode = false
        touchpad.scroll(3, 4)
        compare(zoom.panned, Qt.point(3, 4))
    }
}
