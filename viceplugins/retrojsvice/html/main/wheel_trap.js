// See useWheelTrap
var wheelTrapElem = null;
var wheelTrapMiddle = 9000;
var wheelTrapStartTries = 0;
var wheelTrapLastTop = 0;
var wheelTrapPending = 0;
var wheelTrapSendTimeout = null;
var wheelTrapResetTimeout = null;

function setupWheelTrap() {
    wheelTrapElem = document.getElementById("wheelTrap");
    sizeWheelTrap();
    wheelTrapElem.style.display = "block";
    window.onresize = function() {
        sizeWheelTrap();
        newEventNotify();
    };
    // The layer can scroll once the browser has laid it out
    setTimeout("startWheelTrap()", 100);
}

function sizeWheelTrap() {
    var width = document.body.clientWidth | 0;
    var height = document.body.clientHeight | 0;
    wheelTrapElem.style.width = (width + 100) + "px";
    wheelTrapElem.style.height = (height + 100) + "px";
}

function startWheelTrap() {
    wheelTrapElem.scrollTop = wheelTrapMiddle;
    wheelTrapLastTop = wheelTrapElem.scrollTop | 0;
    if(wheelTrapLastTop != wheelTrapMiddle && ++wheelTrapStartTries < 20) {
        setTimeout("startWheelTrap()", 100);
        return;
    }
    wheelTrapElem.onscroll = wheelTrapScrolled;
}

function wheelTrapScrolled() {
    var top = wheelTrapElem.scrollTop | 0;
    var delta = top - wheelTrapLastTop;
    wheelTrapLastTop = top;
    if(delta == 0) return;
    // Smooth scrolling moves the layer in many small steps; they go to the server together
    wheelTrapPending += delta;
    if(wheelTrapSendTimeout == null) {
        wheelTrapSendTimeout = setTimeout("sendWheelTrapScroll()", 50);
    }
    if(wheelTrapResetTimeout != null) clearTimeout(wheelTrapResetTimeout);
    wheelTrapResetTimeout = setTimeout("resetWheelTrap()", 300);
}

// Internet Explorer 5.5 scrolls the layer 150 pixels for a notch of the wheel; the wheel events
// of other browsers carry 120 for a notch.
function sendWheelTrapScroll() {
    wheelTrapSendTimeout = null;
    var wheel = Math.round(-wheelTrapPending * 4 / 5);
    wheelTrapPending += wheel * 5 / 4;
    while(wheel != 0) {
        var step = Math.max(-maxWheelDelta, Math.min(maxWheelDelta, wheel));
        putEvent("MWH_" + mouseX + "_" + mouseY + "_" + step);
        wheel -= step;
    }
}

// Internet Explorer selects its whole page on Ctrl+A even though the key press is cancelled, and
// paints the selected layer over the view in the selection color until the next click. The
// server selects the text in the page itself, so the browser's own selection is dropped.
function clearWheelTrapSelection() {
    if(document.selection && document.selection.empty) {
        document.selection.empty();
    }
}

function resetWheelTrap() {
    wheelTrapResetTimeout = null;
    // Scrolling back to the middle is no movement of the wheel
    wheelTrapLastTop = wheelTrapMiddle;
    wheelTrapElem.scrollTop = wheelTrapMiddle;
    wheelTrapLastTop = wheelTrapElem.scrollTop | 0;
}
