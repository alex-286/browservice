// Browser quirks
var useOnDOMMouseScroll = false;
var useOnMouseWheel = false;
var fixMousePosition = false;
var leftMouseButtonIs1 = false;
var bodyOverflowHiddenNotSupported = false;
var useBackspaceCaptureHack = false;
// Browsers that do not send key events to the page cannot type into the control bar or the web
// page. They get a bar below the view with a text field (their own on-screen keyboard fills it),
// buttons that go to the address in the field or type its text into the page, and buttons for
// Enter and Backspace. (prompt() is no way out: on the PS3 it always returns an empty string.)
var useAddressBar = false;
var addressBarHeight = 28;
var addressBarFontSize = 18;
var addressBarElem = null;
var suppressFocusOut = false;
// Internet Explorer 5.5 and older have no wheel event, but the wheel scrolls an element under the
// mouse that can scroll. Such a browser gets an invisible layer in front of the view (the wheel
// trap) that can scroll a long way in both directions and is larger than the window, so that its
// scroll bars lie outside of it. The distance the browser scrolls it becomes wheel events, and
// the layer scrolls back to the middle once the wheel has stopped.
var useWheelTrap = false;

// Whether the browser has the event "name". Opera 10 shows document.onmousewheel only after a
// handler is set there, but an element with an onmousewheel attribute gets the handler as a
// function, which browsers without the event leave as it is.
function eventSupported(name) {
    if(typeof document["on" + name] != "undefined") return true;
    if(!document.createElement) return false;
    var elem = document.createElement("div");
    if(!elem || !elem.setAttribute) return false;
    elem.setAttribute("on" + name, "return;");
    return typeof elem["on" + name] == "function";
}

function detectBrowserQuirks() {
    var ua = window.navigator.userAgent.toLowerCase();
    if(ua.indexOf("chrome") != -1 || ua.indexOf("chromium") != -1) {
        useOnMouseWheel = true;
    }
    if(ua.indexOf("firefox") != -1) {
        useOnDOMMouseScroll = true;
    }
    // Other browsers get the standard wheel event, unless they only have the older mousewheel
    // event: the PS3 browser, whose right analog stick sends mousewheel, and Opera 10. (Internet
    // Explorer has its own rule below; Internet Explorer 4 cannot create a div from a script.)
    if(
        ua.indexOf("msie ") == -1 &&
        !useOnDOMMouseScroll &&
        !eventSupported("wheel") &&
        eventSupported("mousewheel")
    ) {
        useOnMouseWheel = true;
    }
    // Odyssey Web Browser (AmigaOS) has the same overflow problem as Classilla
    if(ua.indexOf("classilla") != -1 || ua.indexOf("odyssey web browser") != -1) {
        bodyOverflowHiddenNotSupported = true;
    }
    // PS3 browser (NetFront): typing into the address field does not work
    if(ua.indexOf("playstation 3") != -1) {
        useAddressBar = true;
    }
    // Phones and tablets open their on-screen keyboard only for a visible text field, never
    // for the image of the page. Larger bar for fingers.
    // (Not "tablet": Windows Tablet PC editions put it in the IE user agent.)
    var touchTokens = new Array(
        "android", "iphone", "ipad", "ipod", "windows phone", "iemobile", "blackberry",
        "bb10", "kindle", "silk", "webos", "mobile"
    );
    var touchDevice = false;
    for(var i = 0; i < touchTokens.length; ++i) {
        if(ua.indexOf(touchTokens[i]) != -1) touchDevice = true;
    }
    // iPadOS 13 and later report themselves as a Mac
    if(
        ua.indexOf("macintosh") != -1 &&
        (window.navigator.maxTouchPoints | 0) > 1
    ) {
        touchDevice = true;
    }
    if(touchDevice) {
        useAddressBar = true;
        addressBarHeight = 40;
        addressBarFontSize = 26;
    }
    var msie = ua.indexOf("msie ");
    if(msie > 0) {
        var ver = parseInt(ua.substring(msie + 5, ua.indexOf(".", msie)), 10);
        var win16Bit =
            ua.indexOf("windows 3.1") != -1 ||
            ua.indexOf("win16") != -1 ||
            ua.indexOf("windows 16-bit") != -1;
        if(ver <= 8) {
            fixMousePosition = true;
            leftMouseButtonIs1 = true;
        }
        if(ver <= 4 || (ver == 5 && win16Bit)) {
            bodyOverflowHiddenNotSupported = true;
            useBackspaceCaptureHack = true;
        }
        // (Internet Explorer shows handlers that are not set as null, those it lacks as undefined.)
        // Internet Explorer 4 and the 16-bit 5 get no wheel trap, because they cannot hide the
        // scroll bars of the page, which the layer larger than the window would bring; neither does
        // a browser with the bar below the view, which the layer would cover.
        if(typeof document.onmousewheel != "undefined") {
            useOnMouseWheel = true;
        } else if(!bodyOverflowHiddenNotSupported && !useAddressBar) {
            useWheelTrap = true;
        }
    }
}
