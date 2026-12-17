// Image loading loop
//
// The next image loads in an element behind the others (loadElemIdx). Each request tells the
// server which request's image the page shows (shownImgReqIdx). The server answers with one of:
// - a full image, which comes to the front and hides all patches;
// - a patch, only the part that changed, which stays in front of the full image at its position
//   as one more layer (older patches that it covers are dropped);
// - a tiny "unchanged" image of at most 3x5 pixels, which stays behind; the next image loads in
//   the same element again.
// Every image response sets the cookie bsvimg=<request index>_<F|P|U>_<x>_<y>. The page asks for
// patches only once it has read such a cookie for its own request in onload and has an element
// free for the next layer; until an image of real size has been seen in onload, it reports 0 as
// the shown image and gets full images only (the old behavior). The image sizes carry the cursor
// and iframe signals in all three kinds.
var imgElemCount = 10;
var imgElems = new Array();
var imgElemClass = new Array();
for(var i = 0; i < imgElemCount; ++i) {
    imgElemClass[i] = null;
}
var frontElemIdx = 0;
var loadElemIdx = 1;
var patchElemIdxs = new Array();
// Position and size of the patch in each element of patchElemIdxs
var patchX = new Array();
var patchY = new Array();
var patchWidth = new Array();
var patchHeight = new Array();
var freeElemIdxs = new Array();
for(var i = 2; i < imgElemCount; ++i) {
    freeElemIdxs[freeElemIdxs.length] = i;
}
var imgCookieSeen = false;
var loadPatchOk = false;
var loadImgReqWidth = 0;
var loadImgReqHeight = 0;
var cursorClassName = null;
var postImgLoadElemIdx = 1;
var postImgLoadWidth = 0;
var postImgLoadHeight = 0;
var loadImgReqIdx = 0;
var shownImgReqIdx = 0;
var imgSizeKnownInOnload = false;

var currentImgLoadIdx = 0;
var imgReqIdx = 0;
var imgLoadEventIncrement;
var firstImgReqSent;
var imgLoadAttempts;
var currentImgReloadIdx;
var allowNewEventNotify;
var postImgLoadHandlerSchedIdx = null;
var imgReloadTimeout = null;

function scheduleImgReload(imgLoadIdx, delay) {
    if(shutdown || imgLoadIdx != currentImgLoadIdx) return;

    if(imgReloadTimeout) {
        clearTimeout(imgReloadTimeout);
        imgReloadTimeout = null;
    }

    var imgReloadIdx = ++currentImgReloadIdx;
    setTimeout(
        "imgReloadTimeoutComplete(" + imgLoadIdx + ", " + imgReloadIdx + ")",
        delay
    );
}

function newEventNotify() {
    if(shutdown || currentImgLoadIdx == 0 || !allowNewEventNotify) return;
    allowNewEventNotify = false;

    imgLoadAttempts = Math.max(imgLoadAttempts - 1, 0);

    scheduleImgReload(currentImgLoadIdx, eventDelay);
}

function sendImgReq(imgLoadIdx) {
    if(shutdown || imgLoadIdx != currentImgLoadIdx) return;

    if(imgLoadAttempts > imgLoadMaxRetries) {
        document.title = "%-programName-%: Connection lost";
        window.status = "%-programName-%: Connection lost";
        shutdown = true;
        return;
    }
    ++imgLoadAttempts;

    if(mouseMoved) {
        eventQueue[eventQueue.length] = "MMO_" + mouseX + "_" + mouseY;
        mouseMoved = false;
    }

    var width = document.body.clientWidth | 0;
    var height = document.body.clientHeight | 0;
    if(width == 0 || height == 0) {
        width = window.innerWidth | 0;
        height = window.innerHeight | 0;
    }
    if(bodyOverflowHiddenNotSupported) {
        width -= 1;
        height -= 2;
    }
    if(useAddressBar) {
        height -= addressBarHeight;
        addressBarElem.style.top = Math.max(height, 0) + "px";
        addressBarElem.style.width = Math.max(width, 1) + "px";
    }
    width = Math.max(width, 1);
    height = Math.max(height, 1);

    var immediate = ((firstImgReqSent || imgReqIdx == 0) ? 1 : 0);
    firstImgReqSent = true;

    loadImgReqIdx = ++imgReqIdx;
    loadPatchOk = imgSizeKnownInOnload && imgCookieSeen && freeElemIdxs.length > 0;
    loadImgReqWidth = width;
    loadImgReqHeight = height;
    var imgPath =
        "%-pathPrefix-%/image/" +
        "%-mainIdx-%/" +
        loadImgReqIdx + "/" +
        (imgSizeKnownInOnload ? shownImgReqIdx : 0) + "/" +
        (loadPatchOk ? 1 : 0) + "/" +
        immediate + "/" +
        width + "/" +
        height + "/" +
        eventQueueStartIdx + "/";
    for(var i = 0; i < eventQueue.length; ++i) {
        imgPath += eventQueue[i] + "/";
    }
    imgElems[loadElemIdx].src = imgPath;

    scheduleImgReload(imgLoadIdx, imgLoadRetryInterval);
}

function imgReloadTimeoutComplete(imgLoadIdx, imgReloadIdx) {
    if(
        shutdown ||
        imgLoadIdx != currentImgLoadIdx ||
        imgReloadIdx != currentImgReloadIdx
    ) return;

    imgReloadTimeout = null;
    sendImgReq(imgLoadIdx);
}

function startImgLoad() {
    if(shutdown) return;

    var imgLoadIdx = ++currentImgLoadIdx;

    imgLoadEventIncrement = eventQueue.length;
    firstImgReqSent = false;
    imgLoadAttempts = 0;
    currentImgReloadIdx = 0;
    allowNewEventNotify = true;

    sendImgReq(imgLoadIdx);
}

function setElemCursor(imgElemIdx) {
    if(cursorClassName != null && cursorClassName != imgElemClass[imgElemIdx]) {
        imgElemClass[imgElemIdx] = cursorClassName;
        imgElems[imgElemIdx].className = cursorClassName;
    }
}

// Sets the cursor given by the height of the loaded image on the visible image elements.
function updateCursor(imgHeight) {
    if(shutdown) return;

    var cursor = imgHeight % 3;
    if(cursor == 0) {
        cursorClassName = "handCursor";
    } else if(cursor == 1) {
        cursorClassName = "normalCursor";
    } else {
        cursorClassName = "textCursor";
    }

    setElemCursor(frontElemIdx);
    for(var i = 0; i < patchElemIdxs.length; ++i) {
        setElemCursor(patchElemIdxs[i]);
    }
    // The wheel trap lies in front of the view
    if(wheelTrapElem != null && wheelTrapElem.className != cursorClassName) {
        wheelTrapElem.className = cursorClassName;
    }
}

// Returns the fields of the bsvimg cookie (request index, kind, x, y) or null.
function readImgCookie() {
    var cookies = document.cookie;
    if(!cookies) return null;
    cookies = "; " + cookies;
    var start = cookies.indexOf("; bsvimg=");
    if(start == -1) return null;
    start += 9;
    var end = cookies.indexOf(";", start);
    if(end == -1) end = cookies.length;
    var fields = cookies.substring(start, end).split("_");
    if(fields.length != 4) return null;
    return fields;
}

function takeFreeElem() {
    var idx = freeElemIdxs[freeElemIdxs.length - 1];
    freeElemIdxs.length = freeElemIdxs.length - 1;
    return idx;
}

function freeElem(imgElemIdx) {
    var style = imgElems[imgElemIdx].style;
    style.zIndex = 2;
    style.left = "0px";
    style.top = "0px";
    freeElemIdxs[freeElemIdxs.length] = imgElemIdx;
}

function postImgLoadHandler(imgLoadIdx) {
    if(shutdown || imgLoadIdx != postImgLoadHandlerSchedIdx) return;

    postImgLoadHandlerSchedIdx = null;

    // An image that is shown is read again; an unchanged or discarded image stayed in the loading
    // element, which may already be loading the next image, so its size from onload is used.
    var imgWidth = postImgLoadWidth;
    var imgHeight = postImgLoadHeight;
    if(postImgLoadElemIdx != loadElemIdx) {
        imgWidth = imgElems[postImgLoadElemIdx].width;
        imgHeight = imgElems[postImgLoadElemIdx].height;
    }

    if(imgLoadIdx >= 3) {
        if(imgWidth % 2 == 0) {
            loadIframe();
        } else {
            cancelIframeLoad();
        }
    }

    updateCursor(imgHeight);
}

var imgErrorCount = 0;
var imgErrorsAfterGap = false;
var lastImgLoadTime = new Date().getTime();

function imgErrorHandler(imgElemIdx) {
    if(shutdown || loadElemIdx != imgElemIdx) return;

    if(imgErrorCount == 0) {
        imgErrorsAfterGap = new Date().getTime() - lastImgLoadTime > imgErrorGapMs;
    }
    ++imgErrorCount;
    if(imgErrorsAfterGap && imgErrorCount >= imgErrorReloadCount) {
        shutdown = true;
        window.location.href = "%-pathPrefix-%/";
    }
}

function imgLoadHandler(imgElemIdx) {
    if(shutdown || loadElemIdx != imgElemIdx) return;

    imgErrorCount = 0;
    lastImgLoadTime = new Date().getTime();
    allowNewEventNotify = false;

    ++currentImgReloadIdx;
    if(imgReloadTimeout) {
        clearTimeout(imgReloadTimeout);
        imgReloadTimeout = null;
    }

    eventQueueStartIdx += imgLoadEventIncrement;
    var oldEventQueue = eventQueue;
    eventQueue = new Array();
    for(var i = imgLoadEventIncrement; i < oldEventQueue.length; ++i) {
        eventQueue[i - imgLoadEventIncrement] = oldEventQueue[i];
    }

    if(postImgLoadHandlerSchedIdx != null) {
        postImgLoadHandler(postImgLoadHandlerSchedIdx);
    }

    var imgWidth = imgElems[imgElemIdx].width;
    var imgHeight = imgElems[imgElemIdx].height;
    var unchanged =
        imgSizeKnownInOnload &&
        imgWidth >= 1 && imgWidth <= 3 &&
        imgHeight >= 1 && imgHeight <= 5;
    if(imgWidth > 3 && imgHeight > 5) {
        imgSizeKnownInOnload = true;
    }

    var cookie = readImgCookie();
    var cookieMatches = cookie != null && cookie[0] == String(loadImgReqIdx);
    if(cookieMatches) {
        imgCookieSeen = true;
    }

    var patch = false;
    var discard = false;
    if(!unchanged) {
        if(cookieMatches) {
            patch = cookie[1] == "P";
        } else if(loadPatchOk) {
            // The cookie was overwritten (by a late response to an abandoned request): this may
            // be a patch whose place is unknown. Only an image that covers the view is surely a
            // full image; otherwise the page keeps its image and asks for a full one.
            discard = imgWidth < loadImgReqWidth || imgHeight < loadImgReqHeight;
        }
    }

    if(discard) {
        imgCookieSeen = false;
    } else {
        shownImgReqIdx = loadImgReqIdx;
    }

    if(patch) {
        var x = cookie[2] | 0;
        var y = cookie[3] | 0;
        // A patch hides the older patches that it covers: their elements are free again, so that
        // a part that keeps changing (such as a video) does not use them all up, which would
        // make the page ask for a full image.
        var kept = new Array();
        for(var i = 0; i < patchElemIdxs.length; ++i) {
            var k = patchElemIdxs[i];
            if(
                x <= patchX[k] && y <= patchY[k] &&
                x + imgWidth >= patchX[k] + patchWidth[k] &&
                y + imgHeight >= patchY[k] + patchHeight[k]
            ) {
                freeElem(k);
            } else {
                if(kept.length != i) {
                    imgElems[k].style.zIndex = 4 + kept.length;
                }
                kept[kept.length] = k;
            }
        }
        patchElemIdxs = kept;
        patchX[imgElemIdx] = x;
        patchY[imgElemIdx] = y;
        patchWidth[imgElemIdx] = imgWidth;
        patchHeight[imgElemIdx] = imgHeight;
        var style = imgElems[imgElemIdx].style;
        style.left = x + "px";
        style.top = y + "px";
        style.zIndex = 4 + patchElemIdxs.length;
        patchElemIdxs[patchElemIdxs.length] = imgElemIdx;
        loadElemIdx = takeFreeElem();
    } else if(!unchanged && !discard) {
        freeElem(frontElemIdx);
        for(var i = 0; i < patchElemIdxs.length; ++i) {
            freeElem(patchElemIdxs[i]);
        }
        patchElemIdxs = new Array();
        frontElemIdx = imgElemIdx;
        imgElems[frontElemIdx].style.zIndex = 3;
        loadElemIdx = takeFreeElem();
    }

    if(!discard) {
        updateCursor(imgHeight);
    }

    postImgLoadHandlerSchedIdx = currentImgLoadIdx;
    postImgLoadElemIdx = imgElemIdx;
    postImgLoadWidth = imgWidth;
    postImgLoadHeight = imgHeight;
    setTimeout("postImgLoadHandler(" + currentImgLoadIdx + ")", 0);

    startImgLoad();
}
