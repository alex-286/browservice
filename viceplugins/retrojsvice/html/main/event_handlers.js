function registerEventHandlers() {
    for(var i = 0; i < imgElemCount; ++i) {
        imgElems[i].onload = new Function("imgLoadHandler(" + i + ");");
        imgElems[i].onerror = new Function("imgErrorHandler(" + i + ");");
    }

    window.onresize = newEventNotify;

    document.onmousedown = function(event) {
        if(!event) event = window.event;
        updateMousePos(event);
        var button = event.button | 0;
        if(button >= 0 && button <= 2) {
            if(leftMouseButtonIs1 && button == 1) {
                button = 0;
            }
            sanitizeModifiers(event, function() {
                putEvent("MDN_" + mouseX + "_" + mouseY + "_" + button);
            });
        }
        window.focus();
        preventDefault(event);
    };

    document.onmouseup = function(event) {
        if(!event) event = window.event;
        updateMousePos(event);
        var button = event.button | 0;
        if(button >= 0 && button <= 2) {
            if(leftMouseButtonIs1 && button == 1) {
                button = 0;
            }
            putEvent("MUP_" + mouseX + "_" + mouseY + "_" + button);
        }
        preventDefault(event);
    };

    document.ondblclick = function(event) {
        if(!event) event = window.event;
        updateMousePos(event);
        putEvent("MDBL_" + mouseX + "_" + mouseY);
        preventDefault(event);
    };

    document.onmousemove = function(event) {
        if(!event) event = window.event;
        updateMousePos(event);
        if(!mouseMoved) {
            mouseMoved = true;
            newEventNotify();
        }
    };

    if(useOnDOMMouseScroll) {
        document.addEventListener(
            "DOMMouseScroll",
            function(event) {
                var delta = -120 * (event.detail | 0);
                putEvent("MWH_" + mouseX + "_" + mouseY + "_" + delta);
                event.preventDefault();
            },
            false
        );
    } else if(useWheelTrap) {
        setupWheelTrap();
    } else if(useOnMouseWheel) {
        document.onmousewheel = function(event) {
            if(!event) event = window.event;
            putEvent("MWH_" + mouseX + "_" + mouseY + "_" + (event.wheelDelta | 0));
        };
    } else {
        document.onwheel = function(event) {
            var delta = 0;
            if(event.deltaY > 0) delta = -120;
            if(event.deltaY < 0) delta = 120;
            putEvent("MWH_" + mouseX + "_" + mouseY + "_" + delta);
        };
    }

    // (typeof instead of the "in" operator, which Internet Explorer 4 cannot parse)
    if(document.addEventListener && typeof window.ontouchstart != "undefined") {
        registerTouchScroll();
    }

    document.body.onmouseleave = function() {
        putEvent("MOUT_" + mouseX + "_" + mouseY);
    };

    if(useBackspaceCaptureHack) {
        hackForm = document.forms[document.forms.length - 1];
        hackInput = hackForm.elements[0];

        hackForm.onsubmit = function() {
            if(!event) event = window.event;
            preventDefault(event);
        };

        window.onfocus = function() {
            setTimeout("hackInput.focus()", 0);
        };
    } else {
        document.forms[document.forms.length - 1].innerHTML = "";
        window.onblur = function() {
            // The on-screen keyboard of the bar's text field takes the focus too; the page keeps it
            if(suppressFocusOut) return;
            // A click on the wheel trap makes it the active element, which Internet Explorer reports
            // as the window losing the focus. The page gives the focus back to the body, where a real
            // loss of the focus is reported again.
            var active = document.activeElement;
            if(wheelTrapElem != null && active != null && wheelTrapElem.contains(active)) {
                setTimeout("document.body.focus()", 0);
                return;
            }
            putEvent("FOUT");
        };
    }

    document.ondragstart = function() {
        return false;
    };

    document.oncontextmenu = function(event) {
        if(!event) event = window.event;
        preventDefault(event);
    };

    document.onkeypress = function(event) {
        if(!event) {
            event = window.event;
            var key = event.keyCode | 0;
        } else {
            var key = event.which | 0;
        }
        if(
            key > 32 &&
            !(controlDown && ((key >= 65 && key <= 90) || (key >= 97 && key <= 122)))
        ) {
            sanitizeModifiers(event, function() {
                putEvent("KPR_" + encodeKey(key));
            });
        }
        preventDefault(event);
    };

    document.onkeydown = function(event) {
        if(!event) {
            event = window.event;
            var key = event.keyCode | 0;
        } else {
            var key = event.which | 0;
        }
        if(controlDown && key >= 65 && key <= 90) {
            putEvent("KPR_" + encodeKey(key + 32));
            preventDefault(event);
            if(key == 65 && wheelTrapElem != null) {
                setTimeout("clearWheelTrapSelection()", 0);
            }
        } else if(nonCharKeys[key]) {
            if(key == 16) shiftDown = true;
            if(key == 17) controlDown = true;
            if(key == 18) altDown = true;

            sanitizeModifiers(event, function() {
                putEvent("KDN_" + encodeKey(key));
            });

            preventDefault(event);
        }
    };

    document.onkeyup = function(event) {
        if(!event) {
            event = window.event;
            var key = event.keyCode | 0;
        } else {
            var key = event.which | 0;
        }
        if(nonCharKeys[key]) {
            if(key == 16) shiftDown = false;
            if(key == 17 || key == 18) {
                controlDown = false;
                altDown = false;
                putEvent("KUP_" + encodeKey(17));
                putEvent("KUP_" + encodeKey(18));
            } else {
                putEvent("KUP_" + encodeKey(key));
            }
            preventDefault(event);
        }
    };

    window.onbeforeunload = function(event) {
        if(shutdown) return;

        shutdown = true;

        imgElems[0].src = "%-pathPrefix-%/close/%-mainIdx-%/";
        imgElems[1].src = "%-pathPrefix-%/close/%-mainIdx-%/";

        var start = new Date().getTime();
        while(new Date().getTime() - start < 50) {}
    };
}
