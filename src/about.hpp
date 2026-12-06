#pragma once

#include "common.hpp"

namespace browservice {

// URL of the page opened by the "About" button of the control bar.
extern const char* AboutPageURL;

// Builds the about page (versions, fork, source code and credits). Call once in the main thread
// before CEF is initialized; the vice plugin strings come from VicePlugin::getVersionString and
// VicePlugin::getCreditsString.
void initAboutPage(string vicePluginVersion, string vicePluginCredits);

// Returns the HTML of the about page. Safe to call from any thread after initAboutPage.
const string& getAboutPageHTML();

}
