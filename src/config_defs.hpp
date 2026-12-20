#ifdef _WIN32
#define CONF_FOREACH_OPT_ITEM_USE_DEDICATED_XVFB
#else
#define CONF_FOREACH_OPT_ITEM_USE_DEDICATED_XVFB CONF_FOREACH_OPT_ITEM(useDedicatedXvfb)
#endif

#define CONF_FOREACH_OPT \
    CONF_FOREACH_OPT_ITEM(vicePlugin) \
    CONF_FOREACH_OPT_ITEM(userAgent) \
    CONF_FOREACH_OPT_ITEM_USE_DEDICATED_XVFB \
    CONF_FOREACH_OPT_ITEM(blockFileScheme) \
    CONF_FOREACH_OPT_ITEM(startPage) \
    CONF_FOREACH_OPT_ITEM(dataDir) \
    CONF_FOREACH_OPT_ITEM(windowLimit) \
    CONF_FOREACH_OPT_ITEM(chromiumArgs) \
    CONF_FOREACH_OPT_ITEM(showSoftNavigationButtons) \
    CONF_FOREACH_OPT_ITEM(initialZoom) \
    CONF_FOREACH_OPT_ITEM(browserFontRenderMode) \
    CONF_FOREACH_OPT_ITEM(certificateCheckExceptions) \
    CONF_FOREACH_OPT_ITEM(showControlBar) \
    CONF_FOREACH_OPT_ITEM(reducedMotion) \
    CONF_FOREACH_OPT_ITEM(adblock) \
    CONF_FOREACH_OPT_ITEM(adblockLists)

CONF_DEF_OPT_INFO(vicePlugin) {
    const char* name = "vice-plugin";
    const char* valSpec = "FILENAME";
    string desc() {
        return "vice plugin to use for the user interface";
    }
    string defaultVal() {
#ifdef _WIN32
        return "retrojsvice.dll";
#else
        return "retrojsvice.so";
#endif
    }
    bool validate(const string& val) {
        return !val.empty();
    }
};

CONF_DEF_OPT_INFO(userAgent) {
    const char* name = "user-agent";
    const char* valSpec = "STRING";
    string desc() {
        return "value for the User-Agent headers sent by the embedded browser";
    }
    string defaultVal() {
        return "";
    }
    string defaultValStr() {
        return "default determined by CEF";
    }
    bool validate(const string& val) {
        return !val.empty();
    }
};

#ifndef _WIN32
CONF_DEF_OPT_INFO(useDedicatedXvfb) {
    const char* name = "use-dedicated-xvfb";
    const char* valSpec = "YES/NO";
    string desc() {
        return
            "if enabled, the browser is run in its own Xvfb X server; "
            "otherwise, the browser shares the X session of the environment";
    }
    bool defaultVal() {
        return true;
    }
};
#endif

CONF_DEF_OPT_INFO(blockFileScheme) {
    const char* name = "block-file-scheme";
    const char* valSpec = "YES/NO";
    string desc() {
        return
            "if enabled, attempts to access local files through the file:// URI scheme are blocked "
            "(WARNING: there may be ways around the block; do NOT allow untrusted users to access Browservice)";
    }
    bool defaultVal() {
        return true;
    }
};

CONF_DEF_OPT_INFO(startPage) {
    const char* name = "start-page";
    const char* valSpec = "URL";
    string desc() {
        return "URL of the initial page for each new window";
    }
    string defaultVal() {
        return "about:blank";
    }
    bool validate(string val) {
        return !val.empty();
    }
};

CONF_DEF_OPT_INFO(dataDir) {
    const char* name = "data-dir";
    const char* valSpec = "PATH";
    string desc() {
        return "absolute path to a directory that will be used to store data such as cookies and cache; if empty, the browser runs in incognito mode";
    }
    string defaultValStr() {
        return "default empty";
    }
    string defaultVal() {
        return "";
    }
};

CONF_DEF_OPT_INFO(windowLimit) {
    const char* name = "window-limit";
    const char* valSpec = "COUNT";
    string desc() {
        return "maximum number of browser windows that can be open at the same time";
    }
    int defaultVal() {
        return 32;
    }
    bool validate(int val) {
        return val >= 1;
    }
};

CONF_DEF_OPT_INFO(chromiumArgs) {
    const char* name = "chromium-args";
    const char* valSpec = "NAME(=VAL),...";
    string desc() {
        return
            "comma-separated extra arguments to be forwarded to Chromium; the features of "
            "enable-features and disable-features (and their blink variants) are added to the "
            "current lists, so give one feature per argument, e.g. "
            "disable-features=A,disable-features=B";
    }
    string defaultValStr() {
        return "default empty";
    }
    vector<pair<string, optional<string>>> defaultVal() {
        return vector<pair<string, optional<string>>>();
    }
    optional<vector<pair<string, optional<string>>>> parse(string str) {
        if(str.empty()) {
            return vector<pair<string, optional<string>>>();
        }

        optional<vector<pair<string, optional<string>>>> empty;
        vector<pair<string, optional<string>>> ret;

        size_t start = 0;
        while(true) {
            size_t end = start;
            while(end != str.size() && str[end] != ',') {
                ++end;
            }

            size_t eq = start;
            while(eq != end && str[eq] != '=') {
                ++eq;
            }

            string argName;
            optional<string> value;
            if(eq == end) {
                argName = str.substr(start, end - start);
            } else {
                argName = str.substr(start, eq - start);
                value = str.substr(eq + 1, end - eq - 1);
            }

            for(int i = 0; i < 2; ++i) {
                if(!argName.empty() && argName[0] == '-') {
                    argName = argName.substr(1);
                }
            }
            if(argName.empty()) {
                return empty;
            }

            ret.emplace_back(argName, value);

            if(end == str.size()) {
                break;
            }
            start = end + 1;
        }
        return ret;
    }
};

CONF_DEF_OPT_INFO(showSoftNavigationButtons) {
    const char* name = "show-soft-navigation-buttons";
    const char* valSpec = "YES/NO/AUTO";
    string desc() {
        return
            "if enabled, navigation buttons (Back/Forward/Refresh/Home) are added to the control bar in the browser view; "
            "in auto mode, enabled unless the vice plugin reports to implement navigation buttons";
    }
    optional<bool> defaultVal() {
        optional<bool> empty;
        return empty;
    }
};

CONF_DEF_OPT_INFO(initialZoom) {
    const char* name = "initial-zoom";
    const char* valSpec = "FACTOR";
    string desc() {
        return "initial zoom factor for new browser windows";
    }
    double defaultVal() {
        return 1.0;
    }
    bool validate(double val) {
        return std::isfinite(val) && val > 0.0;
    }
};

CONF_DEF_OPT_INFO(browserFontRenderMode) {
    const char* name = "browser-font-render-mode";
    const char* valSpec = "MODE";
    string desc() {
        return "font render mode for the browser area; supported modes: " + getBrowserFontRenderModeDescription();
    }
    BrowserFontRenderMode defaultVal() {
        return BrowserFontRenderMode::AntiAliasing;
    }
};

CONF_DEF_OPT_INFO(certificateCheckExceptions) {
    const char* name = "certificate-check-exceptions";
    const char* valSpec = "DOMAIN,...";
    string desc() {
        return
            "comma-separated list of domains for which SSL/TLS certificate checking is disabled; "
            "only exact match is considered, e.g. exception for 'example.com' does not cover 'www.example.com'";
    }
    string defaultValStr() {
        return "default empty";
    }
    set<string> defaultVal() {
        return set<string>();
    }
    optional<set<string>> parse(string str) {
        if(str.empty()) {
            return set<string>();
        }

        optional<set<string>> empty;
        set<string> ret;

        size_t start = 0;
        while(true) {
            size_t end = start;
            while(end != str.size() && str[end] != ',') {
                ++end;
            }

            if(start == end) {
                return empty;
            }

            ret.insert(str.substr(start, end - start));

            if(end == str.size()) {
                break;
            }
            start = end + 1;
        }
        return ret;
    }
};

CONF_DEF_OPT_INFO(showControlBar) {
    const char* name = "show-control-bar";
    const char* valSpec = "YES/NO";
    string desc() {
        return
            "controls whether or not the control bar is shown (disabling is useful with e.g. kiosk software)";
    }
    bool defaultVal() {
        return true;
    }
};

CONF_DEF_OPT_INFO(reducedMotion) {
    const char* name = "reduced-motion";
    const char* valSpec = "YES/NO";
    string desc() {
        return
            "if enabled, web pages are told that the user prefers reduced motion (CSS media "
            "feature prefers-reduced-motion); pages that honor it animate less, so fewer frames "
            "are sent to the client";
    }
    bool defaultVal() {
        return true;
    }
};

CONF_DEF_OPT_INFO(adblock) {
    const char* name = "adblock";
    const char* valSpec = "YES/NO";
    string desc() {
        return
            "if enabled, web pages cannot load ads and trackers listed in the filter lists of "
            "--adblock-lists, which Browservice downloads and keeps up to date; the shield button "
            "in the control bar turns it off for a site (needs the patched CEF of the Browservice "
            "releases)";
    }
    bool defaultVal() {
        return true;
    }
};

CONF_DEF_OPT_INFO(adblockLists) {
    const char* name = "adblock-lists";
    const char* valSpec = "URL/PATH,...";
    string desc() {
        return
            "comma-separated filter lists in Adblock Plus syntax for --adblock: http:// or https:// "
            "URLs, downloaded again as often as each list asks (usually every few days), or "
            "absolute paths of local files, checked for changes every minute; the default lists "
            "are by the EasyList authors (https://easylist.to/)";
    }
    string defaultValStr() {
        return "default: EasyList, EasyPrivacy";
    }
    vector<string> defaultVal() {
        return {
            "https://easylist.to/easylist/easylist.txt",
            "https://easylist.to/easylist/easyprivacy.txt"
        };
    }
    optional<vector<string>> parse(string str) {
        optional<vector<string>> empty;
        vector<string> ret;

        size_t start = 0;
        while(true) {
            size_t end = str.find(',', start);
            if(end == string::npos) {
                end = str.size();
            }
            string item = str.substr(start, end - start);

            bool isURL = item.starts_with("http://") || item.starts_with("https://");
#ifdef _WIN32
            bool isAbsolutePath =
                (item.size() >= 3 && item[1] == ':' && (item[2] == '\\' || item[2] == '/')) ||
                item.starts_with("\\\\");
#else
            bool isAbsolutePath = item.starts_with("/");
#endif
            if(!isURL && !isAbsolutePath) {
                return empty;
            }
            ret.push_back(item);

            if(end == str.size()) {
                break;
            }
            start = end + 1;
        }
        return ret;
    }
};
