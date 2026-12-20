#include "about.hpp"
#include "filter_lists.hpp"
#include "globals.hpp"
#include "server.hpp"
#include "scheme.hpp"
#include "vice.hpp"
#include "xvfb.hpp"

#include <csignal>
#include <cstdlib>

#include "include/wrapper/cef_closure_task.h"
#include "include/base/cef_callback.h"
#include "include/base/cef_compiler_specific.h"
#include "include/cef_app.h"

#ifdef _WIN32
#include <windows.h>
#include <shellapi.h>
#include "include/cef_sandbox_win.h"
#else
#include <X11/Xlib.h>
#endif

namespace browservice {

namespace {

bool cefQuitMessageLoopCalled = false;

// Chromium switches whose values are comma-separated feature lists. CEF sets its own
// --disable-features list (features that crash or break CEF) before
// OnBeforeCommandLineProcessing, so for these switches Browservice adds to the current list
// instead of replacing it.
bool isFeatureListSwitch(const string& name) {
    return
        name == "enable-features" || name == "disable-features" ||
        name == "enable-blink-features" || name == "disable-blink-features";
}

void addToFeatureList(CefRefPtr<CefCommandLine> commandLine, const string& name, const string& features) {
    vector<string> list;
    auto add = [&](const string& str) {
        size_t start = 0;
        while(start <= str.size()) {
            size_t end = str.find(',', start);
            if(end == string::npos) {
                end = str.size();
            }
            string item = str.substr(start, end - start);
            if(!item.empty() && find(list.begin(), list.end(), item) == list.end()) {
                list.push_back(item);
            }
            start = end + 1;
        }
    };
    add(commandLine->GetSwitchValue(name).ToString());
    add(features);

    string value;
    for(const string& item : list) {
        if(!value.empty()) {
            value += ',';
        }
        value += item;
    }
    commandLine->RemoveSwitch(name);
    commandLine->AppendSwitchWithValue(name, value);
}

class AppServerEventHandler : public ServerEventHandler {
SHARED_ONLY_CLASS(AppServerEventHandler);
public:
    AppServerEventHandler(CKey) {}

    virtual void onServerShutdownComplete() override {
        INFO_LOG("Quitting CEF message loop");
        cefQuitMessageLoopCalled = true;
        CefQuitMessageLoop();
    }
};

class App :
    public CefApp,
    public CefBrowserProcessHandler
{
public:
    App() {
        initialized_ = false;
    }

    void initialize(shared_ptr<ViceContext> viceCtx, CefRequestContextSettings requestContextSettings) {
        REQUIRE(!initialized_);

        initialized_ = true;
        requestContextSettings_ = requestContextSettings;
        serverEventHandler_ = AppServerEventHandler::create();
        shutdown_ = false;
        viceCtx_ = viceCtx;
    }

    void shutdown() {
        REQUIRE_UI_THREAD();
        REQUIRE(initialized_);

        if(filterLists_) {
            filterLists_->shutdown();
            filterLists_.reset();
        }

        if(server_) {
            server_->shutdown();
        } else {
            shutdown_ = true;
        }
    }

    // CefApp (may be used with initialized_ = false in other processes):
    virtual CefRefPtr<CefBrowserProcessHandler> GetBrowserProcessHandler() override {
        return this;
    }
    virtual void OnBeforeCommandLineProcessing(
        const CefString& processType,
        CefRefPtr<CefCommandLine> commandLine
    ) override {
        if(!initialized_) {
            return;
        }

        commandLine->AppendSwitch("disable-smooth-scrolling");

        // On Linux, use ANGLE/SwiftShader by maximize compatibility. On Windows, the Chromium
        // default should be reliable.
#ifndef _WIN32
        commandLine->AppendSwitchWithValue("use-gl", "angle");
        commandLine->AppendSwitchWithValue("use-angle", "swiftshader");
#endif

        // Skip Chromium's on-device AI model performance check: 3 minutes after startup it
        // launches the on-device model service to benchmark the GPU, which aborts on headless
        // servers and leaves a core dump. Browservice renders in software anyway, so report the
        // GPU as blocked, as Chrome for Testing does (8 = kGpuBlocked in Chromium's
        // OnDeviceModelPerformanceClass). --chromium-args can override this.
        commandLine->AppendSwitchWithValue("optimization-guide-performance-class", "8");

        // Turn off FedCM, the browser's own "Sign in with Google" prompt. When a site uses it
        // (cnn.com, nytimes.com, booking.com) and the user is not signed in to the provider,
        // Chromium 158 shows a failure dialog in IdentityDialogController::TrySetAccountView, which
        // dereferences a null pointer under CEF and crashes the whole browser process. Without
        // FedCM, sites fall back to their pop-up or redirect sign-in.
        addToFeatureList(commandLine, "disable-features", "FedCm");

        // Turn off HTTPS-First balanced mode. Chromium still tries http:// pages over https://
        // first, but when that fails, this mode stops the page to ask the user, and CEF cannot
        // show that question: the page just fails with ERR_BLOCKED_BY_CLIENT. Instead, Browservice
        // shows its own warning page when the https:// attempt failed because of an invalid
        // certificate (see Window::Client::OnBeforeBrowse).
        addToFeatureList(commandLine, "disable-features", "HttpsFirstBalancedMode");

        // Every animation frame is an image for the client, which old computers and slow links
        // pay for; pages that honor prefers-reduced-motion skip decorative animations.
        if(globals->config->reducedMotion) {
            commandLine->AppendSwitch("force-prefers-reduced-motion");
        }

        // Chromium indexes new filter lists for ad blocking only once it considers its startup
        // complete, which is after the first page has loaded, so that page would not be
        // filtered. Browservice opens no page before a client connects, so let the startup be
        // complete at the first idle moment instead.
        if(globals->config->adblock) {
            addToFeatureList(
                commandLine, "enable-features",
                "ImprovedStartupBestEffortDelay:StartupDelayVisibleTabTimeout/0s"
            );
        }

        for(const pair<string, optional<string>>& arg : globals->config->chromiumArgs) {
            if(arg.second && isFeatureListSwitch(arg.first)) {
                addToFeatureList(commandLine, arg.first, *arg.second);
            } else if(arg.second) {
                commandLine->AppendSwitchWithValue(arg.first, *arg.second);
            } else {
                commandLine->AppendSwitch(arg.first);
            }
        }
    }
    virtual void OnRegisterCustomSchemes(CefRawPtr<CefSchemeRegistrar> registrar) {
        registrar->AddCustomScheme(
            "browservice",
            CEF_SCHEME_OPTION_STANDARD | CEF_SCHEME_OPTION_LOCAL | CEF_SCHEME_OPTION_DISPLAY_ISOLATED
        );
    }

    // CefBrowserProcessHandler (may be used with initialized_ = false in other processes):
    virtual void OnRegisterCustomPreferences(
        cef_preferences_type_t type,
        CefRawPtr<CefPreferenceRegistrar> registrar
    ) override {
        if(!initialized_) {
            return;
        }

        if(type == CEF_PREFERENCES_TYPE_GLOBAL) {
            FilterLists::registerPreference(registrar);
        }
    }
    virtual void OnContextInitialized() override {
        if(!initialized_) {
            return;
        }

        REQUIRE_UI_THREAD();
        REQUIRE(!server_);

        if(!globals->config->adblock) {
            FilterLists::clearPreference();
        } else if(!shutdown_) {
            filterLists_ = FilterLists::create(globals->config->adblockLists);
            filterLists_->start();
        }

        CefRefPtr<BrowserviceSchemeHandlerFactory> schemeHandlerFactory = new BrowserviceSchemeHandlerFactory();
        CefRegisterSchemeHandlerFactory("browservice", "", schemeHandlerFactory);

        CefRefPtr<CefRequestContext> requestContext = CefRequestContext::CreateContext(requestContextSettings_, nullptr);
        REQUIRE(requestContext);

        // CefRegisterSchemeHandlerFactory only registers with the global request context, but
        // the browsers use this one; without this, browservice:// pages (bookmarks, about) fail
        // with ERR_UNKNOWN_URL_SCHEME on CEF 158.
        REQUIRE(requestContext->RegisterSchemeHandlerFactory("browservice", "", schemeHandlerFactory));

        server_ = Server::create(serverEventHandler_, viceCtx_, requestContext);
        viceCtx_.reset();
        if(shutdown_) {
            server_->shutdown();
        }
    }
    virtual bool OnAlreadyRunningAppRelaunch(
        CefRefPtr<CefCommandLine> commandLine,
        const CefString& currentDirectory
    ) override {
        // Prevent default action.
        return true;
    }

private:
    bool initialized_;
    shared_ptr<FilterLists> filterLists_;
    shared_ptr<Server> server_;
    CefRequestContextSettings requestContextSettings_;
    shared_ptr<AppServerEventHandler> serverEventHandler_;
    bool shutdown_;
    shared_ptr<ViceContext> viceCtx_;

    IMPLEMENT_REFCOUNTING(App);
};

CefRefPtr<App> app;
atomic<bool> termSignalReceived = false;

#ifdef _WIN32
BOOL WINAPI handleTermSignal(DWORD dwCtrlType) {
    INFO_LOG("Got control signal ", dwCtrlType, ", initiating shutdown");
    termSignalReceived.store(true);
    return TRUE;
}
#else
void handleTermSignal(int signalID) {
    INFO_LOG("Got signal ", signalID, ", initiating shutdown");
    termSignalReceived.store(true);
}
#endif

void registerTermSignalHandler() {
#ifdef _WIN32
    REQUIRE(SetConsoleCtrlHandler(handleTermSignal, TRUE));
#else
    signal(SIGINT, handleTermSignal);
    signal(SIGTERM, handleTermSignal);
#endif
}

void pollTermSignal() {
    REQUIRE_UI_THREAD();

    if(app) {
        if(termSignalReceived.load()) {
            app->shutdown();
        } else {
            CefPostDelayedTask(TID_UI, base::BindOnce(pollTermSignal), 200);
        }
    }
}

}

}

#ifdef _WIN32
extern "C" CEF_BOOTSTRAP_EXPORT int RunConsoleMain(int, char*[], void* sandboxInfo, cef_version_info_t* versionInfo) {
    using namespace browservice;

    LPWSTR commandLineString = GetCommandLineW();
    if(commandLineString == nullptr) {
        cerr << "ERROR: Reading command line failed\n";
        return 1;
    }
    int argc = 0;
    wchar_t** argv = CommandLineToArgvW(commandLineString, &argc);
    if(argv == nullptr) {
        cerr << "ERROR: Reading command line failed\n";
        return 1;
    }

    CefMainArgs mainArgs(GetModuleHandle(nullptr));
#else
// Like CEF's sample applications, main() must not have a stack protector: the zygote changes the
// stack canary of forked subprocesses (--change-stack-guard-on-fork), so a subprocess returning
// from CefExecuteProcess through this frame would abort with "stack smashing detected".
NO_STACK_PROTECTOR
int main(int argc, char* argv[]) {
    using namespace browservice;

    void* sandboxInfo = nullptr;

    CefMainArgs mainArgs(argc, argv);
#endif

    app = new App();

    int exitCode = CefExecuteProcess(mainArgs, app, sandboxInfo);
    if(exitCode >= 0) {
        return exitCode;
    }

    registerTermSignalHandler();

    shared_ptr<Config> config = Config::read(argc, argv);
    if(!config) {
        return 1;
    }

    INFO_LOG(browserviceVersionString());

    initBrowserFontRenderMode(config->browserFontRenderMode);

    INFO_LOG("Loading vice plugin ", config->vicePlugin);
    shared_ptr<VicePlugin> vicePlugin = VicePlugin::load(config->vicePlugin);
    if(!vicePlugin) {
        cerr << "ERROR: Loading vice plugin " << config->vicePlugin << " failed\n";
        return 1;
    }

    initAboutPage(vicePlugin->getVersionString(), vicePlugin->getCreditsString());

    INFO_LOG("Initializing vice plugin ", config->vicePlugin);
    shared_ptr<ViceContext> viceCtx =
        ViceContext::init(vicePlugin, config->viceOpts);
    if(!viceCtx) {
        return 1;
    }

    vicePlugin.reset();

#ifndef _WIN32
    shared_ptr<Xvfb> xvfb;
    if(config->useDedicatedXvfb) {
        xvfb = Xvfb::create();
        xvfb->setupEnv();
    }
#endif

    globals = Globals::create(config);

    if(!termSignalReceived.load()) {
#ifndef _WIN32
        // Ignore non-fatal X errors
        XSetErrorHandler([](Display*, XErrorEvent*) { return 0; });
        XSetIOErrorHandler([](Display*) { return 0; });
#endif

        CefSettings settings;
        settings.windowless_rendering_enabled = true;
        settings.command_line_args_disabled = true;
        CefString(&settings.user_agent).FromString(globals->config->userAgent);

        CefRequestContextSettings requestContextSettings;
        requestContextSettings.persist_session_cookies = settings.persist_session_cookies;
        requestContextSettings.accept_language_list = settings.accept_language_list;
        requestContextSettings.cookieable_schemes_list = settings.cookieable_schemes_list;
        requestContextSettings.cookieable_schemes_exclude_defaults = settings.cookieable_schemes_exclude_defaults;

        if(globals->config->dataDir.empty()) {
            // Incognito mode.
            const PathStr& rootCachePath = globals->incognitoCachePath;
            INFO_LOG("Chromium data directory (incognito mode): ", rootCachePath);
#ifdef _WIN32
            CefString(&settings.root_cache_path).FromWString(rootCachePath);
            CefString(&settings.cache_path).FromWString(rootCachePath);
#else
            CefString(&settings.root_cache_path).FromString(rootCachePath);
            CefString(&settings.cache_path).FromString(rootCachePath);
#endif
            CefString(&requestContextSettings.cache_path).clear();
        } else {
            // Data dir specified by user.
            CefString(&settings.root_cache_path).FromString(globals->config->dataDir);
            CefString(&settings.cache_path).FromString(globals->config->dataDir);
            CefString(&requestContextSettings.cache_path).FromString(globals->config->dataDir);
        }

        app->initialize(viceCtx, requestContextSettings);
        viceCtx.reset();

        if(!CefInitialize(mainArgs, settings, app, sandboxInfo)) {
            if(CefGetExitCode() == CEF_RESULT_CODE_NORMAL_EXIT_PROCESS_NOTIFIED) {
                PANIC(
                    "Another Browservice instance is running. Close that instance or specify "
                    "different data directory using --data-dir for each instance to support "
                    "concurrent instances."
                );
            } else {
                PANIC("Initializing CEF failed (CEF exit code ", (int)CefGetExitCode(), ")");
            }
        }

        enablePanicUsingCEFFatalError();

        // Re-register termination handlers as CEF initialization may have
        // interfered with the previous registrations
        registerTermSignalHandler();

        CefPostTask(TID_UI, base::BindOnce(pollTermSignal));

        setRequireUIThreadEnabled(true);
        CefRunMessageLoop();
        setRequireUIThreadEnabled(false);

        REQUIRE(cefQuitMessageLoopCalled);

        CefShutdown();

        app = nullptr;
    }

    globals.reset();

#ifndef _WIN32
    xvfb.reset();
#endif

    return 0;
}
