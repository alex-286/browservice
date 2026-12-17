// Touch screens send no mouse events for a swipe, so the only way to scroll was dragging the
// page's narrow scroll bar. A swipe with one finger on the view now scrolls the part of the page
// under the finger, as mouse wheel events of the distance the finger moved (one pixel of the
// view per pixel); taps stay clicks, which the browser makes into mouse events itself. Swipes
// with two fingers, on the bar below the view, or while the user has zoomed in on this page are
// left to the browser.
var touchActive = false;
var touchScrolling = false;
var touchStartX = 0;
var touchStartY = 0;
var touchLastY = 0;
var touchSlop = 8;

function registerTouchScroll() {
    // passive: false allows preventDefault (browsers without options take it as useCapture)
    var options = {passive: false};
    document.addEventListener("touchstart", function(event) {
        var touches = event.touches;
        touchScrolling = false;
        // While the user has zoomed in on this page, a swipe moves the zoomed view as before
        var zoomedIn =
            window.visualViewport &&
            window.visualViewport.width < document.documentElement.clientWidth - 2;
        touchActive =
            touches.length == 1 && event.target && event.target.tagName == "IMG" && !zoomedIn;
        if(touchActive) {
            touchStartX = touches[0].clientX | 0;
            touchStartY = touches[0].clientY | 0;
            touchLastY = touchStartY;
        }
    }, options);
    document.addEventListener("touchmove", function(event) {
        var touches = event.touches;
        if(!touchActive || touches.length != 1) {
            touchActive = false;
            return;
        }
        var x = touches[0].clientX | 0;
        var y = touches[0].clientY | 0;
        if(
            !touchScrolling &&
            Math.abs(x - touchStartX) < touchSlop &&
            Math.abs(y - touchStartY) < touchSlop
        ) {
            return;
        }
        touchScrolling = true;
        event.preventDefault();
        var delta = y - touchLastY;
        touchLastY = y;
        while(delta != 0) {
            var step = Math.max(-maxWheelDelta, Math.min(maxWheelDelta, delta));
            putEvent("MWH_" + touchStartX + "_" + touchStartY + "_" + step);
            delta -= step;
        }
    }, options);
    var end = function(event) {
        if(touchScrolling) event.preventDefault();
        touchActive = false;
        touchScrolling = false;
    };
    document.addEventListener("touchend", end, options);
    document.addEventListener("touchcancel", end, options);
}
