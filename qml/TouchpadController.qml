import QtQuick
import "ViewerMath.js" as ViewerMath

// Pinching and two-finger scrolling on a touchpad, for the viewer window and for the
// surface that stands in for it while a floating photo is zoomed on X11.
QtObject {
    id: controller

    required property var viewer
    required property var viewport
    required property var zoomController

    property bool pinching: false
    // Zoom too small to be applied yet. A slow pinch is made of such steps.
    property real pendingFactor: 1.0

    function zoomTarget() {
        return viewer.fullScreenMode ? viewer.fullscreenTargetScale : zoomController.targetScale
    }

    function pinch(window, position, factor, started) {
        const surface = zoomController.gestureSurface
        if (window !== viewer && window !== surface)
            return

        let x = position.x
        let y = position.y
        // Fingers stay with the window they began on, while the photo may have moved to the
        // other one. Zooming expects a place in the window that shows the photo.
        const surfaceShows = !viewer.fullScreenMode && zoomController.gestureActive
        if ((window === surface) !== surfaceShows) {
            const exact = zoomController.currentNativeGeometry()
            const screen = zoomController.gestureScreenGeometry
            const direction = surfaceShows ? 1 : -1
            x += (exact.x - screen.x) * direction
            y += (exact.y - screen.y) * direction
        }

        if (started) {
            pendingFactor = 1.0
            pinching = !viewer.modalInteractionVisible && !viewport.interactionBlocked
                && viewport.imageStatus === Image.Ready
                && (window === surface || viewport.pointHitsImage(position.x, position.y))
        }
        if (!pinching)
            return

        pendingFactor *= factor
        const before = zoomTarget()
        viewer.zoomByFactor(pendingFactor, x, y)
        // At the largest or smallest zoom nothing piles up, so that turning back works at once.
        if (zoomTarget() !== before || Math.abs(pendingFactor - 1.0) > 0.01)
            pendingFactor = 1.0
    }

    // Moves a photo that is larger than the view, up to its edges.
    function scroll(dx, dy) {
        if (!viewer.fullScreenMode) {
            zoomController.panBy(dx, dy)
            return
        }
        viewer.cancelZoomAnimations()
        const left = viewer.contentAreaLeft()
        const top = viewer.contentAreaTop()
        const x = viewer.imageX() - left
        const y = viewer.imageY() - top
        viewer.panX += ViewerMath.scrolledPosition(
            x, dx, viewer.imageWidth() * viewer.currentScale, viewer.contentAreaWidth()) - x
        viewer.panY += ViewerMath.scrolledPosition(
            y, dy, viewer.imageHeight() * viewer.currentScale, viewer.contentAreaHeight()) - y
    }
}
