#include "about.hpp"

#include "config.hpp"
#include "credits.hpp"

#include "include/cef_version.h"

namespace browservice {

const char* AboutPageURL = "browservice://about/";

namespace {

// Allocated once and never freed, to avoid a destructor running at exit while CEF threads may
// still read it.
string* aboutPageHTML = nullptr;

string link(const string& url) {
    string escaped = htmlEscapeString(url);
    return "<a href=\"" + escaped + "\">" + escaped + "</a>";
}

string tableRow(const string& name, const string& value) {
    return
        "<tr><td style=\"padding-right:16px;\">" + htmlEscapeString(name) + "</td>"
        "<td>" + value + "</td></tr>\n";
}

}

void initAboutPage(string vicePluginVersion, string vicePluginCredits) {
    REQUIRE(aboutPageHTML == nullptr);

    string cefVersion = CEF_VERSION;
    size_t chromiumPos = cefVersion.find("+chromium-");
    if(chromiumPos != string::npos) {
        cefVersion = cefVersion.substr(0, chromiumPos);
    }
    string chromiumVersion =
        toString(CHROME_VERSION_MAJOR) + "." + toString(CHROME_VERSION_MINOR) + "." +
        toString(CHROME_VERSION_BUILD) + "." + toString(CHROME_VERSION_PATCH);

    string page =
        "<!DOCTYPE html>\n<html lang=\"en\"><head><meta charset=\"UTF-8\">"
        "<title>About Browservice</title></head><body>\n"
        "<h1>Browservice " + htmlEscapeString(BrowserviceVersion) + "</h1>\n"
        "<p>This is the " + htmlEscapeString(BrowserviceFork) + " of Browservice. "
        "Source code, releases and issues: " + link(BrowserviceSourceURL) + "</p>\n"
        "<p>The original Browservice by Topi Talvitie is no longer maintained: " +
        link("https://github.com/ttalvitie/browservice") + "</p>\n"
        "<table>\n" +
        tableRow("Browservice", htmlEscapeString(BrowserviceVersion)) +
        tableRow("Vice plugin", htmlEscapeString(vicePluginVersion)) +
        tableRow("CEF", htmlEscapeString(cefVersion)) +
        tableRow("Chromium", htmlEscapeString(chromiumVersion)) +
        "</table>\n"
        "<h2>Credits</h2>\n"
        "<pre style=\"white-space:pre-wrap;\">" + htmlEscapeString(credits) + "</pre>\n";
    if(!vicePluginCredits.empty()) {
        page +=
            "<h2>Credits for the vice plugin</h2>\n"
            "<pre style=\"white-space:pre-wrap;\">" + htmlEscapeString(vicePluginCredits) + "</pre>\n";
    }
    page += "</body></html>\n";

    aboutPageHTML = new string(move(page));
}

const string& getAboutPageHTML() {
    REQUIRE(aboutPageHTML != nullptr);
    return *aboutPageHTML;
}

}
