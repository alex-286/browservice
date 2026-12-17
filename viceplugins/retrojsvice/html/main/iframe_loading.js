// Iframe loading system
var nextAllowedIframeLoadTime = new Date().getTime();
var nextIframeLoadIdx = 1;
var schedIframeLoadIdx = null;
var iframeLoadTimeout = null;
var iframeElemIdx = 0;

function iframeLoadHandler(iframeLoadIdx) {
    if(shutdown || iframeLoadIdx != schedIframeLoadIdx) return;

    schedIframeLoadIdx = null;

    nextAllowedIframeLoadTime = new Date().getTime() + minIframeLoadInterval;

    ++iframeElemIdx;
    if(iframeElemIdx >= document.forms.length - 1) {
        iframeElemIdx = 0;
    }

    var rand = (1e9 * Math.random()) | 0;
    document.forms[iframeElemIdx].innerHTML =
        "<iframe src=\"%-pathPrefix-%/iframe/%-mainIdx-%/" + rand + "/\"></iframe>";
}

function loadIframe() {
    if(shutdown || schedIframeLoadIdx != null) return;

    schedIframeLoadIdx = nextIframeLoadIdx++;
    iframeLoadTimeout = setTimeout(
        "iframeLoadHandler(" + schedIframeLoadIdx + ")",
        Math.max(nextAllowedIframeLoadTime - new Date().getTime(), 0)
    );
}

function cancelIframeLoad() {
    if(shutdown || schedIframeLoadIdx == null) return;

    schedIframeLoadIdx = null;
    clearTimeout(iframeLoadTimeout);
}
