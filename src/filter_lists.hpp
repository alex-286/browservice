#pragma once

#include "common.hpp"

#include <filesystem>

#include "include/cef_browser.h"
#include "include/cef_preference.h"
#include "include/cef_urlrequest.h"

namespace browservice {

// Ad blocking (--adblock): Chromium's subresource filter cancels the requests of a page that its
// filter lists match. The patched CEF of the Browservice releases (see FILTER_LISTS_CC_CODE in
// tools/build_patched_cef.py) builds the filter from the lists named in the global preference
// "browservice.filter_lists", which FilterLists keeps up to date; a stock CEF ignores the
// preference and uses Google's ruleset, if its component updater installed one.
//
// Lists from URLs are cached in the "adblock" folder of the dot directory, so that a restart
// blocks right away, and downloaded again as often as each list asks ("! Expires:" in its header),
// with conditional requests. Local files are checked for changes every minute.
class FilterLists : public enable_shared_from_this<FilterLists> {
SHARED_ONLY_CLASS(FilterLists);
public:
    // sources: URLs and absolute paths, as validated by --adblock-lists.
    FilterLists(CKey, vector<string> sources);

    // Registers the preference; call from CefBrowserProcessHandler::OnRegisterCustomPreferences
    // for CEF_PREFERENCES_TYPE_GLOBAL.
    static void registerPreference(CefRawPtr<CefPreferenceRegistrar> registrar);

    // Clears the preference, so that the lists of an earlier run with --adblock=yes are no
    // longer used.
    static void clearPreference();

    // Switches the filter on for the pages of a new browser; call from OnAfterCreated.
    static void enableForBrowser(CefRefPtr<CefBrowser> browser);

    // Starts using the cached lists and keeping them up to date.
    void start();

    // Cancels running downloads and stops the updates.
    void shutdown();

private:
    class Download;

    struct List {
        string source;
        bool isURL;
        std::filesystem::path path;

        // Only for lists from URLs; kept in a state file next to the cached list.
        std::filesystem::path statePath;
        string etag;
        string lastModified;
        int64_t expiresSec;
        int64_t nextCheckTime;
        int64_t retryDelaySec;
        CefRefPtr<CefURLRequest> request;
        steady_clock::time_point lastDataTime;
    };

    void tick_();
    void startDownload_(size_t listIdx);
    void downloadComplete_(
        size_t listIdx,
        const string& error,
        int httpStatus,
        string etag,
        string lastModified,
        string body
    );
    // Returns false if the list stays as it is and the download should be tried again later.
    bool handleDownload_(
        List& list,
        const string& error,
        int httpStatus,
        string etag,
        string lastModified,
        const string& body
    );
    bool saveDownload_(List& list, const string& body);
    void retryLater_(List& list);
    void loadState_(List& list);
    void saveState_(const List& list);
    void updatePreference_();

    vector<List> lists_;
    std::filesystem::path dirPath_;
    mt19937 rng_;
    bool running_;
    optional<string> preferenceValue_;
};

}
