// Event handling
var shiftDown = false;
var controlDown = false;
var altDown = false;

var nonCharKeyList = new Array(%-nonCharKeyList-%);
var nonCharKeys = {};
for(var i = 0; i < nonCharKeyList.length; ++i) {
    nonCharKeys[nonCharKeyList[i]] = true;
}

var hackForm;
var hackInput;

var snakeOilKeyCipherKey = new Array();
function pushSnakeOil(a) {
    for(var i = 0; i < a.length; ++i) {
        snakeOilKeyCipherKey[snakeOilKeyCipherKey.length] = a[i];
    }
}
%-snakeOilKeyCipherKeyWrites-%

function encodeKey(key) {
    var i = eventQueueStartIdx + eventQueue.length;
    return key ^ snakeOilKeyCipherKey[i % snakeOilKeyCipherKey.length];
}

function putEvent(event) {
    eventQueue[eventQueue.length] = event;
    newEventNotify();
}

function updateMousePos(event) {
    mouseX = event.clientX | 0;
    mouseY = event.clientY | 0;
    if(fixMousePosition) {
        mouseX -= 2;
        mouseY -= 2;
    }
}

function preventDefault(event) {
    if(event.preventDefault) {
        event.preventDefault();
    } else {
        event.returnValue = false;
    }
}

function sanitizeModifiers(event, func) {
    if(
        event.shiftKey === false &&
        event.ctrlKey === false &&
        event.altKey === false
    ) {
        if(shiftDown) putEvent("KUP_" + encodeKey(16));
        if(controlDown) putEvent("KUP_" + encodeKey(17));
        if(altDown) putEvent("KUP_" + encodeKey(18));
        shiftDown = false;
        controlDown = false;
        altDown = false;
    }

    var tmpShift = !shiftDown && event.shiftKey === true;
    var tmpControl = !controlDown && event.ctrlKey === true;
    if(tmpShift) putEvent("KDN_" + encodeKey(16));
    if(tmpControl) putEvent("KDN_" + encodeKey(17));

    func();

    if(tmpControl) putEvent("KUP_" + encodeKey(17));
    if(tmpShift) putEvent("KUP_" + encodeKey(16));
}
