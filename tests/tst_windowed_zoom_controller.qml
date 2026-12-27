import QtQuick
import QtTest
import "../qml"
import "../qml/ViewerMath.js" as ViewerMath

Item {
    id: testRoot

    width: 1000
    height: 800

    QtObject {
        id: host

        property real x: 100
        property real y: 100
        property real width: 400
        property real height: 200
        property bool visible: true
        property bool fullScreenMode: false
        property bool imageReady: true
        property real minScale: 0.02
        property real maxScale: 16.0
        property bool rasterPixelZoomEnabled: false
        property int zoomAnimationDurationMs: 0
        property real currentScale: 1.0
        property bool fitMode: false
        property real panX: 0.0
        property real panY: 0.0

        function hasImage() {
            return imageReady;
        }

        function imageWidth() {
            return 400;
        }

        function imageHeight() {
            return 200;
        }

        function clamp(value, minimum, maximum) {
            return ViewerMath.clamp(value, minimum, maximum);
        }

        function scaleForBoundingBox(maximumWidth, maximumHeight) {
            return ViewerMath.fitScale(imageWidth(), imageHeight(), maximumWidth, maximumHeight, minScale, maxScale);
        }

        function cancelZoomAnimations() {
            controller.cancelAnimation();
        }
    }

    QtObject {
        id: nativeOps

        property rect screenGeometry: Qt.rect(0, 0, 1000, 800)
        property rect nativeGeometry: Qt.rect(100, 100, 400, 200)
        property point cursorPosition: Qt.point(200, 200)
        property int setGeometryCount: 0
        property var geometrySamples: []
        property int setPositionCount: 0
        property int startSystemMoveCount: 0
        property bool systemMoveSupported: false
        property bool nativeWayland: false
        property bool leftButtonPressed: false
        property bool gestureSupported: false
        property rect inputRectangle: Qt.rect(0, 0, 0, 0)
        property int swapCount: 0
        property int requestedFrames: 0
        property bool rejectGeometry: false

        function currentScreenGeometry() {
            return screenGeometry;
        }

        function globalCursorPosition() {
            return cursorPosition;
        }

        function currentWindowGeometry() {
            return nativeGeometry;
        }

        function startSystemMove() {
            startSystemMoveCount += 1;
            return systemMoveSupported;
        }

        function leftMouseButtonPressed() {
            return leftButtonPressed;
        }

        function traceZoom() {}

        function gestureWindowSupported() {
            return gestureSupported;
        }

        function setWindowInputRectangle(window, x, y, width, height) {
            inputRectangle = Qt.rect(x, y, width, height);
            return true;
        }

        function beginGestureWindows() {
            swapCount += 1;
            return true;
        }

        function endGestureWindows() {
            inputRectangle = Qt.rect(0, 0, 0, 0);
            swapCount += 1;
            return true;
        }

        function requestWindowFrame() {
            requestedFrames += 1;
            return true;
        }

        function setWindowGeometry(window, targetX, targetY, targetWidth, targetHeight) {
            if (rejectGeometry) {
                setGeometryCount += 1;
                Qt.callLater(function() { controller.captureGeometry(); });
                return true;
            }
            nativeGeometry = Qt.rect(targetX, targetY, targetWidth, targetHeight);
            geometrySamples.push({
                "x": targetX,
                "y": targetY,
                "width": targetWidth,
                "height": targetHeight,
                "scale": controller.scale
            });
            window.x = targetX;
            window.y = targetY;
            window.width = targetWidth;
            window.height = targetHeight;
            setGeometryCount += 1;
            return true;
        }

        function setWindowPosition(window, targetX, targetY) {
            if (window === host) {
                nativeGeometry = Qt.rect(
                    targetX,
                    targetY,
                    nativeGeometry.width,
                    nativeGeometry.height
                );
            }
            window.x = targetX;
            window.y = targetY;
            setPositionCount += 1;
            return true;
        }
    }

    QtObject {
        id: gestureMock
        property bool readyForHandoff: false
        property bool visible: true
        property real x: 0
        property real y: 0
        property real opacity: 0
    }

    WindowedZoomController {
        id: controller

        hostWindow: host
        nativeOps: nativeOps
        gestureSurface: gestureMock
    }

    WindowedMoveController {
        id: moveController

        hostWindow: host
        nativeOps: nativeOps
        zoomController: controller
    }

    TestCase {
        name: "WindowedZoomController"

        function init() {
            host.x = 100;
            host.y = 100;
            host.width = 400;
            host.height = 200;
            host.visible = true;
            host.fullScreenMode = false;
            host.imageReady = true;
            host.currentScale = 1.0;
            host.zoomAnimationDurationMs = 0;
            host.fitMode = false;
            host.panX = 0.0;
            host.panY = 0.0;
            host.rasterPixelZoomEnabled = false;
            host.maxScale = 16.0;
            nativeOps.screenGeometry = Qt.rect(0, 0, 1000, 800);
            nativeOps.nativeGeometry = Qt.rect(100, 100, 400, 200);
            nativeOps.cursorPosition = Qt.point(200, 200);
            nativeOps.setGeometryCount = 0;
            nativeOps.geometrySamples = [];
            nativeOps.setPositionCount = 0;
            nativeOps.startSystemMoveCount = 0;
            nativeOps.systemMoveSupported = false;
            nativeOps.nativeWayland = false;
            nativeOps.leftButtonPressed = false;
            moveController.cancel();
            controller.reset();
            gestureMock.readyForHandoff = false;
            gestureMock.visible = true;
            gestureMock.x = 0;
            gestureMock.y = 0;
            gestureMock.opacity = 0;
            nativeOps.gestureSupported = false;
            nativeOps.inputRectangle = Qt.rect(0, 0, 0, 0);
            nativeOps.swapCount = 0;
            nativeOps.requestedFrames = 0;
            nativeOps.rejectGeometry = false;
            controller.restoreGeometry = nativeOps.nativeGeometry;
            controller.restoreGeometryValid = true;
            controller.scale = 1.0;
            controller.targetScale = 1.0;
            controller.stateValid = true;
        }

        function cleanup() {
            moveController.cancel();
            controller.reset();
        }

        function test_manualMoveCrossesStaggeredMonitorWorkAreaBoundary() {
            host.x = 2100;
            host.y = 500;
            nativeOps.nativeGeometry = Qt.rect(2100, 500, 400, 200);
            nativeOps.cursorPosition = Qt.point(2200, 600);

            verify(moveController.begin());
            nativeOps.cursorPosition = Qt.point(100, 100);
            verify(moveController.update());

            compare(host.x, 0);
            compare(host.y, 0);
            compare(nativeOps.nativeGeometry, Qt.rect(0, 0, 400, 200));
            compare(nativeOps.setPositionCount, 1);

            moveController.finish();
            compare(moveController.active, false);
        }

        function test_clickDoesNotIssueANativeMove() {
            nativeOps.cursorPosition = Qt.point(200, 200);

            verify(moveController.begin());
            moveController.finish();

            compare(nativeOps.startSystemMoveCount, 1);
            compare(nativeOps.setPositionCount, 0);
            compare(moveController.active, false);
            compare(moveController.moved, false);
        }

        function test_screenBasedScaleLimitsPreserveAspectRatio() {
            fuzzyCompare(controller.minimumScale(), 0.25, 0.000001);
            fuzzyCompare(controller.openScale(), 0.75, 0.000001);
            fuzzyCompare(controller.maximumScale(), 2.0, 0.000001);
        }

        function test_zoomKeepsNativeWindowExactlyImageSized() {
            controller.zoomToScale(1.5, 200, 100);

            fuzzyCompare(controller.scale, 1.5, 0.000001);
            fuzzyCompare(controller.targetScale, 1.5, 0.000001);
            compare(nativeOps.nativeGeometry, Qt.rect(0, 50, 600, 300));
            compare(controller.restoreGeometry, nativeOps.nativeGeometry);
            fuzzyCompare(controller.imageX(), 0, 0.000001);
            fuzzyCompare(controller.imageY(), 0, 0.000001);
            compare(nativeOps.setGeometryCount, 1);

            controller.zoomToScale(0.75, 300, 150);

            fuzzyCompare(controller.scale, 0.75, 0.000001);
            compare(nativeOps.nativeGeometry, Qt.rect(150, 125, 300, 150));
            compare(controller.restoreGeometry, nativeOps.nativeGeometry);
            compare(nativeOps.setGeometryCount, 2);
        }

        function test_rasterZoomKeepsWindowBoundedAndPansItsPixels() {
            host.rasterPixelZoomEnabled = true;
            host.maxScale = 1000.0;

            controller.zoomToScale(4.0, 200, 100);

            compare(controller.maximumScale(), 1000.0);
            compare(controller.inspectionMode, true);
            compare(nativeOps.nativeGeometry.width, 800);
            compare(nativeOps.nativeGeometry.height, 640);
            verify(controller.imageX() <= 0);
            verify(controller.imageY() <= 0);

            const beforeX = controller.imageX();
            controller.panBy(-100, -50);
            verify(controller.imageX() <= beforeX);
            verify(controller.imageX() >= nativeOps.nativeGeometry.width - 1600);

            controller.anchorAtPointer(400, 300);
            fuzzyCompare(controller.anchorImageX,
                         (400 - controller.imageX()) / controller.scale, 0.000001);

            controller.zoomToScale(64.0, 400, 300);
            compare(controller.scale, 64.0);
            compare(nativeOps.nativeGeometry.width, 800);
            compare(nativeOps.nativeGeometry.height, 640);
            compare(controller.inspectionMode, true);
        }

        function test_animatedZoomKeepsEveryFrameImageSizedOnStaggeredMonitor() {
            host.zoomAnimationDurationMs = 160;
            nativeOps.screenGeometry = Qt.rect(1920, 392, 1920, 1080);
            nativeOps.nativeGeometry = Qt.rect(2500, 392, 400, 200);
            host.x = 2500;
            host.y = 392;

            controller.zoomToScale(2.0, 200, 100);
            compare(controller.targetScale, 2.0);
            compare(controller.zoomAnimation.running, true);
            wait(70);
            verify(controller.scale > 1.0 && controller.scale < 2.0);

            // Retarget from the current animated frame, as consecutive wheel
            // events do on a mouse or touchpad.
            controller.zoomToScale(
                1.5,
                2700 - nativeOps.nativeGeometry.x,
                492 - nativeOps.nativeGeometry.y
            );
            tryCompare(controller.zoomAnimation, "running", false, 1000);
            tryVerify(function() {
                return nativeOps.nativeGeometry.width === 600
                    && nativeOps.nativeGeometry.height === 300
            }, 1000);
            fuzzyCompare(controller.scale, 1.5, 0.000001);
            compare(nativeOps.nativeGeometry.x, 2400);
            compare(nativeOps.nativeGeometry.width, 600);
            compare(nativeOps.nativeGeometry.height, 300);
            verify(nativeOps.geometrySamples.length > 2);
            for (const sample of nativeOps.geometrySamples) {
                compare(sample.width, ViewerMath.scaledExtent(400, sample.scale));
                compare(sample.height, ViewerMath.scaledExtent(200, sample.scale));
                verify(sample.x >= 1920 && sample.y >= 392);
                verify(sample.x + sample.width <= 3840);
                verify(sample.y + sample.height <= 1472);
            }
        }

        function test_gestureZoomPreparesFramesBeforeExactHandoff() {
            gestureMock.readyForHandoff = true;
            nativeOps.gestureSupported = true;
            host.zoomAnimationDurationMs = 160;

            controller.zoomToScale(1.5, 200, 100);
            compare(controller.gestureActive, true);
            compare(nativeOps.swapCount, 1);
            compare(nativeOps.nativeGeometry, Qt.rect(100, 100, 400, 200));
            wait(70);
            compare(nativeOps.setGeometryCount, 0);

            tryCompare(controller, "gesturePreparing", true, 1000);
            compare(nativeOps.setGeometryCount, 1);
            compare(nativeOps.nativeGeometry.width, 600);
            compare(nativeOps.nativeGeometry.height, 300);
            controller.gesturePrepareStartedAt = Date.now() - 100;
            controller.exactFrameSwapped();
            controller.exactFrameSwapped();
            compare(controller.gestureActive, true);
            compare(nativeOps.swapCount, 1);
            controller.exactFrameSwapped();

            compare(controller.gestureActive, false);
            compare(nativeOps.swapCount, 2);
            compare(nativeOps.nativeGeometry, Qt.rect(0, 50, 600, 300));
            compare(nativeOps.inputRectangle, Qt.rect(0, 0, 0, 0));
            compare(gestureMock.opacity, 0);
            compare(gestureMock.x, 0);
        }

        function test_gestureZoomUsesStaggeredMonitorBounds() {
            gestureMock.readyForHandoff = true;
            nativeOps.gestureSupported = true;
            nativeOps.screenGeometry = Qt.rect(1920, 327, 1920, 1080);
            nativeOps.nativeGeometry = Qt.rect(3400, 327, 400, 200);
            host.x = 3400;
            host.y = 327;
            host.zoomAnimationDurationMs = 160;

            controller.zoomToScale(2.0, 20, 20);
            compare(controller.gestureActive, true);
            compare(controller.gestureScreenGeometry, Qt.rect(1920, 327, 1920, 1080));
            compare(nativeOps.inputRectangle, Qt.rect(1480, 0, 400, 200));
            wait(190);
            compare(controller.gestureImageGeometry, Qt.rect(3040, 327, 800, 400));
            compare(nativeOps.setGeometryCount, 0);
        }

        function test_alternatingGestureKeepsStationaryPointerAnchored() {
            gestureMock.readyForHandoff = true;
            nativeOps.gestureSupported = true;
            host.zoomAnimationDurationMs = 160;

            controller.zoomToScale(1.5, 200, 100);
            wait(180);
            controller.zoomToScale(1.0, 300, 200);
            wait(180);

            compare(controller.gestureImageGeometry, Qt.rect(100, 100, 400, 200));
            compare(nativeOps.setGeometryCount, 0);
            compare(controller.gestureActive, true);
        }

        function test_cancelDuringGestureRestoresExactBoundsAndInput() {
            gestureMock.readyForHandoff = true;
            nativeOps.gestureSupported = true;
            host.zoomAnimationDurationMs = 160;

            controller.zoomToScale(1.5, 200, 100);
            compare(controller.gestureActive, true);
            wait(55);

            controller.cancelAnimation();

            compare(controller.gestureActive, false);
            compare(controller.gesturePreparing, false);
            compare(nativeOps.swapCount, 2);
            compare(nativeOps.inputRectangle, Qt.rect(0, 0, 0, 0));
            compare(nativeOps.nativeGeometry,
                    controller.exactGeometryForScale(controller.scale));
            compare(controller.geometryAnchorActive, false);
        }

        function test_firstFullscreenExitCentersOnTheCurrentMonitor() {
            controller.reset();
            controller.restoreGeometry = Qt.rect(2650, 820, 460, 220);
            controller.restoreGeometryValid = true;
            controller.restore();

            compare(nativeOps.nativeGeometry, Qt.rect(350, 325, 300, 150));
            compare(controller.restoreGeometry, Qt.rect(350, 325, 300, 150));
        }

        function test_hiddenFullscreenWindowTakesItsFloatingSizeBeforeItAppears() {
            controller.reset();
            nativeOps.nativeGeometry = Qt.rect(0, 0, 1360, 860);
            host.fullScreenMode = true;
            controller.prepareFloatingSize();
            const prepared = nativeOps.nativeGeometry;
            compare(prepared, Qt.rect(350, 325, 300, 150));
            compare(controller.geometryAnchorActive, false);
            compare(controller.stateValid, false);

            host.fullScreenMode = false;
            controller.restore();
            compare(nativeOps.nativeGeometry, prepared);

            host.fullScreenMode = true;
            host.imageReady = false;
            nativeOps.nativeGeometry = Qt.rect(0, 0, 1360, 860);
            controller.prepareFloatingSize();
            compare(nativeOps.nativeGeometry, Qt.rect(0, 0, 1360, 860));
        }

        function test_lateWindowedConfigureRetainsImageSizedBounds_data() {
            return [{tag: "during-capture-suppression", delay: 40},
                    {tag: "after-capture-suppression", delay: 290}];
        }

        function test_lateWindowedConfigureRetainsImageSizedBounds(data) {
            controller.reset();
            controller.restore();
            const initial = nativeOps.nativeGeometry;
            const expected = Qt.rect(initial.x, initial.y, initial.width, initial.height);
            const scale = controller.scale;
            wait(data.delay);
            // A Wayland compositor can acknowledge the old fullscreen extent
            // after the viewer has already requested its floating image bounds.
            nativeOps.nativeGeometry = Qt.rect(expected.x, expected.y, 1000, 800);
            host.width = 1000;
            host.height = 800;
            controller.captureGeometry();
            tryCompare(host, "width", expected.width);
            tryCompare(host, "height", expected.height);
            compare(nativeOps.nativeGeometry, expected);
            compare(controller.restoreGeometry, expected);
            compare(controller.scale, scale);
        }

        function test_refusedRestoreHasABoundedRetryCount() {
            controller.reset();
            controller.restore();
            wait(30);
            nativeOps.nativeGeometry = Qt.rect(0, 0, 1000, 800);
            host.width = 1000;
            host.height = 800;
            nativeOps.rejectGeometry = true;
            const before = nativeOps.setGeometryCount;
            controller.captureGeometry();
            wait(150);
            const after = nativeOps.setGeometryCount;
            verify(after > before);
            verify(after - before <= 4);
            wait(100);
            compare(nativeOps.setGeometryCount, after);
        }

        function test_laterNativeResizeCanBeCaptured() {
            controller.reset();
            controller.restore();
            tryCompare(controller, "restoreGeometryRetries", 0, 1500);
            const resized = Qt.rect(50, 60, 600, 300);
            nativeOps.nativeGeometry = resized;
            host.width = resized.width;
            host.height = resized.height;
            const before = nativeOps.setGeometryCount;
            controller.captureGeometry();
            wait(50);
            compare(controller.restoreGeometry, resized);
            compare(nativeOps.nativeGeometry, resized);
            compare(nativeOps.setGeometryCount, before);
        }

        function test_idleImageWindowCanSitAtStaggeredMonitorTopEdge() {
            nativeOps.screenGeometry = Qt.rect(1920, 392, 1920, 1080);
            nativeOps.nativeGeometry = Qt.rect(2500, 392, 400, 200);
            host.x = 2500;
            host.y = 392;
            controller.restoreGeometry = nativeOps.nativeGeometry;
            controller.restoreGeometryValid = true;

            controller.restore();

            compare(nativeOps.nativeGeometry, Qt.rect(2500, 392, 400, 200));
            compare(controller.imageY(), 0);
            compare(controller.maximumScale(), 3.84);
        }

        function test_waylandSystemMoveLeavesNothingToFollow() {
            nativeOps.systemMoveSupported = true;
            nativeOps.nativeWayland = true;
            // Qt 6.4 goes on reporting the button after the compositor takes it.
            nativeOps.leftButtonPressed = true;

            verify(moveController.begin());
            compare(moveController.active, false);
            // The next drag must not be refused as a second, simultaneous one.
            verify(moveController.begin());
            compare(nativeOps.startSystemMoveCount, 2);
        }

        function test_systemMoveRetainsAnExactImageSizedWindow() {
            nativeOps.systemMoveSupported = true;
            nativeOps.leftButtonPressed = true;
            nativeOps.cursorPosition = Qt.point(300, 200);

            verify(moveController.begin());
            compare(moveController.nativeMoveActive, true);
            compare(nativeOps.nativeGeometry, Qt.rect(100, 100, 400, 200));
            compare(nativeOps.startSystemMoveCount, 1);

            // Simulate the compositor moving the exact native window.
            nativeOps.nativeGeometry = Qt.rect(80, 60, 400, 200);
            host.x = 80;
            host.y = 60;
            verify(moveController.update());
            compare(nativeOps.setPositionCount, 0);
            fuzzyCompare(controller.imageX(), 0, 0.000001);
            fuzzyCompare(controller.imageY(), 0, 0.000001);

            nativeOps.leftButtonPressed = false;
            moveController.finish();
            compare(moveController.active, false);
            compare(moveController.nativeMoveActive, false);
            compare(controller.restoreGeometry, Qt.rect(80, 60, 400, 200));
        }

        function test_pointerZoomIsConstrainedToTheSelectedMonitor() {
            nativeOps.screenGeometry = Qt.rect(1920, 392, 1920, 1080);
            nativeOps.nativeGeometry = Qt.rect(3500, 1200, 400, 200);
            host.x = 3500;
            host.y = 1200;
            nativeOps.cursorPosition = Qt.point(3800, 1350);

            controller.zoomToScale(2.0, 300, 150);

            compare(nativeOps.nativeGeometry, Qt.rect(3040, 1050, 800, 400));
            compare(controller.restoreGeometry, nativeOps.nativeGeometry);
        }

        function test_resetClearsTransientZoomState() {
            controller.geometryAnchorActive = true;
            controller.suppressGeometryCapture = true;
            controller.reset();
            compare(controller.stateValid, false);
            compare(controller.scale, 1.0);
            compare(controller.targetScale, 1.0);
            compare(controller.geometryAnchorActive, false);
            fuzzyCompare(controller.imageX(), 0, 0.000001);
            fuzzyCompare(controller.imageY(), 0, 0.000001);
            compare(controller.suppressGeometryCapture, false);
        }
    }
}
