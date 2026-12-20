#include "window.hpp"

#include "about.hpp"
#include "data_url.hpp"
#include "filter_lists.hpp"
#include "globals.hpp"
#include "key.hpp"
#include "root_widget.hpp"
#include "timeout.hpp"
#include "vice.hpp"

#include "include/cef_client.h"

namespace browservice {

namespace {
// Only works for fully qualified and normalized URLs, such as the ones from CefRequest::GetURL.
bool isLocalFileRequestURL(string url) {
    if(url.size() >= 5) {
        string prefix = url.substr(0, 5);
        for(char& c : prefix) {
            c = tolower((unsigned char)c);
        }
        if(prefix == "file:") {
            return true;
        }
    }
    return false;
}

// Adjust zoom in steps of sixth root of 2.
constexpr double ZoomFactorStep = 1.122462048309373;

// Allow zoom to at most factor 4.
constexpr double MinZoomFactor = 0.25;
constexpr double MaxZoomFactor = 4.0;

// Convert zoom factor to Chromium internal logarithmic zoom level format.
double zoomFactorToZoomLevel(double zoom) {
    if(!std::isfinite(zoom)) {
        zoom = 1.0;
    }
    zoom = std::clamp(zoom, MinZoomFactor, MaxZoomFactor);
    return std::log(zoom) / std::log(1.2);
}

// Zoom level step, limits and equality comparison epsilon in Chromium internal zoom level format.
const double ZoomLevelStep = zoomFactorToZoomLevel(ZoomFactorStep) - zoomFactorToZoomLevel(1.0);
const double MinZoomLevel = zoomFactorToZoomLevel(MinZoomFactor);
const double MaxZoomLevel = zoomFactorToZoomLevel(MaxZoomFactor);
constexpr double ZoomLevelEpsilon = 1e-6;

optional<string> extractDomainFromURL(string url, string prefix) {
    if(url.size() <= prefix.size() || url.substr(0, prefix.size()) != prefix) {
        return optional<string>();
    }
    size_t endPos = url.find('/', prefix.size());
    if(endPos == string::npos) {
        endPos = url.size();
    }
    string domain = url.substr(prefix.size(), endPos - prefix.size());
    if(domain.empty()) {
        return optional<string>();
    } else {
        return domain;
    }
}

optional<string> extractDomainFromHTTPSURL(string url) {
    return extractDomainFromURL(move(url), "https://");
}

// Chromium first tries http:// pages over https:// and goes back to http:// if that fails. When
// it fails because of an invalid certificate, the domain is added to domainsWithInvalidHTTPS, and
// http:// pages of it show a warning page (with a link to load the page anyway) until the user
// follows that link, which adds the domain to domainsAllowedOverHTTP. Both last until restart and
// are shared by all windows (only used in the UI thread).
set<string> domainsWithInvalidHTTPS;
set<string> domainsAllowedOverHTTP;

string randomHex(size_t length) {
    random_device rngDev;
    uniform_int_distribution<int> dist(0, 15);
    string hex;
    for(size_t i = 0; i < length; ++i) {
        hex.push_back("0123456789abcdef"[dist(rngDev)]);
    }
    return hex;
}

string insecureWarningPageHTML(string url, string domain) {
    string d = htmlEscapeString(domain);
    return
        "<!DOCTYPE html>\n<html lang=\"en\"><head><meta charset=\"UTF-8\">"
        "<title>Not secure: " + d + "</title><!-- " + randomHex(32) + " --></head>\n"
        "<body style=\"font-family:sans-serif;margin:24px;max-width:720px;\">\n"
        "<h2>No secure connection to " + d + "</h2>\n"
        "<p>Browservice first tried to load this page encrypted (https), "
        "but the certificate of the site is not valid.</p>\n"
        "<p>The page can still be loaded unencrypted (http). Then anyone on the network between "
        "this Browservice server and the site can read and change the page, what you send to it "
        "(such as passwords) and the files you download from it. Old sites often have a broken "
        "certificate, but it can also mean that someone blocks the secure connection on "
        "purpose.</p>\n"
        "<p><a href=\"" + htmlEscapeString(url) + "\">Load the page unencrypted anyway</a></p>\n"
        "<p style=\"color:#555;\">After that, " + d + " can load unencrypted until Browservice "
        "restarts.</p>\n"
        "</body></html>\n";
}
}

class Window::Client :
    public CefClient,
    public CefLifeSpanHandler,
    public CefLoadHandler,
    public CefDisplayHandler,
    public CefRequestHandler,
    public CefFindHandler,
    public CefKeyboardHandler,
    public CefDialogHandler,
    public CefContextMenuHandler
{
public:
    Client(shared_ptr<Window> window) {
        REQUIRE(window);
        window_ = window;

        REQUIRE(window->rootWidget_);
        renderHandler_ =
            window->rootWidget_->browserArea()->createCefRenderHandler();

        REQUIRE(window->downloadManager_);
        downloadHandler_ = window->downloadManager_->createCefDownloadHandler();

        lastFindID_ = -1;
        adblockEnabled_ = false;
        certificateErrorPageSignKey_ = generateDataURLSignKey();
        fileSchemeBlockedPageSignKey_ = generateDataURLSignKey();
    }

    // CefClient:
    virtual CefRefPtr<CefLifeSpanHandler> GetLifeSpanHandler() override {
        return this;
    }
    virtual CefRefPtr<CefRenderHandler> GetRenderHandler() override {
        return renderHandler_;
    }
    virtual CefRefPtr<CefLoadHandler> GetLoadHandler() override {
        return this;
    }
    virtual CefRefPtr<CefDisplayHandler> GetDisplayHandler() override {
        return this;
    }
    virtual CefRefPtr<CefRequestHandler> GetRequestHandler() override {
        return this;
    }
    virtual CefRefPtr<CefDownloadHandler> GetDownloadHandler() override {
        return downloadHandler_;
    }
    virtual CefRefPtr<CefFindHandler> GetFindHandler() override {
        return this;
    }
    virtual CefRefPtr<CefKeyboardHandler> GetKeyboardHandler() override {
        return this;
    }
    virtual CefRefPtr<CefDialogHandler> GetDialogHandler() override {
        return this;
    }
    virtual CefRefPtr<CefContextMenuHandler> GetContextMenuHandler() override {
        return this;
    }

    // CefLifeSpanHandler:
    virtual bool OnBeforePopup(
        CefRefPtr<CefBrowser> browser,
        CefRefPtr<CefFrame> frame,
        int,
        const CefString&,
        const CefString&,
        CefLifeSpanHandler::WindowOpenDisposition,
        bool,
        const CefPopupFeatures&,
        CefWindowInfo& windowInfo,
        CefRefPtr<CefClient>& client,
        CefBrowserSettings& browserSettings,
        CefRefPtr<CefDictionaryValue>&,
        bool*
    ) override {
        REQUIRE_UI_THREAD();
        REQUIRE(window_->state_ == Open || window_->state_ == Closed);
        REQUIRE(browser);
        REQUIRE(window_->browser_);
        REQUIRE(window_->browser_->IsSame(browser));

        if(window_->state_ == Open) {
            INFO_LOG(
                "CEF browser of window ", window_->handle_,
                " is requesting a popup window"
            );

            shared_ptr<bool> allowAcceptCall(new bool);
            bool acceptCalled = false;
            bool popupDenied = true;

            auto accept = [&, allowAcceptCall](
                uint64_t newHandle
            ) -> shared_ptr<Window> {
                REQUIRE(*allowAcceptCall);
                REQUIRE(!acceptCalled);
                acceptCalled = true;

                REQUIRE(newHandle);
                REQUIRE(newHandle != window_->handle_);

                INFO_LOG(
                    "Creating window ", newHandle,
                    " (popup of window ", window_->handle_, ")"
                );

                shared_ptr<Window> newWindow = Window::create(Window::CKey());
                newWindow->init_(window_->eventHandler_, window_->requestContext_, newHandle, window_->showSoftNavigationButtons_);

                windowInfo.SetAsWindowless(kNullWindowHandle);
                browserSettings.background_color = (cef_color_t)-1;
                client = new Client(newWindow);

                newWindow->createSuccessful_();

                popupDenied = false;
                return newWindow;
            };

            REQUIRE(window_->eventHandler_);
            *allowAcceptCall = true;
            window_->eventHandler_->onWindowCreatePopupRequest(
                window_->handle_, accept
            );
            *allowAcceptCall = false;

            return popupDenied;
        } else {
            return true;
        }
    }

    virtual void OnAfterCreated(CefRefPtr<CefBrowser> browser) override {
        REQUIRE_UI_THREAD();
        REQUIRE(window_->state_ == Open || window_->state_ == Closed);
        REQUIRE(browser);
        REQUIRE(!window_->browser_);

        INFO_LOG("CEF browser for window ", window_->handle_, " created");

        window_->browser_ = browser;
        window_->rootWidget_->browserArea()->setBrowser(browser);

        if(globals->config->adblock) {
            FilterLists::enableForBrowser(browser);
            adblockEnabled_ = true;
        }

        window_->updateSecurityStatus_();

        if(window_->state_ == Closed) {
            // Browser close deferred from close().
            postTask([browser] {
                browser->GetHost()->CloseBrowser(true);
            });
        }
    }

#define BROWSER_EVENT_HANDLER_CHECKS() \
    do { \
        REQUIRE_UI_THREAD(); \
        REQUIRE(window_->state_ == Open || window_->state_ == Closed); \
        REQUIRE(browser); \
        REQUIRE(window_->browser_); \
        REQUIRE(window_->browser_->IsSame(browser)); \
    } while(false)

    virtual void OnBeforeClose(CefRefPtr<CefBrowser> browser) override {
        BROWSER_EVENT_HANDLER_CHECKS();

        if(window_->state_ == Open) {
            // The window closed on its own (not triggered by close()).
            INFO_LOG(
                "Closing window ", window_->handle_, " because ",
                "the CEF browser is closing"
            );
            REQUIRE(window_->eventHandler_);
            window_->state_ = Closed;
            window_->afterClose_();
            window_->eventHandler_->onWindowClose(window_->handle_);
        }

        REQUIRE(window_->state_ == Closed);
        REQUIRE(window_->eventHandler_);

        INFO_LOG(
            "Cleanup of CEF browser for window ", window_->handle_, " complete"
        );

        window_->state_ = CleanupComplete;
        window_->browser_ = nullptr;
        window_->retainedUploads_.clear();
        window_->rootWidget_->browserArea()->setBrowser(nullptr);
        window_->eventHandler_->onWindowCleanupComplete(window_->handle_);
        window_->eventHandler_.reset();
    }

    // CefLoadHandler:
    virtual void OnLoadStart(
        CefRefPtr<CefBrowser> browser,
        CefRefPtr<CefFrame> frame,
        TransitionType transitionType
    ) override {
        BROWSER_EVENT_HANDLER_CHECKS();

        if(window_->state_ == Open && frame->IsMain()) {
            if(readSignedDataURL(frame->GetURL(), certificateErrorPageSignKey_)) {
                window_->rootWidget_->browserArea()->showError(
                    "Loading URL failed due to a certificate error"
                );
            } else if(readSignedDataURL(frame->GetURL(), fileSchemeBlockedPageSignKey_)) {
                window_->rootWidget_->browserArea()->showError(
                    "Access to files through the file:// URI scheme is blocked "
                    "(do NOT rely on this block for security, as there may be ways around it)"
                );
            } else {
                window_->rootWidget_->browserArea()->clearError();
            }

            // Make sure that the loaded page gets the correct idea about the
            // focus and mouse over status
            window_->rootWidget_->browserArea()->refreshStatusEvents();
        }
    }

    virtual void OnLoadingStateChange(
        CefRefPtr<CefBrowser> browser,
        bool isLoading,
        bool canGoBack,
        bool canGoForward
    ) override {
        BROWSER_EVENT_HANDLER_CHECKS();

        if(window_->state_ == Open) {
            window_->rootWidget_->controlBar()->setLoading(isLoading);
            window_->updateSecurityStatus_();
        }
    }

    virtual void OnLoadError(
        CefRefPtr<CefBrowser> browser,
        CefRefPtr<CefFrame> frame,
        ErrorCode errorCode,
        const CefString& errorText,
        const CefString& failedURL
    ) override {
        BROWSER_EVENT_HANDLER_CHECKS();

        if(window_->state_ != Open || !frame->IsMain()) {
            return;
        }

        if(
            errorCode == ERR_ABORTED &&
            insecureWarningPendingURL_ &&
            *insecureWarningPendingURL_ == string(failedURL)
        ) {
            string url = *insecureWarningPendingURL_;
            insecureWarningPendingURL_.reset();
            optional<string> domain = extractDomainFromURL(url, "http://");
            REQUIRE(domain.has_value());
            insecureWarningTargetURL_ = url;
            insecureWarningPageURL_ = createHTMLDataURL(insecureWarningPageHTML(url, *domain));
            frame->LoadURL(insecureWarningPageURL_);
        } else if(
            errorCode == ERR_ABORTED &&
            lastCertificateErrorURL_ &&
            *lastCertificateErrorURL_ == string(failedURL)
        ) {
            frame->LoadURL(
                createSignedDataURL(failedURL, certificateErrorPageSignKey_)
            );
        } else if(
            errorCode == ERR_ABORTED &&
            globals->config->blockFileScheme &&
            isLocalFileRequestURL(failedURL)
        ) {
            frame->LoadURL(
                createSignedDataURL(failedURL, fileSchemeBlockedPageSignKey_)
            );
        } else if(errorCode != ERR_ABORTED) {
            string msg = "Loading URL failed due to error: " + string(errorText);
            window_->rootWidget_->browserArea()->showError(msg);
            window_->rootWidget_->controlBar()->setAddress(failedURL);
        }
    }

    // CefDisplayHandler:
    virtual void OnAddressChange(
        CefRefPtr<CefBrowser> browser,
        CefRefPtr<CefFrame> frame,
        const CefString& url
    ) override {
        BROWSER_EVENT_HANDLER_CHECKS();

        if(window_->state_ != Open) {
            return;
        }

        optional<string> errorURL1 = readSignedDataURL(url, certificateErrorPageSignKey_);
        optional<string> errorURL2 = readSignedDataURL(url, fileSchemeBlockedPageSignKey_);
        if(errorURL1) {
            window_->rootWidget_->controlBar()->setAddress(*errorURL1);
        } else if(errorURL2) {
            window_->rootWidget_->controlBar()->setAddress(*errorURL2);
        } else if(!insecureWarningPageURL_.empty() && string(url) == insecureWarningPageURL_) {
            window_->rootWidget_->controlBar()->setAddress(insecureWarningTargetURL_);
        } else {
            window_->rootWidget_->controlBar()->setAddress(url);
        }
        window_->updateSecurityStatus_();
    }

    virtual void OnTitleChange(CefRefPtr<CefBrowser> browser, const CefString& origTitle) override {
        BROWSER_EVENT_HANDLER_CHECKS();

        if(window_->state_ != Open) {
            return;
        }

        string title = origTitle;
        string bookmarkTitle = origTitle;
        if(
            readSignedDataURL(title, certificateErrorPageSignKey_) ||
            readSignedDataURL(title, fileSchemeBlockedPageSignKey_)
        ) {
            // Do not show error message data URLs as titles
            title = "Error";
            bookmarkTitle = "";
        }
        if(
            !insecureWarningPageURL_.empty() &&
            string(browser->GetMainFrame()->GetURL()) == insecureWarningPageURL_
        ) {
            // A bookmark of the warning page gets the address of the page it warns about,
            // so do not give it the warning's title
            bookmarkTitle = "";
        }

        if(window_->title_ != title) {
            window_->title_ = title;
            shared_ptr<Window> window = window_;
            postTask([window]() {
                if(window->state_ == Open) {
                    window->signalTitleChanged_();
                }
            });
        }

        window_->rootWidget_->controlBar()->setPageTitle(bookmarkTitle);
    }

    virtual bool OnCursorChange(
        CefRefPtr<CefBrowser> browser,
        CefCursorHandle cursorHandle,
        cef_cursor_type_t type,
        const CefCursorInfo& customCursorInfo
    ) override {
        BROWSER_EVENT_HANDLER_CHECKS();

        if(window_->state_ != Open) {
            return true;
        }

        int cursor = NormalCursor;
        if(type == CT_HAND) cursor = HandCursor;
        if(type == CT_IBEAM) cursor = TextCursor;

        window_->rootWidget_->browserArea()->setCursor(cursor);
        return true;
    }

    // CefRequestHandler:
    virtual CefRefPtr<CefResourceRequestHandler> GetResourceRequestHandler(
        CefRefPtr<CefBrowser> browser,
        CefRefPtr<CefFrame> frame,
        CefRefPtr<CefRequest> request,
        bool isNavigation,
        bool isDownload,
        const CefString& requestInitiator,
        bool& disableDefaultHandling
    ) override {
        CEF_REQUIRE_IO_THREAD();

        postTask(window_, &Window::updateSecurityStatus_);
        return nullptr;
    }

    virtual bool OnBeforeBrowse(
        CefRefPtr<CefBrowser> browser,
        CefRefPtr<CefFrame> frame,
        CefRefPtr<CefRequest> request,
        bool userGesture,
        bool isRedirect
    ) override {
        BROWSER_EVENT_HANDLER_CHECKS();

        REQUIRE(request);
        string url = request->GetURL();

        // Block local file requests (OnLoadError redirects to error message) if blocking enabled
        if(globals->config->blockFileScheme && isLocalFileRequestURL(url)) {
            return true;
        }

        // Switch the filter off on the sites that the user unblocked (also called for redirects,
        // before Chromium decides on the filter for the page)
        if(globals->config->adblock && window_->state_ == Open && frame->IsMain()) {
            optional<string> site = FilterLists::siteOfURL(url);
            bool enabled = !(site && FilterLists::isSiteUnblocked(*site));
            if(enabled != adblockEnabled_) {
                FilterLists::setEnabledForBrowser(browser, enabled);
                adblockEnabled_ = enabled;
            }
        }

        // Stop unencrypted pages of domains with an invalid certificate (OnLoadError shows the
        // warning page instead), unless the user followed the link on the warning page
        if(window_->state_ == Open && frame->IsMain()) {
            insecureWarningPendingURL_.reset();
            optional<string> domain = extractDomainFromURL(url, "http://");
            if(domain.has_value() && !domainsAllowedOverHTTP.count(*domain)) {
                if(
                    lastCertificateErrorURL_ &&
                    extractDomainFromHTTPSURL(*lastCertificateErrorURL_) == domain
                ) {
                    domainsWithInvalidHTTPS.insert(*domain);
                }
                if(domainsWithInvalidHTTPS.count(*domain)) {
                    if(
                        userGesture &&
                        !insecureWarningPageURL_.empty() &&
                        string(frame->GetURL()) == insecureWarningPageURL_ &&
                        url == insecureWarningTargetURL_
                    ) {
                        INFO_LOG(
                            "Allowing unencrypted pages of domain '", *domain,
                            "' (which has an invalid certificate) by the user's choice until restart"
                        );
                        domainsAllowedOverHTTP.insert(*domain);
                    } else {
                        INFO_LOG(
                            "Domain '", *domain, "' has an invalid certificate, "
                            "showing a warning before loading its unencrypted page"
                        );
                        insecureWarningPendingURL_ = url;
                        return true;
                    }
                }
            }
        }

        return false;
    }

    virtual bool OnCertificateError(
        CefRefPtr<CefBrowser> browser,
        cef_errorcode_t certError,
        const CefString& requestURL,
        CefRefPtr<CefSSLInfo> sslInfo,
        CefRefPtr<CefCallback> callback
    ) override {
        BROWSER_EVENT_HANDLER_CHECKS();

        optional<string> domain = extractDomainFromHTTPSURL(requestURL);
        if(domain.has_value()) {
            if(globals->config->certificateCheckExceptions.count(domain.value())) {
                REQUIRE(callback);
                callback->Continue();
                return true;
            } else {
                INFO_LOG(
                    "Invalid certificate for domain '", domain.value(), "', canceling request. "
                    "To add an exception, use the --certificate-check-exceptions command line option."
                );
            }
        }

        lastCertificateErrorURL_ = string(requestURL);
        return false;
    }

    // CefFindHandler:
    virtual void OnFindResult(
        CefRefPtr<CefBrowser> browser,
        int identifier,
        int count,
        const CefRect& selectionRect,
        int activeMatchOrdinal,
        bool finalUpdate
    ) override {
        BROWSER_EVENT_HANDLER_CHECKS();

        if(window_->state_ == Open && identifier >= lastFindID_) {
            if(count > 0 || finalUpdate) {
                window_->rootWidget_->controlBar()->setFindResult(count > 0);
            }
            lastFindID_ = identifier;
        }
    }

    // CefKeyboardHandler:
    // Backspace navigates back (Shift+Backspace forward) only if the page did not use the key; CEF
    // calls OnKeyEvent only for such keys. Deciding this before the page sees the key, based on
    // focus_on_editable_field, was not reliable: CEF reports a text field that was focused when the
    // page loaded (autofocus) as not editable, and Backspace then left the page instead of deleting a
    // character (upstream issue #54).
    virtual bool OnKeyEvent(
        CefRefPtr<CefBrowser> browser,
        const CefKeyEvent& event,
        CefEventHandle osEvent
    ) override {
        BROWSER_EVENT_HANDLER_CHECKS();

        if(
            window_->state_ == Open &&
            event.type == KEYEVENT_RAWKEYDOWN &&
            event.windows_key_code == -keys::Backspace
        ) {
            window_->navigate(
                (event.modifiers & EVENTFLAG_SHIFT_DOWN) ? 1 : -1
            );
            return true;
        }
        return false;
    }

    // CefDialogHandler:
    virtual bool OnFileDialog(
        CefRefPtr<CefBrowser> browser,
        CefDialogHandler::FileDialogMode mode,
        const CefString& title,
        const CefString& defaultFilePath,
        const vector<CefString>& acceptFilters,
        const vector<CefString>& acceptExtensions,
        const vector<CefString>& acceptDescriptions,
        CefRefPtr<CefFileDialogCallback> callback
    ) override {
        BROWSER_EVENT_HANDLER_CHECKS();
        REQUIRE(callback);

        if(
            window_->state_ != Open ||
            (
                mode != FILE_DIALOG_OPEN &&
                mode != FILE_DIALOG_OPEN_MULTIPLE
            )
        ) {
            callback->Cancel();
            return true;
        }

        if(window_->fileUploadCallback_) {
            WARNING_LOG(
                "Cannot upload in window ", window_->handle_,
                " because the window is already in upload mode"
            );
            callback->Cancel();
            return true;
        }

        REQUIRE(window_->eventHandler_);
        if(window_->eventHandler_->onWindowStartFileUpload(
            window_->handle_
        )) {
            window_->fileUploadCallback_ = callback;
        } else {
            WARNING_LOG(
                "Cannot upload in window ", window_->handle_,
                " because the vice plugin does not allow it"
            );
            callback->Cancel();
        }

        return true;
    }

    // CefContextMenuHandler:
    virtual void OnBeforeContextMenu(
        CefRefPtr<CefBrowser> browser,
        CefRefPtr<CefFrame> frame,
        CefRefPtr<CefContextMenuParams> params,
        CefRefPtr<CefMenuModel> model
    ) override {
        BROWSER_EVENT_HANDLER_CHECKS();
        REQUIRE(model);

        model->Clear();
    }

private:
    shared_ptr<Window> window_;
    CefRefPtr<CefRenderHandler> renderHandler_;
    CefRefPtr<CefDownloadHandler> downloadHandler_;

    int lastFindID_;
    // Whether the filter of ad blocking is on for the next page
    bool adblockEnabled_;
    optional<string> lastCertificateErrorURL_;
    // The unencrypted page stopped by OnBeforeBrowse, for which OnLoadError shows the warning page
    optional<string> insecureWarningPendingURL_;
    // The data URL of the last warning page shown in this window (unique by a random comment),
    // and the URL of the unencrypted page it warns about
    string insecureWarningPageURL_;
    string insecureWarningTargetURL_;
    string certificateErrorPageSignKey_;
    string fileSchemeBlockedPageSignKey_;

    IMPLEMENT_REFCOUNTING(Client);
};

shared_ptr<Window> Window::tryCreate(
    shared_ptr<WindowEventHandler> eventHandler,
    CefRefPtr<CefRequestContext> requestContext,
    uint64_t handle,
    optional<string> uri,
    bool showSoftNavigationButtons
) {
    REQUIRE_UI_THREAD();
    REQUIRE(eventHandler);
    REQUIRE(requestContext);
    REQUIRE(handle);

    INFO_LOG("Creating window ", handle);

    shared_ptr<Window> window = Window::create(CKey());
    window->init_(eventHandler, requestContext, handle, showSoftNavigationButtons);

    CefRefPtr<CefClient> client = new Client(window);

    CefWindowInfo windowInfo;
    windowInfo.SetAsWindowless(kNullWindowHandle);

    CefBrowserSettings browserSettings;
    browserSettings.background_color = (cef_color_t)-1;

    if(!CefBrowserHost::CreateBrowser(
        windowInfo,
        client,
        (uri.has_value() && !uri.value().empty()) ? uri.value() : globals->config->startPage,
        browserSettings,
        nullptr,
        requestContext
    )) {
        WARNING_LOG(
            "Opening CEF browser for window ", handle, " failed, ",
            "aborting window creation"
        );
        window->createFailed_();
        return {};
    }

    window->createSuccessful_();

    return window;
}

Window::Window(CKey, CKey) {}

Window::~Window() {
    REQUIRE(state_ == CleanupComplete);
}

void Window::close() {
    REQUIRE_UI_THREAD();
    REQUIRE(state_ == Open);

    INFO_LOG("Closing window ", handle_);
    state_ = Closed;
    afterClose_();

    // If the browser has been created, we start closing it; otherwise, we defer
    // closing it to Client::OnAfterCreated.
    if(browser_) {
        CefRefPtr<CefBrowser> browser = browser_;
        postTask([browser] {
            browser->GetHost()->CloseBrowser(true);
        });
    }
}

void Window::resize(int width, int height) {
    REQUIRE_UI_THREAD();
    REQUIRE(state_ == Open);

    width = max(min(width, 4096), 64);
    height = max(min(height, 4096), 64);

    if(rootViewport_.width() != width || rootViewport_.height() != height) {
        rootViewport_ = ImageSlice::createImage(width, height);
        rootWidget_->setViewport(rootViewport_);
    }
}

ImageSlice Window::fetchViewImage() {
    REQUIRE_UI_THREAD();
    REQUIRE(state_ == Open);

    imageChanged_ = false;
    return rootViewport_;
}

string Window::fetchTitle() {
    REQUIRE_UI_THREAD();
    REQUIRE(state_ == Open);

    titleChanged_ = false;
    return title_;
}

void Window::navigate(int direction) {
    REQUIRE_UI_THREAD();
    REQUIRE(state_ == Open);
    REQUIRE(direction >= -1 && direction <= 1);

    if(browser_) {
        if(direction == -1) {
            browser_->GoBack();
        }
        if(direction == 0) {
            browser_->Reload();
        }
        if(direction == 1) {
            browser_->GoForward();
        }
    }
}

void Window::navigateToURI(string uri) {
    REQUIRE_UI_THREAD();
    REQUIRE(state_ == Open);

    if(!uri.empty() && browser_) {
        CefRefPtr<CefFrame> frame = browser_->GetMainFrame();
        if(frame) {
            frame->LoadURL(uri);
            rootWidget_->browserArea()->takeFocus();
        }
    }
}

void Window::updateAdblockButton() {
    REQUIRE_UI_THREAD();
    REQUIRE(state_ == Open);

    rootWidget_->controlBar()->updateAdblockButton();
}

void Window::uploadFile(shared_ptr<ViceFileUpload> file) {
    REQUIRE_UI_THREAD();
    REQUIRE(state_ == Open);
    REQUIRE(file);

    REQUIRE(fileUploadCallback_);

    vector<CefString> paths;
    paths.push_back(file->path());

    fileUploadCallback_->Continue(paths);
    fileUploadCallback_ = nullptr;

    // We retain all file uploads until the window cleanup is complete, as we
    // cannot know how long CEF uses them.
    retainedUploads_.push_back(file);
}

void Window::cancelFileUpload() {
    REQUIRE_UI_THREAD();
    REQUIRE(state_ == Open);

    REQUIRE(fileUploadCallback_);
    fileUploadCallback_->Cancel();
    fileUploadCallback_ = nullptr;
}

void Window::sendMouseDownEvent(int x, int y, int button) {
    REQUIRE_UI_THREAD();
    REQUIRE(state_ == Open);

    if(button >= 0 && button <= 2) {
        clampMouseCoords_(x, y);
        rootWidget_->sendMouseDownEvent(x, y, button);
    }
}

void Window::sendMouseUpEvent(int x, int y, int button) {
    REQUIRE_UI_THREAD();
    REQUIRE(state_ == Open);

    if(button >= 0 && button <= 2) {
        clampMouseCoords_(x, y);
        rootWidget_->sendMouseUpEvent(x, y, button);
    }
}

void Window::sendMouseMoveEvent(int x, int y) {
    REQUIRE_UI_THREAD();
    REQUIRE(state_ == Open);

    clampMouseCoords_(x, y);
    rootWidget_->sendMouseMoveEvent(x, y);
}

void Window::sendMouseDoubleClickEvent(int x, int y, int button) {
    REQUIRE_UI_THREAD();
    REQUIRE(state_ == Open);

    if(button == 0) {
        clampMouseCoords_(x, y);
        rootWidget_->sendMouseDoubleClickEvent(x, y);
    }
}

void Window::sendMouseWheelEvent(int x, int y, int dx, int dy) {
    REQUIRE_UI_THREAD();
    REQUIRE(state_ == Open);

    clampMouseCoords_(x, y);
    int delta = max(-180, min(180, -dy));
    rootWidget_->sendMouseWheelEvent(x, y, delta);
}

void Window::sendMouseLeaveEvent(int x, int y) {
    REQUIRE_UI_THREAD();
    REQUIRE(state_ == Open);

    clampMouseCoords_(x, y);
    rootWidget_->sendMouseLeaveEvent(x, y);
}

void Window::sendKeyDownEvent(int key) {
    REQUIRE_UI_THREAD();
    REQUIRE(state_ == Open);

    if(isValidKey(key)) {
        rootWidget_->sendKeyDownEvent(key);
    }
}

void Window::sendKeyUpEvent(int key) {
    REQUIRE_UI_THREAD();
    REQUIRE(state_ == Open);

    if(isValidKey(key)) {
        rootWidget_->sendKeyUpEvent(key);
    }
}

void Window::sendLoseFocusEvent() {
    REQUIRE_UI_THREAD();
    REQUIRE(state_ == Open);

    rootWidget_->sendLoseFocusEvent();
}

void Window::zoomIn() {
    REQUIRE_UI_THREAD();
    REQUIRE(state_ == Open);

    zoomLevel_ = std::clamp(zoomLevel_ + ZoomLevelStep, MinZoomLevel, MaxZoomLevel);
    updateZoom_();
}

void Window::zoomOut() {
    REQUIRE_UI_THREAD();
    REQUIRE(state_ == Open);

    zoomLevel_ = std::clamp(zoomLevel_ - ZoomLevelStep, MinZoomLevel, MaxZoomLevel);
    updateZoom_();
}

void Window::zoomReset() {
    REQUIRE_UI_THREAD();
    REQUIRE(state_ == Open);

    zoomLevel_ = zoomFactorToZoomLevel(globals->config->initialZoom);
    updateZoom_();
}

void Window::onWidgetViewDirty() {
    REQUIRE_UI_THREAD();

    if(state_ != Open) {
        return;
    }

    shared_ptr<Window> self = shared_from_this();
    postTask([self]() {
        if(self->state_ == Open) {
            self->rootWidget_->render();
            self->signalImageChanged_();
        }
    });
}

void Window::onWidgetCursorChanged() {
    REQUIRE_UI_THREAD();

    if(state_ != Open) {
        return;
    }

    shared_ptr<Window> self = shared_from_this();
    postTask([self]() {
        if(self->state_ == Open) {
            int cursor = self->rootWidget_->cursor();
            REQUIRE(cursor >= 0 && cursor < CursorTypeCount);

            REQUIRE(self->eventHandler_);
            self->eventHandler_->onWindowCursorChanged(self->handle_, cursor);
        }
    });
}

void Window::onGlobalHotkeyPressed(GlobalHotkey key) {
    REQUIRE_UI_THREAD();

    if(state_ != Open) {
        return;
    }

    shared_ptr<Window> self = shared_from_this();
    postTask([self, key]() {
        if(self->state_ == Open) {
            if(key == GlobalHotkey::Address) {
                self->rootWidget_->controlBar()->activateAddress();
            }
            if(key == GlobalHotkey::Find) {
                self->rootWidget_->controlBar()->openFindBar();
            }
            if(key == GlobalHotkey::FindNext) {
                self->rootWidget_->controlBar()->findNext();
            }
            if(key == GlobalHotkey::Refresh) {
                self->navigate(0);
            }
            if(key == GlobalHotkey::ZoomIn) {
                self->zoomIn();
            }
            if(key == GlobalHotkey::ZoomOut) {
                self->zoomOut();
            }
            if(key == GlobalHotkey::ZoomReset) {
                self->zoomReset();
            }
        }
    });
}

void Window::onAddressSubmitted(string url) {
    REQUIRE_UI_THREAD();

    if(state_ != Open || !browser_ || url.empty()) {
        return;
    }

    CefRefPtr<CefFrame> frame = browser_->GetMainFrame();
    if(frame) {
        frame->LoadURL(url);
        rootWidget_->browserArea()->takeFocus();
    }
}

void Window::onQualityChanged(size_t idx) {
    REQUIRE_UI_THREAD();

    if(state_ == Open) {
        REQUIRE(eventHandler_);
        eventHandler_->onWindowQualityChanged(handle_, idx);
    }
}

void Window::onPendingDownloadAccepted() {
    REQUIRE_UI_THREAD();

    if(state_ == Open) {
        downloadManager_->acceptPendingDownload();
    }
}

void Window::onFind(string text, bool forward, bool findNext) {
    REQUIRE_UI_THREAD();

    if(state_ == Open && browser_) {
        browser_->GetHost()->Find(text, forward, false, findNext);
    }
}

void Window::onStopFind(bool clearSelection) {
    REQUIRE_UI_THREAD();

    if(state_ == Open && browser_) {
        browser_->GetHost()->StopFinding(clearSelection);
    }
}

void Window::onClipboardButtonPressed() {
    REQUIRE_UI_THREAD();

    if(state_ == Open) {
        REQUIRE(eventHandler_);
        eventHandler_->onWindowClipboardButtonPressed(handle_);
    }
}

void Window::onOpenBookmarksButtonPressed() {
    REQUIRE_UI_THREAD();
    openBrowservicePage_("browservice://bookmarks/", "bookmark");
}

void Window::onAboutButtonPressed() {
    REQUIRE_UI_THREAD();
    openBrowservicePage_(AboutPageURL, "about");
}

void Window::openBrowservicePage_(string pageURL, string pageName) {
    REQUIRE_UI_THREAD();

    if(state_ == Open) {
        bool openPopup = true;
        if(browser_) {
            CefRefPtr<CefFrame> frame = browser_->GetMainFrame();
            if(frame) {
                string url = frame->GetURL();
                if(url == "about:blank" || url.rfind("browservice://", 0) == 0) {
                    openPopup = false;
                }
            }
        }

        if(openPopup) {
            INFO_LOG("The ", pageName, " button was pressed in window ", handle_, ", opening ", pageURL, " in a popup");

            shared_ptr<bool> allowAcceptCall(new bool);
            bool acceptCalled = false;
            bool popupDenied = true;

            auto accept = [&, allowAcceptCall](
                uint64_t newHandle
            ) -> shared_ptr<Window> {
                REQUIRE(*allowAcceptCall);
                REQUIRE(!acceptCalled);
                acceptCalled = true;

                REQUIRE(newHandle);
                REQUIRE(newHandle != handle_);

                INFO_LOG("Creating ", pageName, " popup window ", newHandle);

                shared_ptr<Window> newWindow =
                    Window::tryCreate(eventHandler_, requestContext_, newHandle, pageURL, showSoftNavigationButtons_);

                popupDenied = false;
                return newWindow;
            };

            REQUIRE(eventHandler_);
            *allowAcceptCall = true;
            eventHandler_->onWindowCreatePopupRequest(handle_, accept);
            *allowAcceptCall = false;

            if(popupDenied) {
                WARNING_LOG("Creating ", pageName, " popup window failed because request was denied");
            }
        } else {
            INFO_LOG("The ", pageName, " button was pressed in window ", handle_, ", navigating to ", pageURL);
            navigateToURI(pageURL);
        }
    }
}

void Window::onNavigationButtonPressed(int direction) {
    REQUIRE_UI_THREAD();

    if(state_ == Open) {
        navigate(direction);
    }
}

void Window::onHomeButtonPressed() {
    REQUIRE_UI_THREAD();

    if(state_ == Open) {
        navigateToURI(globals->config->startPage);
    }
}

void Window::onAdblockSiteChanged() {
    REQUIRE_UI_THREAD();

    if(state_ == Open) {
        REQUIRE(eventHandler_);
        eventHandler_->onWindowAdblockSiteChanged(handle_);

        // OnBeforeBrowse switches the filter for the reloaded page.
        if(browser_) {
            browser_->Reload();
        }
    }
}

void Window::onBrowserAreaViewDirty() {
    REQUIRE_UI_THREAD();

    if(state_ == Open) {
        signalImageChanged_();
    }
}

void Window::onPendingDownloadCountChanged(int count) {
    REQUIRE_UI_THREAD();
    rootWidget_->controlBar()->setPendingDownloadCount(count);
}

void Window::onDownloadProgressChanged(vector<int> progress) {
    REQUIRE_UI_THREAD();
    rootWidget_->controlBar()->setDownloadProgress(move(progress));
}

void Window::onDownloadFailed() {
    REQUIRE_UI_THREAD();
    rootWidget_->controlBar()->showDownloadFailed();
}

void Window::onDownloadCompleted(shared_ptr<CompletedDownload> file) {
    REQUIRE_UI_THREAD();

    if(state_ == Open) {
        REQUIRE(eventHandler_);
        eventHandler_->onWindowDownloadCompleted(handle_, file);
    }
}

void Window::init_(shared_ptr<WindowEventHandler> eventHandler, CefRefPtr<CefRequestContext> requestContext, uint64_t handle, bool showSoftNavigationButtons) {
    REQUIRE_UI_THREAD();
    REQUIRE(eventHandler);
    REQUIRE(requestContext);
    REQUIRE(handle);

    handle_ = handle;
    state_ = Open;
    eventHandler_ = eventHandler;
    requestContext_ = requestContext;

    showSoftNavigationButtons_ = showSoftNavigationButtons;

    imageChanged_ = false;

    titleChanged_ = false;
    title_ = "Browservice";

    shared_ptr<Window> self = shared_from_this();

    rootViewport_ = ImageSlice::createImage(800, 600);
    rootWidget_ = RootWidget::create(self, self, self, showSoftNavigationButtons);
    rootWidget_->setViewport(rootViewport_);

    downloadManager_ = DownloadManager::create(self);

    watchdogTimeout_ = Timeout::create(250);

    zoomLevel_ = zoomFactorToZoomLevel(globals->config->initialZoom);
}

void Window::createSuccessful_() {
    REQUIRE_UI_THREAD();

    shared_ptr<Window> self = shared_from_this();

    postTask(self, &Window::watchdog_);

    postTask([self]() {
        if(self->state_ != Open) {
            return;
        }

        REQUIRE(self->eventHandler_);

        optional<pair<vector<string>, size_t>> qualitySelector =
            self->eventHandler_->onWindowQualitySelectorQuery(self->handle_);
        if(qualitySelector) {
            self->rootWidget_->controlBar()->enableQualitySelector(
                move(qualitySelector->first), qualitySelector->second
            );
        }

        if(self->eventHandler_->onWindowNeedsClipboardButtonQuery(
            self->handle_
        )) {
            self->rootWidget_->controlBar()->enableClipboardButton();
        }
    });
}

void Window::createFailed_() {
    REQUIRE_UI_THREAD();

    state_ = CleanupComplete;
    eventHandler_.reset();
}

void Window::afterClose_() {
    REQUIRE_UI_THREAD();
    REQUIRE(state_ == Closed);

    watchdogTimeout_->clear(false);

    if(fileUploadCallback_) {
        fileUploadCallback_->Cancel();
        fileUploadCallback_ = nullptr;
    }
}

// Called every 0.25s for an Open window for various checks.
void Window::watchdog_() {
    REQUIRE_UI_THREAD();

    if(state_ != Open) {
        return;
    }

    // Make sure that security status is not incorrect for extended periods of
    // time just in case our event handlers do not catch all the changes.
    updateSecurityStatus_();

    // Make sure that the zoom level is set correctly. The browser typically
    // resets the zoom during initialization, so we need to initialize it in
    // the watchdog and keep making sure it is set correctly just in case.
    updateZoom_();

    if(!watchdogTimeout_->isActive()) {
        weak_ptr<Window> selfWeak = shared_from_this();
        watchdogTimeout_->set([selfWeak]() {
            if(shared_ptr<Window> self = selfWeak.lock()) {
                self->watchdog_();
            }
        });
    }
}

void Window::updateSecurityStatus_() {
    REQUIRE_UI_THREAD();

    if(state_ != Open) {
        return;
    }

    SecurityStatus securityStatus = SecurityStatus::Insecure;
    if(browser_) {
        CefRefPtr<CefNavigationEntry> nav = browser_->GetHost()->GetVisibleNavigationEntry();
        if(nav) {
            CefRefPtr<CefSSLStatus> sslStatus = nav->GetSSLStatus();
            if(
                sslStatus &&
                sslStatus->IsSecureConnection() &&
                !(sslStatus->GetCertStatus() & ~(
                    // non-error statuses
                    CERT_STATUS_IS_EV |
                    CERT_STATUS_REV_CHECKING_ENABLED |
                    CERT_STATUS_SHA1_SIGNATURE_PRESENT |
                    CERT_STATUS_CT_COMPLIANCE_FAILED
                ))
            ) {
                if(sslStatus->GetContentStatus() == SSL_CONTENT_NORMAL_CONTENT) {
                    securityStatus = SecurityStatus::Secure;
                } else {
                    securityStatus = SecurityStatus::Warning;
                }
            }
        }
    }

    rootWidget_->controlBar()->setSecurityStatus(securityStatus);
}

void Window::updateZoom_() {
    REQUIRE_UI_THREAD();

    if(state_ != Open) {
        return;
    }

    if(browser_) {
        if(std::abs(browser_->GetHost()->GetZoomLevel() - zoomLevel_) > ZoomLevelEpsilon) {
            browser_->GetHost()->SetZoomLevel(zoomLevel_);
        }
    }
}

void Window::clampMouseCoords_(int& x, int& y) {
    x = max(x, -1000);
    y = max(y, -1000);
    x = min(x, rootViewport_.width() + 1000);
    y = min(y, rootViewport_.height() + 1000);
}

void Window::signalImageChanged_() {
    REQUIRE_UI_THREAD();

    if(state_ == Open && !imageChanged_) {
        imageChanged_ = true;

        REQUIRE(eventHandler_);
        eventHandler_->onWindowViewImageChanged(handle_);
    }
}

void Window::signalTitleChanged_() {
    REQUIRE_UI_THREAD();

    if(state_ == Open && !titleChanged_) {
        titleChanged_ = true;

        REQUIRE(eventHandler_);
        eventHandler_->onWindowTitleChanged(handle_);
    }
}

}
