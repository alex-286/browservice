#pragma once

#include "config.hpp"

namespace browservice {

class TextRenderContext;
class XWindow;

class Globals {
SHARED_ONLY_CLASS(Globals);
public:
    Globals(CKey, shared_ptr<Config> config);

    const shared_ptr<Config> config;
    const PathStr dotDirPath;

    // Chromium's data in incognito mode (no --data-dir): a folder per Chromium major version in
    // the dot directory's "cef" folder, for example ~/.browservice/cef/chromium158, so that
    // releases with different Chromium versions never read each other's data. An older Chromium
    // can crash on data that a newer one has written.
    const PathStr incognitoCachePath;

    const shared_ptr<TextRenderContext> textRenderContext;
};

extern shared_ptr<Globals> globals;

}
