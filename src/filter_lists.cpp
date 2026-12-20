#include "filter_lists.hpp"

#include "globals.hpp"

#include "tiny_sha3/sha3.hpp"

#include "include/cef_request.h"
#include "include/wrapper/cef_closure_task.h"
#include "include/base/cef_callback.h"

namespace browservice {

namespace fs = std::filesystem;

namespace {

const char* PreferenceName = "browservice.filter_lists";

// Interval of the checks for due downloads and changed files.
const int64_t TickMs = 60000;

// Limits for the update period that a list asks for, and the period if it asks for none (the
// period of EasyList and EasyPrivacy).
const int64_t MinExpiresSec = 3600;
const int64_t MaxExpiresSec = 14 * 86400;
const int64_t DefaultExpiresSec = 4 * 86400;

// After a failed download, the next attempt waits this long, doubled after each further failure
// up to the update period of the list.
const int64_t MinRetryDelaySec = 3600;

// Larger downloads are canceled; EasyList has about 2 MB.
const size_t MaxListSize = (size_t)64 << 20;

// Downloads that receive no data for this long are canceled, because the other lists wait for them.
const std::chrono::seconds MaxDownloadSilence(60);

int64_t clampExpires(int64_t expiresSec) {
    return min(max(expiresSec, MinExpiresSec), MaxExpiresSec);
}

int64_t currentTime() {
    return (int64_t)std::chrono::duration_cast<std::chrono::seconds>(
        std::chrono::system_clock::now().time_since_epoch()
    ).count();
}

string hashHex(const string& data, size_t hexLength) {
    const char* digits = "0123456789abcdef";
    uint8_t hashRaw[32];
    sha3((const unsigned char*)data.data(), data.size(), hashRaw, 32);
    string hash;
    for(uint8_t x : hashRaw) {
        hash.push_back(digits[x >> 4]);
        hash.push_back(digits[x & 15u]);
    }
    hash.resize(min(hexLength, hash.size()));
    return hash;
}

fs::path pathFromUTF8(const string& str) {
#ifdef _WIN32
    return fs::path(CefString(str).ToWString());
#else
    return fs::path(str);
#endif
}

string pathToUTF8(const fs::path& path) {
#ifdef _WIN32
    return CefString(path.wstring()).ToString();
#else
    return path.string();
#endif
}

// Rejects downloads that are obviously no filter list: empty ones and HTML pages, such as that of a
// captive portal. Anything else may be a list, as the header with "[Adblock Plus 2.0]" is optional.
bool looksLikeFilterList(const string& body) {
    size_t start = body.find_first_not_of(" \t\r\n");
    if(start != string::npos && body.compare(start, 3, "\xEF\xBB\xBF") == 0) {
        start = body.find_first_not_of(" \t\r\n", start + 3);
    }
    return start != string::npos && body[start] != '<';
}

// Returns the update period that the header of a list asks for, such as "! Expires: 4 days".
optional<int64_t> parseExpires(const string& body) {
    size_t pos = 0;
    while(pos < body.size()) {
        size_t end = body.find('\n', pos);
        if(end == string::npos) {
            end = body.size();
        }
        string line = body.substr(pos, end - pos);
        pos = end + 1;

        if(line.empty() || line[0] == '[' || line[0] == '\r') {
            continue;
        }
        if(line[0] != '!') {
            // The header ends at the first rule.
            break;
        }
        for(char& c : line) {
            c = (char)tolower((unsigned char)c);
        }
        size_t keyPos = line.find("expires:");
        if(keyPos == string::npos) {
            continue;
        }
        stringstream ss(line.substr(keyPos + 8));
        int64_t count;
        string unit;
        if(!(ss >> count >> unit) || count <= 0 || count > 1000) {
            break;
        }
        if(unit.starts_with("day")) {
            return count * 86400;
        }
        if(unit.starts_with("hour")) {
            return count * 3600;
        }
        break;
    }
    optional<int64_t> empty;
    return empty;
}

void setPreference(const string& value) {
    REQUIRE_UI_THREAD();

    CefRefPtr<CefValue> prefValue = CefValue::Create();
    prefValue->SetString(value);
    CefString error;
    if(!CefPreferenceManager::GetGlobalPreferenceManager()->SetPreference(
        PreferenceName, prefValue, error
    )) {
        ERROR_LOG("Setting preference ", PreferenceName, " failed: ", error.ToString());
    }
}

fs::path unblockedSitesPath() {
    return fs::path(globals->dotDirPath) / "adblock-unblocked-sites.txt";
}

std::set<string> readUnblockedSites() {
    std::set<string> sites;
    ifstream fp(unblockedSitesPath());
    string line;
    while(std::getline(fp, line)) {
        if(!line.empty() && line.back() == '\r') {
            line.pop_back();
        }
        if(!line.empty()) {
            sites.insert(line);
        }
    }
    return sites;
}

// Read from the file on first use.
std::set<string>& unblockedSites() {
    REQUIRE_UI_THREAD();

    static std::set<string> sites = readUnblockedSites();
    return sites;
}

// The site and its parent domains (example.com for www.example.com), which are the entries of
// unblockedSites that can unblock it.
vector<string> siteAndParents(const string& site) {
    vector<string> ret = {site};
    for(size_t pos = site.find('.'); pos != string::npos; pos = site.find('.', pos + 1)) {
        ret.push_back(site.substr(pos + 1));
    }
    return ret;
}

}

class FilterLists::Download : public CefURLRequestClient {
public:
    Download(weak_ptr<FilterLists> filterLists, size_t listIdx)
        : filterLists_(filterLists),
          listIdx_(listIdx),
          tooLarge_(false)
    {}

    virtual void OnRequestComplete(CefRefPtr<CefURLRequest> request) override {
        REQUIRE_UI_THREAD();

        shared_ptr<FilterLists> filterLists = filterLists_.lock();
        if(!filterLists) {
            return;
        }
        // An empty error means that the server answered; its HTTP status is checked later.
        string error;
        if(tooLarge_) {
            error = "larger than " + toString(MaxListSize >> 20) + " MB";
        } else if(request->GetRequestStatus() != UR_SUCCESS || !request->GetResponse()) {
            error = "network error " + toString((int)request->GetRequestError());
        }
        CefRefPtr<CefResponse> response = request->GetResponse();
        filterLists->downloadComplete_(
            listIdx_,
            error,
            error.empty() ? response->GetStatus() : 0,
            error.empty() ? response->GetHeaderByName("ETag").ToString() : "",
            error.empty() ? response->GetHeaderByName("Last-Modified").ToString() : "",
            move(body_)
        );
    }
    virtual void OnUploadProgress(CefRefPtr<CefURLRequest>, int64_t, int64_t) override {}
    virtual void OnDownloadProgress(CefRefPtr<CefURLRequest>, int64_t, int64_t) override {}
    virtual void OnDownloadData(
        CefRefPtr<CefURLRequest> request,
        const void* data,
        size_t dataLength
    ) override {
        if(tooLarge_) {
            return;
        }
        if(shared_ptr<FilterLists> filterLists = filterLists_.lock()) {
            filterLists->lists_[listIdx_].lastDataTime = steady_clock::now();
        }
        if(body_.size() + dataLength > MaxListSize) {
            tooLarge_ = true;
            request->Cancel();
            return;
        }
        body_.append((const char*)data, dataLength);
    }
    virtual bool GetAuthCredentials(
        bool isProxy,
        const CefString& host,
        int port,
        const CefString& realm,
        const CefString& scheme,
        CefRefPtr<CefAuthCallback> callback
    ) override {
        return false;
    }

private:
    weak_ptr<FilterLists> filterLists_;
    size_t listIdx_;
    bool tooLarge_;
    string body_;

    IMPLEMENT_REFCOUNTING(Download);
};

FilterLists::FilterLists(CKey, vector<string> sources) {
    REQUIRE_UI_THREAD();

    dirPath_ = fs::path(globals->dotDirPath) / "adblock";
    rng_ = createRNG();
    running_ = false;

    for(string& source : sources) {
        List list;
        list.isURL = source.starts_with("http://") || source.starts_with("https://");
        if(list.isURL) {
            // Named after the URL, so that another URL never uses an old download.
            string name = "list-" + hashHex(source, 16);
            list.path = dirPath_ / (name + ".txt");
            list.statePath = dirPath_ / (name + ".state");
        } else {
            list.path = pathFromUTF8(source);
        }
        list.source = move(source);
        list.etag = "";
        list.lastModified = "";
        list.expiresSec = DefaultExpiresSec;
        list.nextCheckTime = 0;
        list.retryDelaySec = 0;
        lists_.push_back(move(list));
    }
}

void FilterLists::registerPreference(CefRawPtr<CefPreferenceRegistrar> registrar) {
    CefRefPtr<CefValue> defaultValue = CefValue::Create();
    defaultValue->SetString("");
    registrar->AddPreference(PreferenceName, defaultValue);
}

void FilterLists::clearPreference() {
    setPreference("");
}

void FilterLists::enableForBrowser(CefRefPtr<CefBrowser> browser) {
    REQUIRE_UI_THREAD();

    if(
        browser->GetHost()->ExecuteDevToolsMethod(
            0, "Page.enable", CefDictionaryValue::Create()
        ) == 0
    ) {
        WARNING_LOG("Enabling ad blocking for the browser failed");
        return;
    }
    setEnabledForBrowser(browser, true);
}

void FilterLists::setEnabledForBrowser(CefRefPtr<CefBrowser> browser, bool enabled) {
    REQUIRE_UI_THREAD();

    // The same as "Block ads on this site" in Chrome's DevTools. CEF keeps the DevTools session of
    // ExecuteDevToolsMethod until the browser closes, so the setting holds for all its pages;
    // Chromium reads it when the response of a page arrives.
    CefRefPtr<CefDictionaryValue> params = CefDictionaryValue::Create();
    params->SetBool("enabled", enabled);
    if(browser->GetHost()->ExecuteDevToolsMethod(0, "Page.setAdBlockingEnabled", params) == 0) {
        WARNING_LOG("Switching ad blocking ", enabled ? "on" : "off", " for the browser failed");
    }
}

optional<string> FilterLists::siteOfURL(const string& url) {
    size_t start;
    if(url.starts_with("https://")) {
        start = 8;
    } else if(url.starts_with("http://")) {
        start = 7;
    } else {
        return {};
    }
    size_t end = url.find_first_of("/?#", start);
    if(end == string::npos) {
        end = url.size();
    }
    string host = url.substr(start, end - start);

    // Without user name and port; an IPv6 address keeps its colons inside the brackets.
    size_t at = host.rfind('@');
    if(at != string::npos) {
        host = host.substr(at + 1);
    }
    size_t colon = host.rfind(':');
    if(colon != string::npos && host.find(']', colon) == string::npos) {
        host.resize(colon);
    }
    for(char& c : host) {
        c = tolower((unsigned char)c);
    }
    if(host.empty()) {
        return {};
    }
    return host;
}

bool FilterLists::isSiteUnblocked(const string& site) {
    REQUIRE_UI_THREAD();

    std::set<string>& sites = unblockedSites();
    for(const string& entry : siteAndParents(site)) {
        if(sites.count(entry)) {
            return true;
        }
    }
    return false;
}

void FilterLists::setSiteUnblocked(const string& site, bool unblocked) {
    REQUIRE_UI_THREAD();

    // Read again, as another Browservice instance or the user may have changed the file.
    std::set<string>& sites = unblockedSites();
    sites = readUnblockedSites();
    if(unblocked) {
        // "www." stays if the rest has no dot (www.localhost), so that an entry never covers a
        // whole top-level domain.
        string entry = site;
        if(entry.starts_with("www.") && entry.find('.', 4) != string::npos) {
            entry = entry.substr(4);
        }
        sites.insert(entry);
        INFO_LOG("Ad blocking switched off for site ", entry, " and its subdomains");
    } else {
        for(const string& entry : siteAndParents(site)) {
            if(sites.erase(entry)) {
                INFO_LOG("Ad blocking switched on again for site ", entry, " and its subdomains");
            }
        }
    }

    fs::path path = unblockedSitesPath();
    fs::path tmpPath = path;
    tmpPath += ".tmp";
    {
        ofstream fp(tmpPath, ofstream::binary);
        for(const string& item : sites) {
            fp << item << "\n";
        }
        fp.close();
        if(!fp.good()) {
            ERROR_LOG("Writing '", pathToUTF8(tmpPath), "' failed");
            return;
        }
    }
    std::error_code ec;
    fs::rename(tmpPath, path, ec);
    if(ec) {
        ERROR_LOG(
            "Renaming '", pathToUTF8(tmpPath), "' to '", pathToUTF8(path), "' failed: ",
            ec.message()
        );
        fs::remove(tmpPath, ec);
    }
}

void FilterLists::start() {
    REQUIRE_UI_THREAD();
    REQUIRE(!running_);

    running_ = true;

    std::error_code ec;
    fs::create_directories(dirPath_, ec);
    if(ec) {
        ERROR_LOG(
            "Creating directory '", pathToUTF8(dirPath_), "' for the filter lists failed: ",
            ec.message()
        );
    }
    for(List& list : lists_) {
        if(list.isURL) {
            loadState_(list);
        } else if(!fs::exists(list.path, ec)) {
            WARNING_LOG("Filter list file '", list.source, "' does not exist (yet)");
        }
    }

    // The cached lists are used right away, before any download starts.
    updatePreference_();
    tick_();
}

void FilterLists::shutdown() {
    REQUIRE_UI_THREAD();

    running_ = false;
    for(List& list : lists_) {
        // Taken out first, as the completion callback (which clears list.request) may run inside
        // Cancel.
        CefRefPtr<CefURLRequest> request = list.request;
        list.request = nullptr;
        if(request) {
            request->Cancel();
        }
    }
}

void FilterLists::tick_() {
    REQUIRE_UI_THREAD();

    if(!running_) {
        return;
    }

    int64_t now = currentTime();
    for(size_t listIdx = 0; listIdx < lists_.size(); ++listIdx) {
        List& list = lists_[listIdx];
        // A check time far in the future means that the clock was set back.
        if(
            list.isURL && !list.request &&
            (now >= list.nextCheckTime || list.nextCheckTime - now > 2 * MaxExpiresSec)
        ) {
            startDownload_(listIdx);
        } else if(list.request && steady_clock::now() - list.lastDataTime > MaxDownloadSilence) {
            WARNING_LOG("The download of filter list ", list.source, " hangs, canceling it");
            // Ends in downloadComplete_, which schedules the next attempt.
            CefRefPtr<CefURLRequest> request = list.request;
            request->Cancel();
        }
    }

    updatePreference_();

    weak_ptr<FilterLists> self = shared_from_this();
    void (*call)(weak_ptr<FilterLists>) = [](weak_ptr<FilterLists> self) {
        if(shared_ptr<FilterLists> filterLists = self.lock()) {
            filterLists->tick_();
        }
    };
    CefPostDelayedTask(TID_UI, base::BindOnce(call, self), TickMs);
}

void FilterLists::startDownload_(size_t listIdx) {
    REQUIRE_UI_THREAD();
    REQUIRE(listIdx < lists_.size());

    List& list = lists_[listIdx];
    REQUIRE(list.isURL && !list.request);

    INFO_LOG("Checking filter list ", list.source, " for updates");

    CefRefPtr<CefRequest> request = CefRequest::Create();
    request->SetURL(list.source);
    request->SetMethod("GET");

    // Ask for the list only if it changed. Chromium adds Accept-Encoding and decompresses the
    // response itself. No cookies are sent, as UR_FLAG_ALLOW_STORED_CREDENTIALS is not set.
    std::error_code ec;
    if(fs::exists(list.path, ec)) {
        CefRequest::HeaderMap headers;
        if(!list.etag.empty()) {
            headers.emplace("If-None-Match", list.etag);
        }
        if(!list.lastModified.empty()) {
            headers.emplace("If-Modified-Since", list.lastModified);
        }
        request->SetHeaderMap(headers);
    }
    request->SetFlags(UR_FLAG_DISABLE_CACHE);

    list.lastDataTime = steady_clock::now();
    list.request = CefURLRequest::Create(
        request, new Download(shared_from_this(), listIdx), nullptr
    );
    if(!list.request) {
        ERROR_LOG("Starting the download of filter list ", list.source, " failed");
        retryLater_(list);
    }
}

void FilterLists::downloadComplete_(
    size_t listIdx,
    const string& error,
    int httpStatus,
    string etag,
    string lastModified,
    string body
) {
    REQUIRE_UI_THREAD();
    REQUIRE(listIdx < lists_.size());

    List& list = lists_[listIdx];
    list.request = nullptr;

    if(!running_) {
        return;
    }

    if(handleDownload_(list, error, httpStatus, move(etag), move(lastModified), body)) {
        // A random delay spreads the downloads of many installations over time.
        list.retryDelaySec = 0;
        list.nextCheckTime =
            currentTime() + list.expiresSec +
            uniform_int_distribution<int64_t>(0, list.expiresSec / 10)(rng_);
        saveState_(list);
    } else {
        retryLater_(list);
    }

    updatePreference_();
}

bool FilterLists::handleDownload_(
    List& list,
    const string& error,
    int httpStatus,
    string etag,
    string lastModified,
    const string& body
) {
    REQUIRE_UI_THREAD();

    if(!error.empty() || (httpStatus != 200 && httpStatus != 304)) {
        WARNING_LOG(
            "Downloading filter list ", list.source, " failed: ",
            (error.empty() ? "HTTP status " + toString(httpStatus) : error)
        );
        return false;
    }
    if(httpStatus == 304) {
        INFO_LOG("Filter list ", list.source, " is up to date");
        return true;
    }
    if(!looksLikeFilterList(body)) {
        WARNING_LOG(
            "The download of filter list ", list.source, " is not a filter list; ",
            "keeping the previous copy"
        );
        return false;
    }
    if(!saveDownload_(list, body)) {
        return false;
    }
    list.etag = move(etag);
    list.lastModified = move(lastModified);
    list.expiresSec = clampExpires(parseExpires(body).value_or(DefaultExpiresSec));
    INFO_LOG("Filter list ", list.source, " downloaded (", body.size(), " bytes)");
    return true;
}

bool FilterLists::saveDownload_(List& list, const string& body) {
    REQUIRE_UI_THREAD();

    // Written to a temporary file first, so that the cached list is never incomplete.
    fs::path tmpPath = list.path;
    tmpPath += ".tmp";
    {
        ofstream fp(tmpPath, ofstream::binary);
        fp.write(body.data(), body.size());
        fp.close();
        if(!fp.good()) {
            ERROR_LOG("Writing filter list to '", pathToUTF8(tmpPath), "' failed");
            return false;
        }
    }
    std::error_code ec;
    fs::rename(tmpPath, list.path, ec);
    if(ec) {
        ERROR_LOG(
            "Renaming '", pathToUTF8(tmpPath), "' to '", pathToUTF8(list.path), "' failed: ",
            ec.message()
        );
        fs::remove(tmpPath, ec);
        return false;
    }
    return true;
}

void FilterLists::retryLater_(List& list) {
    REQUIRE_UI_THREAD();

    // Also saved, so that restarting Browservice repeatedly does not download repeatedly.
    list.retryDelaySec = max(min(list.retryDelaySec * 2, list.expiresSec), MinRetryDelaySec);
    list.nextCheckTime = currentTime() + list.retryDelaySec;
    saveState_(list);
    INFO_LOG(
        "Next attempt to download filter list ", list.source, " in ",
        list.retryDelaySec / 60, " minutes"
    );
}

void FilterLists::loadState_(List& list) {
    REQUIRE_UI_THREAD();

    // Without the cached list, the conditional request headers would make no sense.
    std::error_code ec;
    if(!fs::exists(list.path, ec)) {
        return;
    }

    ifstream fp(list.statePath);
    string line;
    while(std::getline(fp, line)) {
        size_t space = line.find(' ');
        if(space == string::npos) {
            continue;
        }
        string key = line.substr(0, space);
        string value = line.substr(space + 1);
        if(key == "etag") {
            list.etag = value;
        } else if(key == "last-modified") {
            list.lastModified = value;
        } else if(key == "expires") {
            list.expiresSec = clampExpires(parseString<int64_t>(value).value_or(DefaultExpiresSec));
        } else if(key == "next-check") {
            list.nextCheckTime = parseString<int64_t>(value).value_or(0);
        }
    }
}

void FilterLists::saveState_(const List& list) {
    REQUIRE_UI_THREAD();

    fs::path tmpPath = list.statePath;
    tmpPath += ".tmp";
    {
        ofstream fp(tmpPath, ofstream::binary);
        fp << "url " << list.source << "\n";
        fp << "etag " << list.etag << "\n";
        fp << "last-modified " << list.lastModified << "\n";
        fp << "expires " << list.expiresSec << "\n";
        fp << "next-check " << list.nextCheckTime << "\n";
        fp.close();
        if(!fp.good()) {
            ERROR_LOG("Writing '", pathToUTF8(tmpPath), "' failed");
            return;
        }
    }
    std::error_code ec;
    fs::rename(tmpPath, list.statePath, ec);
    if(ec) {
        ERROR_LOG(
            "Renaming '", pathToUTF8(tmpPath), "' to '", pathToUTF8(list.statePath), "' failed: ",
            ec.message()
        );
        fs::remove(tmpPath, ec);
    }
}

void FilterLists::updatePreference_() {
    REQUIRE_UI_THREAD();

    // While downloads run, the lists are updated once the last one has finished, so that Chromium
    // does not convert a set of lists that is about to change.
    for(const List& list : lists_) {
        if(list.request) {
            return;
        }
    }

    // The version changes with the size or modification time of any list, so that the patched
    // CEF converts the lists again; missing lists (not downloaded yet) are left out.
    string paths;
    string versionData;
    size_t count = 0;
    for(const List& list : lists_) {
        std::error_code ec;
        uintmax_t size = fs::file_size(list.path, ec);
        if(ec) {
            continue;
        }
        fs::file_time_type modTime = fs::last_write_time(list.path, ec);
        if(ec) {
            continue;
        }
        string path = pathToUTF8(list.path);
        paths += "\n" + path;
        versionData +=
            path + "\n" + toString(size) + "\n" +
            toString(modTime.time_since_epoch().count()) + "\n";
        ++count;
    }
    string value = count ? hashHex(versionData, 16) + paths : "";

    if(preferenceValue_ != value) {
        preferenceValue_ = value;
        setPreference(value);
        if(count) {
            INFO_LOG("Ad blocking uses ", count, " of ", lists_.size(), " filter lists");
        } else {
            INFO_LOG("Ad blocking waits for its filter lists");
        }
    }
}

}
