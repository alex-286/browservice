// Address bar for browsers that cannot type into the control bar or the page
var addressBarInput = null;
var pendingGotoHref = null;
var gotoLinkElem = null;

// The text in the field; if it is empty, the field gets the focus instead
function takeFieldText() {
    var text = addressBarInput.value;
    if(text.replace(/^\s+|\s+$/g, "") == "") {
        addressBarInput.focus();
        return null;
    }
    return text;
}

function goToAddress() {
    var uri = takeFieldText();
    if(uri == null) return;
    uri = uri.replace(/^\s+|\s+$/g, "");
    if(uri.indexOf("://") == -1) {
        uri = "http://" + uri;
    }
    // The server decodes everything after goto-encoded/ and passes it to the browser, so that '#'
    // and existing escapes such as %20 arrive unchanged.
    // Navigate a moment later, outside the click handler, so that the link's own href="#"
    // cannot cancel it.
    pendingGotoHref = "%-pathPrefix-%/goto-encoded/" + encodeURIComponent(uri);
    setTimeout("window.location.href = pendingGotoHref", 100);
    // Show that something happens; if the page does not change, the link comes back
    gotoLinkElem.innerHTML = "Opening address...";
    setTimeout("gotoLinkElem.innerHTML = \"Go to address\"", 10000);
}

// Text typed with the "Type text" button goes to the page as key presses, 10 per 200 ms,
// because all queued events travel in the URL of one image request.
var pendingTypeKeys = new Array();
var typeTimer = null;

function sendNonCharKey(key) {
    putEvent("KDN_" + encodeKey(key));
    putEvent("KUP_" + encodeKey(key));
}

function typeNextChunk() {
    typeTimer = null;
    for(var n = 0; n < 10 && pendingTypeKeys.length > 0; ++n) {
        var c = pendingTypeKeys.shift();
        if(c == 32) {
            sendNonCharKey(32);
        } else if(c > 32) {
            putEvent("KPR_" + encodeKey(c));
        }
    }
    if(pendingTypeKeys.length > 0) {
        typeTimer = setTimeout("typeNextChunk()", 200);
    }
}

function typeFieldText() {
    var text = takeFieldText();
    if(text == null) return;
    addressBarInput.value = "";
    for(var i = 0; i < text.length; ++i) {
        var c = text.charCodeAt(i);
        // Characters outside the BMP come as two UTF-16 halves; the server wants code points
        if(c >= 0xD800 && c <= 0xDBFF && i + 1 < text.length) {
            var d = text.charCodeAt(i + 1);
            if(d >= 0xDC00 && d <= 0xDFFF) {
                c = 0x10000 + ((c - 0xD800) << 10) + (d - 0xDC00);
                ++i;
            }
        }
        pendingTypeKeys[pendingTypeKeys.length] = c;
    }
    if(typeTimer == null) typeNextChunk();
}

function setupAddressBar() {
    addressBarElem = document.getElementById("addressBar");
    addressBarElem.style.display = "block";
    addressBarElem.style.height = addressBarHeight + "px";
    addressBarElem.style.lineHeight = addressBarHeight + "px";
    addressBarElem.style.fontSize = addressBarFontSize + "px";
    // Keep clicks on the bar away from the document handlers that send them to the server
    var stop = function(event) {
        if(!event) event = window.event;
        event.cancelBubble = true;
        if(event.stopPropagation) event.stopPropagation();
        return true;
    };
    addressBarElem.onmousedown = stop;
    addressBarElem.onmouseup = stop;
    addressBarElem.ondblclick = stop;
    addressBarElem.onmousemove = stop;
    // Keys typed into the field stay in the field
    addressBarElem.onkeydown = stop;
    addressBarElem.onkeypress = stop;
    addressBarElem.onkeyup = stop;
    addressBarInput = document.getElementById("addressBarInput");
    addressBarInput.style.fontSize = (addressBarFontSize - 2) + "px";
    addressBarInput.style.height = (addressBarHeight - 6) + "px";
    // The on-screen keyboard may take the focus from the page; the page keeps it, so that the text
    // field in the web page that should get the text stays focused
    addressBarInput.onfocus = function() { suppressFocusOut = true; };
    addressBarInput.onblur = function() { setTimeout("suppressFocusOut = false", 1000); };
    var links = addressBarElem.getElementsByTagName("a");
    gotoLinkElem = links[0];
    links[0].onclick = function() { goToAddress(); return false; };
    links[1].onclick = function() { typeFieldText(); return false; };
    links[2].onclick = function() { sendNonCharKey(13); return false; };
    links[3].onclick = function() { sendNonCharKey(8); return false; };
}
