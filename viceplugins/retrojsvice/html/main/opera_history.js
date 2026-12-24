// Opera (Presto) keeps pages in memory and shows them again on Back and Forward without asking
// the server. In "compatible" mode it at least runs their scripts again; a page that runs for the
// second time (its address has a # mark) loads itself again from the server, as other browsers
// do, so that Browservice sees every step through the history. Opera before 9.5 has no such mode.
// Opera 10 also drops the navigation forwarding pages (prev/, next/) from its history, so its Back
// button left Browservice. The main page therefore makes its own history entries in Opera, #r, #m
// and #n in its address, stays on #m and tells the server when Back or Forward moves it away.
// Without navigation forwarding (--vice-opt-navigation-forwarding=no), it leaves the history alone.
var operaReload = false;
var operaHistory = false;
if(%-navigationForwarding-% && window.opera && window.history.navigationMode) {
    window.history.navigationMode = "compatible";
    if(window.location.hash != "") {
        operaReload = true;
        window.location.replace(window.location.href.split("#")[0]);
    } else {
        window.location.replace("#r");
        operaHistory = true;
    }
}

// Opera's history entries: #r before #m, #n after it. While operaHistoryOnM is false, the page is
// setting them up or going back to #m.
var operaHistoryOnM = false;

function setupOperaHistory(step) {
    if(step == 0) window.location.hash = "m";
    if(step == 1) window.location.hash = "n";
    if(step == 2) window.history.back();
    if(step < 2) {
        setTimeout("setupOperaHistory(" + (step + 1) + ")", 100);
    } else {
        setTimeout("checkOperaHistory()", 100);
    }
}

function checkOperaHistory() {
    if(shutdown) return;
    var hash = window.location.hash;
    if(hash == "#m") {
        operaHistoryOnM = true;
    } else if(operaHistoryOnM && hash == "#r") {
        operaHistoryOnM = false;
        putEvent("NAV_-1");
        window.history.forward();
    } else if(operaHistoryOnM && hash == "#n") {
        operaHistoryOnM = false;
        putEvent("NAV_1");
        window.history.back();
    }
    setTimeout("checkOperaHistory()", 100);
}
