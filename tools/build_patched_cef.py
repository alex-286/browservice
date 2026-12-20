import os
import platform
import shutil
import subprocess
import sys
import urllib.request
from base64 import b64encode

DEFAULT_BRANCH = "8127"
DEFAULT_COMMIT = "8900448"

# Created at the end of the file.
PATCHER_SCRIPT = None

def fail(msg):
    print("FAIL: " + msg, file=sys.stderr)
    sys.exit(1)

def log(msg):
    print("--- " + msg, file=sys.stderr)

USAGE = """\
Usage: python build_patched_cef.py [--resume] [--check-only] <build directory> <output file> <architecture> [<branch> <commit>]

  --resume      Continue in an existing build directory (e.g. after --check-only, an interrupted
                build or a changed patch) instead of starting from scratch. Keeps the checkout and
                the build outputs; the Browservice patches are re-applied to the original files.
                Needs a completed checkout: an interrupted checkout must start over.
  --check-only  Check out CEF and Chromium, apply the Browservice patches and compile only the
                patched source files, then stop. Takes a fraction of the full build time and
                catches patches that no longer fit the Chromium version. Continue with --resume.
                No output file is written."""

def run():
    flags = [arg for arg in sys.argv[1:] if arg.startswith("--")]
    args = [arg for arg in sys.argv[1:] if not arg.startswith("--")]
    for flag in flags:
        if flag not in ["--resume", "--check-only"]:
            fail(f"Unknown option '{flag}'\n" + USAGE)
    resume = "--resume" in flags
    check_only = "--check-only" in flags

    if len(args) not in [3, 5]:
        fail(USAGE)

    build_dir = args[0]
    output_path = args[1]
    arch = args[2]

    branch = DEFAULT_BRANCH
    commit = DEFAULT_COMMIT
    if len(args) > 3:
        branch = args[3]
        commit = args[4]

    for (name, value, chars, length) in [("branch", branch, "0123456789", 4), ("commit", commit, "0123456789abcdef", 7)]:
        for c in value:
            if c not in chars:
                fail(f"Only characters '{chars}' are allowed in the {name} argument")
                sys.exit()
        if len(value) != length:
            fail(f"The length of the '{name}' argument must be {length}")

    build_dir = os.path.abspath(build_dir)

    resuming = resume and os.path.isdir(build_dir)
    if os.path.exists(build_dir) and not resuming:
        fail(f"Given build dir path '{build_dir}' already exists (use --resume to continue in it)")
    if len(build_dir) > 20:
        fail(f"Given build dir path '{build_dir}' is longer than 20 characters, which may cause issues")

    if not check_only:
        if os.path.exists(output_path):
            fail(f"Given output file path '{output_path}' already exists")
        output_path_parent = os.path.dirname(output_path)
        if output_path_parent == "":
            output_path_parent = "."
        if not os.path.isdir(output_path_parent):
            fail(f"The parent path '{output_path_parent}' of given output file path '{output_path}' is not a directory")

    os_type = platform.system()
    if os_type not in ["Windows", "Linux"]:
        fail(f"Platform '{os_type}' not supported")

    supported_archs = ["windows32", "windows64"] if os_type == "Windows" else ["x86_64", "armhf", "aarch64"]
    if arch not in supported_archs:
        fail(f"Architecture '{arch}' not supported (supported values: {', '.join(supported_archs)})")

    automate_git_path = os.path.join(build_dir, "automate-git.py")
    if resuming:
        # automate-git.py --no-chromium-history syncs the Chromium dependencies only in a new
        # checkout, so an interrupted checkout cannot be continued.
        if not os.path.exists(os.path.join(build_dir, ".browservice-checkout-complete")):
            fail(f"The checkout in build dir '{build_dir}' was not completed, so it cannot be resumed; delete the build dir and start over")
        log(f"Resuming in existing build dir '{build_dir}'")
    else:
        log(f"Creating build dir '{build_dir}'")
        os.mkdir(build_dir)
    if resuming and os.path.exists(automate_git_path):
        log(f"Using the CEF automate-git.py downloaded earlier: '{automate_git_path}'")
    else:
        log(f"Downloading CEF automate-git.py to '{automate_git_path}'")
        urllib.request.urlretrieve("https://bitbucket.org/chromiumembedded/cef/raw/master/tools/automate/automate-git.py", automate_git_path)

    patcher_path = os.path.join(build_dir, "browservice_cef_patcher.py")
    log(f"Installing script for applying Browservice-specific CEF/Chromium patches to '{patcher_path}'")
    with open(patcher_path, "w") as fp:
        fp.write(PATCHER_SCRIPT)

    patched_automate_git_path = os.path.join(build_dir, "patched-automate-git.py")
    log(f"Creating patched automate-git.py script '{patched_automate_git_path}' that will apply browservice_cef_patcher.py before building CEF")
    with open(automate_git_path) as fp:
        automate_git_script = fp.read()
    # The patches are applied after CEF has generated the build files and right before the build;
    # check_only_compile() then stops automate-git.py after compiling the patched files if
    # BROWSERVICE_CHECK_ONLY=1.
    patched_automate_git_script = automate_git_script.replace(
        "  # Build using autoninja for automatic `-j (#cores)` configuration.",
        "  import browservice_cef_patcher; browservice_cef_patcher.run(cef_src_dir)\n"
        "  browservice_cef_patcher.check_only_compile(run, chromium_src_dir, os.path.join('out', get_build_directory_name(False)))\n\n"
        "  # Build using autoninja for automatic `-j (#cores)` configuration."
    )
    if patched_automate_git_script == automate_git_script:
        fail("Patching automate-git.py script failed")
    # gclient fetches the Chromium dependencies with one job per CPU (at least 8), which on a
    # machine with many cores makes chromium.googlesource.com reject requests with HTTP 429 (too
    # many requests). Limit the parallel fetches (BROWSERVICE_GCLIENT_JOBS, default 8).
    sync_call = 'run("gclient sync %s" % sync_args, chromium_dir)'
    if patched_automate_git_script.count(sync_call) != 1:
        fail("Patching automate-git.py script failed (gclient sync call not found)")
    patched_automate_git_script = patched_automate_git_script.replace(
        sync_call,
        'run("gclient sync --jobs=%s %s" % (os.environ.get("BROWSERVICE_GCLIENT_JOBS", "8"), sync_args), chromium_dir)'
    )
    with open(patched_automate_git_path, "w") as fp:
        fp.write(patched_automate_git_script)

    cmd = [
        sys.executable,
        patched_automate_git_path,
        "--download-dir=" + build_dir,
        "--branch=" + branch,
        "--checkout=" + commit,
        "--build-target=cefsimple",
        "--no-debug-build",
        "--no-chromium-history"
    ]
    if resuming:
        # Keep the checkout and the outputs; build even though the checkout did not change.
        cmd.append("--force-build")
    else:
        cmd.append("--force-clean")
    env = {
        "CEF_ARCHIVE_FORMAT": "tar.bz2",
        "BROWSERVICE_CHECK_ONLY": "1" if check_only else "0"
    }

    if os_type == "Windows":
        if arch == "windows64":
            cmd.append("--x64-build")
        cmd.append("--with-pgo-profiles")
        env["GN_DEFINES"] = "is_official_build=true"
        env["GYP_MSVS_VERSION"] = "2026"
    elif os_type == "Linux":
        if arch == "x86_64":
            cmd.append("--x64-build")
            cmd.append("--with-pgo-profiles")
            env["GN_DEFINES"] = "is_official_build=true use_sysroot=true symbol_level=1 is_cfi=false"
        elif arch == "armhf":
            cmd.append("--arm-build")
            env["GN_DEFINES"] = "is_official_build=true use_sysroot=true symbol_level=1 is_cfi=false use_thin_lto=false chrome_pgo_phase=0 use_vaapi=false"
            env["CEF_INSTALL_SYSROOT"] = "arm"
        elif arch == "aarch64":
            cmd.append("--arm64-build")
            env["GN_DEFINES"] = "is_official_build=true use_sysroot=true symbol_level=1 is_cfi=false use_thin_lto=false chrome_pgo_phase=0"
            env["CEF_INSTALL_SYSROOT"] = "arm64"
        else:
            assert False
    else:
        assert False

    log(f"Building CEF using command {cmd} and environment variables {env}")
    subprocess.check_call(cmd, env={**os.environ, **env})

    if check_only:
        log("Check successful: the Browservice patches apply and the patched files compile")
        log(f"Continue with the full build using --resume and the same build dir '{build_dir}'")
        return 0

    binary_distrib_dir = os.path.join(build_dir, "chromium", "src", "cef", "binary_distrib")
    log(f"Build successful, locating output file in '{binary_distrib_dir}'")
    output_filename_matches = []
    for filename in os.listdir(binary_distrib_dir):
        if not filename.startswith("cef_binary"): continue
        if not filename.endswith(".tar.bz2"): continue
        if "release_symbols" in filename: continue
        if f"+g{commit}+" not in filename: continue
        if filename.endswith("_docs.tar.bz2"): continue
        if not os.path.isfile(os.path.join(binary_distrib_dir, filename)): continue
        output_filename_matches.append(filename)
    if len(output_filename_matches) != 1:
        fail(f"Could not find exactly one output filename matching criteria in directory '{binary_distrib_dir}', found matches: {output_filename_matches}")

    output_src_path = os.path.join(binary_distrib_dir, output_filename_matches[0])
    log(f"Copying output file from '{output_src_path}' to '{output_path}'")
    shutil.copyfile(output_src_path, output_path)

    log(f"CEF built successfully, output saved in '{output_path}'")
    log(f"NOTE: The build directory '{build_dir}' was not removed!")
    log("Success")
    return 0

CLIPBOARD_IMPLEMENTATION_H_CODE = b"""\
// Native clipboard implementation replaced by Browservice non-backed clipboard; see .cc file.
"""

CLIPBOARD_IMPLEMENTATION_CC_CODE = b"""\
// Native clipboard implementation replaced by Browservice non-backed clipboard.
//
// The clipboard only holds plain text, which Browservice exchanges with the client through the
// exported cef_chromiumBrowserviceClipboard* functions. Written for the callback-based
// ui::Clipboard interface of Chromium 158; the callbacks run synchronously, like in Chromium's
// own in-memory ClipboardNonBacked.

#ifdef UNSAFE_BUFFERS_BUILD
// The exported C functions copy raw C strings.
#pragma allow_unsafe_buffers
#endif

#include <cstddef>
#include <cstdint>
#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "ui/base/clipboard/clipboard.h"
#include "ui/base/clipboard/clipboard_constants.h"
#include "base/strings/utf_string_conversions.h"
#include "build/build_config.h"
#include "url/gurl.h"

namespace {
    // Heap-allocated and never destroyed, so that there are no exit-time destructors.
    std::mutex& browserviceClipboardMutex() {
        static std::mutex* mutex = new std::mutex();
        return *mutex;
    }
    // Only accessed with browserviceClipboardMutex() locked.
    std::string* browserviceClipboardText;
    uint64_t browserviceClipboardSeqNum;

    std::string& browserviceClipboardTextLocked() {
        if(browserviceClipboardText == nullptr) {
            browserviceClipboardText = new std::string;
        }
        return *browserviceClipboardText;
    }
    std::string browserviceClipboardGetText() {
        std::lock_guard<std::mutex> lock(browserviceClipboardMutex());
        return browserviceClipboardTextLocked();
    }
    void browserviceClipboardSetText(std::string_view text) {
        std::lock_guard<std::mutex> lock(browserviceClipboardMutex());
        browserviceClipboardTextLocked().assign(text.begin(), text.end());
        ++browserviceClipboardSeqNum;
    }
}

#if BUILDFLAG(IS_WIN)
#define BROWSERVICE_EXPORT __declspec(dllexport)
#else
#define BROWSERVICE_EXPORT __attribute__((visibility("default")))
#endif

BROWSERVICE_EXPORT extern "C" char* cef_chromiumBrowserviceClipboardPaste() {
    std::string text = browserviceClipboardGetText();
    char* str = new char[text.size() + 1];
    std::copy(text.c_str(), text.c_str() + text.size() + 1, str);
    return str;
}
BROWSERVICE_EXPORT extern "C" void cef_chromiumBrowserviceClipboardFreePasteResult(char* str) {
    delete [] str;
}
BROWSERVICE_EXPORT extern "C" void cef_chromiumBrowserviceClipboardCopy(const char* str) {
    browserviceClipboardSetText(str);
}

namespace ui {

class ClipboardBrowservice : public Clipboard {
public:
    ClipboardBrowservice(const ClipboardBrowservice&) = delete;
    ClipboardBrowservice& operator=(const ClipboardBrowservice&) = delete;

private:
    mutable struct {
        uint64_t sequence_number;
        ClipboardSequenceNumberToken token;
    } clipboard_sequence_;

    ClipboardBrowservice() {}
    ~ClipboardBrowservice() override {}

    void OnPreShutdown() override {}
    void GetSource(ClipboardBuffer buffer, GetSourceCallback callback) const override {
        std::move(callback).Run(std::nullopt);
    }
    const ClipboardSequenceNumberToken& GetSequenceNumber(ClipboardBuffer buffer) const override {
        uint64_t sequence_number;
        {
            std::lock_guard<std::mutex> lock(browserviceClipboardMutex());
            sequence_number = browserviceClipboardSeqNum;
        }
        if(sequence_number != clipboard_sequence_.sequence_number) {
            clipboard_sequence_ = {sequence_number, ClipboardSequenceNumberToken()};
        }
        return clipboard_sequence_.token;
    }
    void GetStandardFormats(ClipboardBuffer buffer, const std::optional<DataTransferEndpoint>& data_dst, GetStandardFormatsCallback callback) const override {
        std::vector<std::u16string> types;
        types.push_back(kMimeTypePlainText16);
        std::move(callback).Run(std::move(types));
    }
    void GetAllAvailableFormats(ClipboardBuffer buffer, const std::optional<DataTransferEndpoint>& data_dst, base::OnceCallback<void(base::flat_set<ClipboardFormatType>)> callback) const override {
        base::flat_set<ClipboardFormatType> formats;
        formats.insert(ClipboardFormatType::PlainTextType());
        std::move(callback).Run(std::move(formats));
    }
    void Clear(ClipboardBuffer buffer) override {
        browserviceClipboardSetText("");
    }
    void ReadAvailableTypes(ClipboardBuffer buffer, const std::optional<DataTransferEndpoint>& data_dst, ReadAvailableTypesCallback callback) const override {
        GetStandardFormats(buffer, data_dst, std::move(callback));
    }
    void ReadText(ClipboardBuffer buffer, const std::optional<DataTransferEndpoint>& data_dst, ReadTextCallback callback) const override {
        std::move(callback).Run(base::UTF8ToUTF16(browserviceClipboardGetText()));
    }
    void ReadAsciiText(ClipboardBuffer buffer, const std::optional<DataTransferEndpoint>& data_dst, ReadAsciiTextCallback callback) const override {
        std::move(callback).Run(browserviceClipboardGetText());
    }
    void ReadHTML(ClipboardBuffer buffer, const std::optional<DataTransferEndpoint>& data_dst, ReadHtmlCallback callback) const override {
        std::move(callback).Run(std::u16string(), GURL(), 0, 0);
    }
    void ReadSvg(ClipboardBuffer buffer, const std::optional<DataTransferEndpoint>& data_dst, ReadSvgCallback callback) const override {
        std::move(callback).Run(std::u16string());
    }
    void ReadRTF(ClipboardBuffer buffer, const std::optional<DataTransferEndpoint>& data_dst, ReadRTFCallback callback) const override {
        std::move(callback).Run(std::string());
    }
    void ReadPng(ClipboardBuffer buffer, const std::optional<DataTransferEndpoint>& data_dst, ReadPngCallback callback) const override {
        std::move(callback).Run(std::vector<uint8_t>());
    }
    void ReadDataTransferCustomData(ClipboardBuffer buffer, const std::u16string& type, const std::optional<DataTransferEndpoint>& data_dst, ReadDataTransferCustomDataCallback callback) const override {
        std::move(callback).Run(std::u16string());
    }
    void ReadFilenames(ClipboardBuffer buffer, const std::optional<DataTransferEndpoint>& data_dst, ReadFilenamesCallback callback) const override {
        std::move(callback).Run(std::vector<ui::FileInfo>());
    }
    void ReadURL(const std::optional<DataTransferEndpoint>& data_dst, ReadUrlCallback callback) const override {
        std::move(callback).Run(ClipboardUrlInfo());
    }
    void ReadData(const ClipboardFormatType& format, const std::optional<DataTransferEndpoint>& data_dst, ReadDataCallback callback) const override {
        std::move(callback).Run(std::string());
    }
    void WritePortableAndPlatformRepresentations(ClipboardBuffer buffer, const ObjectMap& objects, const std::vector<RawData>& raw_objects, std::vector<Clipboard::PlatformRepresentation> platform_representations, std::unique_ptr<DataTransferEndpoint> data_src, uint32_t privacy_types) override {
        // Clear first; WriteText sets the text if the written data contains any.
        browserviceClipboardSetText("");

        DispatchPlatformRepresentations(std::move(platform_representations));
        for(const auto& object : objects) {
            DispatchPortableRepresentation(object.second);
        }
    }
    void WriteText(std::string_view text) override {
        browserviceClipboardSetText(text);
    }
    void WriteHTML(std::string_view markup, std::optional<std::string_view> source_url) override {}
    void WriteSvg(std::string_view markup) override {}
    void WriteRTF(std::string_view rtf) override {}
    void WriteFilenames(std::vector<ui::FileInfo> filenames) override {}
    void WriteURL(const ClipboardUrlInfo& url_info) override {}
    void WriteWebSmartPaste() override {}
    void WriteBitmap(const SkBitmap& bitmap) override {}
    void WriteData(const ClipboardFormatType& format, base::span<const uint8_t> data) override {}

#if BUILDFLAG(IS_OZONE)
    bool IsSelectionBufferAvailable() const override {
        return false;
    }
#endif

    friend class Clipboard;
};

Clipboard* Clipboard::Create() {
    return new ClipboardBrowservice;
}

}
"""

CLIPBOARD_FACTORY_OZONE_CC_CODE = b"""\
// Native clipboard implementation replaced by Browservice non-backed clipboard; see .cc file.
"""

FONT_RENDER_PARAMS_OVERRIDE_HEADER_CC_CODE = b"""\
#include "ui/gfx/font_render_params.h"

// Change name of GetFontRenderParams to allow Browservice to override fields in the output
// (see the bottom of the file).
#define GetFontRenderParams GetFontRenderParamsNonBrowserviceImpl

"""

FONT_RENDER_PARAMS_OVERRIDE_FOOTER_CC_CODE = b"""\

// In the remainder of this file, we implement functions that allow Browservice to override font
// render parameters prior to starting Chromium.
#undef GetFontRenderParams
#include <mutex>
#include <optional>

namespace {
namespace browserviceFontRenderParams {
    std::mutex mutex;
    std::optional<bool> antialiasing;
    std::optional<bool> subpixel_positioning;
    std::optional<bool> autohinter;
    std::optional<bool> use_bitmaps;
    std::optional<gfx::FontRenderParams::Hinting> hinting;
    std::optional<gfx::FontRenderParams::SubpixelRendering> subpixel_rendering;
}
}

#if BUILDFLAG(IS_LINUX)
#define BROWSERVICE_EXPORT __attribute__((visibility("default")))
#else
#define BROWSERVICE_EXPORT __declspec(dllexport)
#endif

BROWSERVICE_EXPORT extern "C" void cef_chromiumBrowserviceFontRenderParamsSetAntialiasingEnabled(int enabled) {
    using namespace browserviceFontRenderParams;
    std::lock_guard<std::mutex> lock(mutex);

    antialiasing = (enabled != 0);
}
BROWSERVICE_EXPORT extern "C" void cef_chromiumBrowserviceFontRenderParamsSetSubpixelPositioningEnabled(int enabled) {
    using namespace browserviceFontRenderParams;
    std::lock_guard<std::mutex> lock(mutex);

    subpixel_positioning = (enabled != 0);
}
BROWSERVICE_EXPORT extern "C" void cef_chromiumBrowserviceFontRenderParamsSetAutohinterEnabled(int enabled) {
    using namespace browserviceFontRenderParams;
    std::lock_guard<std::mutex> lock(mutex);

    autohinter = (enabled != 0);
}
BROWSERVICE_EXPORT extern "C" void cef_chromiumBrowserviceFontRenderParamsSetUseBitmapsEnabled(int enabled) {
    using namespace browserviceFontRenderParams;
    std::lock_guard<std::mutex> lock(mutex);

    use_bitmaps = (enabled != 0);
}
BROWSERVICE_EXPORT extern "C" void cef_chromiumBrowserviceFontRenderParamsSetHinting(int val) {
    using namespace browserviceFontRenderParams;
    std::lock_guard<std::mutex> lock(mutex);

    switch(val) {
        case 0: hinting = gfx::FontRenderParams::HINTING_NONE; break;
        case 1: hinting = gfx::FontRenderParams::HINTING_SLIGHT; break;
        case 2: hinting = gfx::FontRenderParams::HINTING_MEDIUM; break;
        case 3: hinting = gfx::FontRenderParams::HINTING_FULL; break;
        default: break;
    }
}
BROWSERVICE_EXPORT extern "C" void cef_chromiumBrowserviceFontRenderParamsSetSubpixelRendering(int val) {
    using namespace browserviceFontRenderParams;
    std::lock_guard<std::mutex> lock(mutex);

    switch(val) {
        case 0: subpixel_rendering = gfx::FontRenderParams::SUBPIXEL_RENDERING_NONE; break;
        case 1: subpixel_rendering = gfx::FontRenderParams::SUBPIXEL_RENDERING_RGB; break;
        case 2: subpixel_rendering = gfx::FontRenderParams::SUBPIXEL_RENDERING_BGR; break;
        case 3: subpixel_rendering = gfx::FontRenderParams::SUBPIXEL_RENDERING_VRGB; break;
        case 4: subpixel_rendering = gfx::FontRenderParams::SUBPIXEL_RENDERING_VBGR; break;
        default: break;
    }
}

namespace gfx {
FontRenderParams GetFontRenderParams(const FontRenderParamsQuery& query, std::string* family_out) {
    FontRenderParams ret = GetFontRenderParamsNonBrowserviceImpl(query, family_out);

    using namespace browserviceFontRenderParams;
    std::lock_guard<std::mutex> lock(mutex);

    if(antialiasing.has_value()) {
        ret.antialiasing = antialiasing.value();
    }
    if(subpixel_positioning.has_value()) {
        ret.subpixel_positioning = subpixel_positioning.value();
    }
    if(autohinter.has_value()) {
        ret.autohinter = autohinter.value();
    }
    if(use_bitmaps.has_value()) {
        ret.use_bitmaps = use_bitmaps.value();
    }
    if(hinting.has_value()) {
        ret.hinting = hinting.value();
    }
    if(subpixel_rendering.has_value()) {
        ret.subpixel_rendering = subpixel_rendering.value();
    }

    return ret;
}
}
"""

# Hack to fix compilation issue
CSTRING_BUILDER_CC_HEADER_CODE = b"""\
// Browservice: add missing include.
#include <limits>

"""

FILTER_LISTS_H_CODE = b"""\
// Browservice patch (tools/build_patched_cef.py in Browservice): lets Browservice choose the
// filter lists of the subresource filter instead of Google's ruleset.

#ifndef CHROME_BROWSER_COMPONENT_UPDATER_BROWSERVICE_FILTER_LISTS_H_
#define CHROME_BROWSER_COMPONENT_UPDATER_BROWSERVICE_FILTER_LISTS_H_

namespace component_updater {

// Starts following Browservice's filter list preference. Does nothing if the application did not
// register the preference.
void StartBrowserviceFilterLists();

// Returns true while Browservice's filter lists replace Google's ruleset.
bool BrowserviceFilterListsActive();

}  // namespace component_updater

#endif  // CHROME_BROWSER_COMPONENT_UPDATER_BROWSERVICE_FILTER_LISTS_H_
"""

FILTER_LISTS_CC_CODE = b"""\
// Browservice patch (tools/build_patched_cef.py in Browservice): lets Browservice choose the
// filter lists of the subresource filter instead of Google's ruleset.
//
// Browservice registers the global preference kFilterListsPref through CEF's public API
// (CefBrowserProcessHandler::OnRegisterCustomPreferences) and sets it to a version on the first
// line, followed by the path of one filter list (Adblock Plus syntax, e.g. EasyList) per line.
// Each new version is converted to the unindexed ruleset format on a background sequence and
// handed to the RulesetService, which indexes it and publishes it to the renderers. Pages loaded
// afterwards use it; open pages keep the ruleset they started with. While the preference is set,
// the component installer ignores Google's ruleset.
//
// The filter only blocks in pages for which it is activated; Browservice activates it per browser
// with the DevTools method Page.setAdBlockingEnabled.

#include "chrome/browser/component_updater/browservice_filter_lists.h"

#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "base/files/file_enumerator.h"
#include "base/files/file_path.h"
#include "base/files/file_util.h"
#include "base/functional/bind.h"
#include "base/logging.h"
#include "base/no_destructor.h"
#include "base/path_service.h"
#include "base/strings/string_split.h"
#include "base/strings/string_util.h"
#include "base/task/sequenced_task_runner.h"
#include "base/task/thread_pool.h"
#include "base/threading/scoped_blocking_call.h"
#include "base/time/time.h"
#include "chrome/browser/browser_process.h"
#include "chrome/common/chrome_paths.h"
#include "components/prefs/pref_change_registrar.h"
#include "components/prefs/pref_service.h"
#include "components/subresource_filter/content/browser/ruleset_service.h"
#include "components/subresource_filter/core/browser/ruleset_version.h"
#include "components/subresource_filter/core/common/unindexed_ruleset.h"
#include "components/subresource_filter/tools/rule_parser/rule.h"
#include "components/subresource_filter/tools/rule_parser/rule_parser.h"
#include "third_party/protobuf/src/google/protobuf/io/zero_copy_stream_impl_lite.h"

namespace component_updater {

namespace {

constexpr char kFilterListsPref[] = "browservice.filter_lists";

// Content versions of Browservice's lists start with this, so they never equal Google's.
constexpr char kVersionPrefix[] = "browservice-";

// A conversion without URL rules is treated as broken (for example an HTML error page saved as a
// list), and the current ruleset stays. Browservice rejects such downloads already, and its users
// may give a short list of their own.
constexpr size_t kMinUrlRules = 1;

struct FilterLists {
  std::string version;
  std::vector<base::FilePath> paths;
};

// Returns local state if the application registered kFilterListsPref, otherwise nullptr.
PrefService* GetLocalStateWithPref() {
  PrefService* local_state = g_browser_process->local_state();
  if (!local_state || !local_state->FindPreference(kFilterListsPref)) {
    return nullptr;
  }
  return local_state;
}

std::optional<FilterLists> ReadFilterListsPref() {
  PrefService* local_state = GetLocalStateWithPref();
  if (!local_state) {
    return std::nullopt;
  }
  std::vector<std::string> lines =
      base::SplitString(local_state->GetString(kFilterListsPref), "\\n",
                        base::TRIM_WHITESPACE, base::SPLIT_WANT_NONEMPTY);
  // The version names a file, so it is limited to safe characters.
  if (lines.size() < 2 ||
      !base::ContainsOnlyChars(lines[0],
                               "0123456789abcdefghijklmnopqrstuvwxyz"
                               "ABCDEFGHIJKLMNOPQRSTUVWXYZ.-_")) {
    return std::nullopt;
  }
  FilterLists lists;
  lists.version = kVersionPrefix + lines[0];
  for (size_t i = 1; i < lines.size(); ++i) {
    lists.paths.push_back(base::FilePath::FromUTF8Unsafe(lines[i]));
  }
  return lists;
}

// Converts the lists to an unindexed ruleset file in `dir`, named after the version, and deletes
// the older files there. Returns an empty path on failure.
base::FilePath ConvertFilterLists(const FilterLists& lists,
                                  const base::FilePath& dir) {
  base::ScopedBlockingCall scoped_blocking_call(FROM_HERE,
                                                base::BlockingType::MAY_BLOCK);
  base::TimeTicks start = base::TimeTicks::Now();
  std::string ruleset;
  size_t url_rules = 0;
  size_t skipped_rules = 0;
  {
    google::protobuf::io::StringOutputStream stream(&ruleset);
    subresource_filter::UnindexedRulesetWriter writer(&stream);
    subresource_filter::RuleParser parser;
    for (const base::FilePath& path : lists.paths) {
      std::string text;
      if (!base::ReadFileToString(path, &text)) {
        LOG(ERROR) << "Browservice filter lists: cannot read " << path;
        return base::FilePath();
      }
      for (std::string_view line :
           base::SplitStringPiece(text, "\\n", base::TRIM_WHITESPACE,
                                  base::SPLIT_WANT_NONEMPTY)) {
        switch (parser.Parse(line)) {
          case url_pattern_index::proto::RULE_TYPE_URL:
            if (!writer.AddUrlRule(parser.url_rule().ToProtobuf())) {
              LOG(ERROR) << "Browservice filter lists: writing failed";
              return base::FilePath();
            }
            ++url_rules;
            break;
          case url_pattern_index::proto::RULE_TYPE_COMMENT:
            break;
          default:
            // Element hiding rules and syntax the subresource filter does not support.
            ++skipped_rules;
            break;
        }
      }
    }
    if (!writer.Finish()) {
      LOG(ERROR) << "Browservice filter lists: writing failed";
      return base::FilePath();
    }
  }
  if (url_rules < kMinUrlRules) {
    LOG(ERROR) << "Browservice filter lists: only " << url_rules
               << " URL rules; keeping the current ruleset";
    return base::FilePath();
  }

  if (!base::CreateDirectory(dir)) {
    LOG(ERROR) << "Browservice filter lists: cannot create " << dir;
    return base::FilePath();
  }
  base::FileEnumerator old_files(dir, false, base::FileEnumerator::FILES);
  for (base::FilePath old_file = old_files.Next(); !old_file.empty();
       old_file = old_files.Next()) {
    base::DeleteFile(old_file);
  }
  base::FilePath ruleset_path = dir.AppendASCII(lists.version);
  if (!base::WriteFile(ruleset_path, ruleset)) {
    LOG(ERROR) << "Browservice filter lists: cannot write " << ruleset_path;
    return base::FilePath();
  }
  LOG(INFO) << "Browservice filter lists: " << lists.version << ": "
            << url_rules << " URL rules (" << skipped_rules
            << " other rules skipped) from " << lists.paths.size()
            << " lists converted in "
            << (base::TimeTicks::Now() - start).InMilliseconds() << " ms";
  return ruleset_path;
}

void PublishRuleset(const std::string& version,
                    const base::FilePath& ruleset_path) {
  subresource_filter::RulesetService* ruleset_service =
      g_browser_process->subresource_filter_ruleset_service();
  if (ruleset_path.empty() || !ruleset_service) {
    return;
  }
  subresource_filter::UnindexedRulesetInfo ruleset_info;
  ruleset_info.content_version = version;
  ruleset_info.ruleset_path = ruleset_path;
  ruleset_service->IndexAndStoreAndPublishRulesetIfNeeded(ruleset_info);
}

void OnFilterListsPrefChanged() {
  std::optional<FilterLists> lists = ReadFilterListsPref();
  subresource_filter::RulesetService* ruleset_service =
      g_browser_process->subresource_filter_ruleset_service();
  if (!lists || !ruleset_service ||
      ruleset_service->GetMostRecentlyIndexedVersion().content_version ==
          lists->version) {
    return;
  }
  base::FilePath dir;
  if (!base::PathService::Get(chrome::DIR_USER_DATA, &dir)) {
    return;
  }
  // One sequence, so that conversions never overlap. USER_VISIBLE, because BEST_EFFORT tasks
  // wait until Chromium considers startup complete, and the first pages should be filtered too.
  static base::NoDestructor<scoped_refptr<base::SequencedTaskRunner>>
      task_runner(base::ThreadPool::CreateSequencedTaskRunner(
          {base::MayBlock(), base::TaskPriority::USER_VISIBLE,
           base::TaskShutdownBehavior::SKIP_ON_SHUTDOWN}));
  (*task_runner)
      ->PostTaskAndReplyWithResult(
          FROM_HERE,
          base::BindOnce(&ConvertFilterLists, *lists,
                         dir.AppendASCII("Browservice Filter Lists")),
          base::BindOnce(&PublishRuleset, lists->version));
}

}  // namespace

void StartBrowserviceFilterLists() {
  PrefService* local_state = GetLocalStateWithPref();
  if (!local_state) {
    return;
  }
  static base::NoDestructor<PrefChangeRegistrar> registrar;
  registrar->Init(local_state);
  registrar->Add(kFilterListsPref,
                 base::BindRepeating(&OnFilterListsPrefChanged));
  OnFilterListsPrefChanged();
}

bool BrowserviceFilterListsActive() {
  return ReadFilterListsPref().has_value();
}

}  // namespace component_updater
"""

# Text replacements in Chromium files for the filter lists, as (original, replacement) pairs;
# each original must occur exactly once. Every replacement contains the word "Browservice", which
# read_original uses to recognize a patched file.
FILTER_LISTS_BUILD_GN_REPLACEMENTS = [
    (
        b'    "subresource_filter_component_installer.cc",\n',
        b'    # Browservice: its own filter lists for the subresource filter.\n'
        b'    "browservice_filter_lists.cc",\n'
        b'    "browservice_filter_lists.h",\n'
        b'    "subresource_filter_component_installer.cc",\n'
    ),
    (
        b'    "//components/subresource_filter/core/browser",\n',
        b'    "//components/subresource_filter/core/browser",\n'
        b'    # Browservice: converting filter lists to the ruleset format.\n'
        b'    "//components/subresource_filter/core/common",\n'
        b'    "//components/subresource_filter/tools/rule_parser",\n'
        b'    "//third_party/protobuf:protobuf_lite",\n'
    ),
]

FILTER_LISTS_INSTALLER_CC_REPLACEMENTS = [
    (
        b'#include "chrome/browser/component_updater/subresource_filter_component_installer.h"\n',
        b'#include "chrome/browser/component_updater/subresource_filter_component_installer.h"\n'
        b'\n'
        b'#include "chrome/browser/component_updater/browservice_filter_lists.h"\n'
    ),
    (
        b'  CHECK(!install_dir.empty(), base::NotFatalUntil::M161);\n',
        b'  CHECK(!install_dir.empty(), base::NotFatalUntil::M161);\n'
        b'  // Browservice: its own filter lists replace Google\'s ruleset.\n'
        b'  if (BrowserviceFilterListsActive()) {\n'
        b'    return;\n'
        b'  }\n'
    ),
]

# Started next to the component registration, not by it: --disable-component-update (used by the
# Docker image) skips the registration entirely.
FILTER_LISTS_BROWSER_MAIN_CC_REPLACEMENTS = [
    (
        b'#include "chrome/browser/component_updater/registration.h"\n',
        b'#include "chrome/browser/component_updater/browservice_filter_lists.h"\n'
        b'#include "chrome/browser/component_updater/registration.h"\n'
    ),
    (
        b'  // Needs to be done before PostProfileInit, since the SODA Installer setup is\n',
        b'  // Browservice: its own filter lists, also with --disable-component-update.\n'
        b'  component_updater::StartBrowserviceFilterLists();\n'
        b'\n'
        b'  // Needs to be done before PostProfileInit, since the SODA Installer setup is\n'
    ),
]

def embed(data):
    return "b64decode(\"" + b64encode(data).decode("ASCII") + "\")"

def embed_replacements(replacements):
    return "[" + ", ".join("(" + embed(old) + ", " + embed(new) + ")" for old, new in replacements) + "]"

PATCHER_SCRIPT = """\
import os
import sys
from base64 import b64decode

def fail(msg):
    print("FAIL: " + msg, file=sys.stderr)
    sys.exit(1)

def log(msg):
    print("--- " + msg, file=sys.stderr)

def read_original(path):
    # Returns the unpatched contents of a file that the patches augment (instead of replacing), so
    # that patching again (build_patched_cef.py --resume) gives the same result. The original is
    # saved next to the file on the first run.
    backup_path = path + ".browservice-orig"
    with open(path, "rb") as fp:
        code = fp.read()
    if b"Browservice" in code:
        if not os.path.exists(backup_path):
            fail(f"'{path}' is already patched, but its original '{backup_path}' is missing")
        with open(backup_path, "rb") as fp:
            return fp.read()
    with open(backup_path, "wb") as fp:
        fp.write(code)
    return code

def replace_in_original(path, replacements):
    # Applies (original, replacement) pairs to the unpatched contents of a file. Each original text
    # must occur exactly once; otherwise the patch no longer fits this Chromium version.
    code = read_original(path)
    for old, new in replacements:
        if code.count(old) != 1:
            fail(f"'{path}' does not contain {old!r} exactly once; the patch must be updated for this Chromium version")
        code = code.replace(old, new)
    with open(path, "wb") as fp:
        fp.write(code)

def run(cef_src_dir):
    log(f"Applying Browservice-specific CEF/Chromium patches to '{cef_src_dir}' and its parent directory")

    # The patches are applied after the checkout (including the dependencies) has completed; mark
    # this for build_patched_cef.py --resume.
    with open(os.path.join(cef_src_dir, "..", "..", "..", ".browservice-checkout-complete"), "w") as fp:
        fp.write("The CEF/Chromium checkout in this directory is complete.\\n")

    for platform in ["win", "ozone"]:
        clipboard_h_path = os.path.join(cef_src_dir, "..", "ui", "base", "clipboard", "clipboard_" + platform + ".h")
        log(f"Replacing '{clipboard_h_path}' with the Browservice clipboard implementation")
        with open(clipboard_h_path, "wb") as fp:
            fp.write(""" + embed(CLIPBOARD_IMPLEMENTATION_H_CODE) + """)

        clipboard_cc_path = os.path.join(cef_src_dir, "..", "ui", "base", "clipboard", "clipboard_" + platform + ".cc")
        log(f"Replacing '{clipboard_cc_path}' with the Browservice clipboard implementation")
        with open(clipboard_cc_path, "wb") as fp:
            fp.write(""" + embed(CLIPBOARD_IMPLEMENTATION_CC_CODE) + """)

    clipboard_factory_ozone_cc_path = os.path.join(cef_src_dir, "..", "ui", "base", "clipboard", "clipboard_factory_ozone.cc")
    log(f"Replacing '{clipboard_factory_ozone_cc_path}' with the Browservice clipboard implementation")
    with open(clipboard_factory_ozone_cc_path, "wb") as fp:
        fp.write(""" + embed(CLIPBOARD_FACTORY_OZONE_CC_CODE) + """)

    for platform in ["win", "linux"]:
        font_render_params_cc_path = os.path.join(cef_src_dir, "..", "ui", "gfx", "font_render_params_" + platform + ".cc")
        log(f"Augmenting '{font_render_params_cc_path}' with the Browservice font render params override")
        old_code = read_original(font_render_params_cc_path)
        with open(font_render_params_cc_path, "wb") as fp:
            fp.write(""" + embed(FONT_RENDER_PARAMS_OVERRIDE_HEADER_CC_CODE) + """)
            fp.write(old_code)
            fp.write(""" + embed(FONT_RENDER_PARAMS_OVERRIDE_FOOTER_CC_CODE) + """)

    cstring_builder_cc_path = os.path.join(cef_src_dir, "..", "base", "allocator", "partition_allocator", "src", "partition_alloc", "partition_alloc_base", "strings", "cstring_builder.cc")
    log(f"Adding missing include to '{cstring_builder_cc_path}'")
    old_code = read_original(cstring_builder_cc_path)
    with open(cstring_builder_cc_path, "wb") as fp:
        fp.write(""" + embed(CSTRING_BUILDER_CC_HEADER_CODE) + """)
        fp.write(old_code)

    component_updater_dir = os.path.join(cef_src_dir, "..", "chrome", "browser", "component_updater")
    for filename, code in [("browservice_filter_lists.h", """ + embed(FILTER_LISTS_H_CODE) + """), ("browservice_filter_lists.cc", """ + embed(FILTER_LISTS_CC_CODE) + """)]:
        path = os.path.join(component_updater_dir, filename)
        log(f"Writing '{path}' for the Browservice filter lists")
        with open(path, "wb") as fp:
            fp.write(code)
    for path, replacements in [
        (os.path.join(component_updater_dir, "BUILD.gn"), """ + embed_replacements(FILTER_LISTS_BUILD_GN_REPLACEMENTS) + """),
        (os.path.join(component_updater_dir, "subresource_filter_component_installer.cc"), """ + embed_replacements(FILTER_LISTS_INSTALLER_CC_REPLACEMENTS) + """),
        (os.path.join(cef_src_dir, "..", "chrome", "browser", "chrome_browser_main.cc"), """ + embed_replacements(FILTER_LISTS_BROWSER_MAIN_CC_REPLACEMENTS) + """),
    ]:
        log(f"Hooking the Browservice filter lists into '{path}'")
        replace_in_original(path, replacements)

    log("Browservice-specific CEF/Chromium patches applied successfully")

def check_only_compile(run_command, chromium_src_dir, build_path):
    # Called by the patched automate-git.py after run(). With BROWSERVICE_CHECK_ONLY=1, compiles
    # only the patched source files (with ninja's "<source>^" syntax: the object file built from
    # that source, including the generated headers it needs) and stops automate-git.py.
    if os.environ.get("BROWSERVICE_CHECK_ONLY") != "1":
        return

    is_windows = sys.platform == "win32"
    sources = [
        "ui/base/clipboard/clipboard_" + ("win" if is_windows else "ozone") + ".cc",
        "ui/gfx/font_render_params_" + ("win" if is_windows else "linux") + ".cc",
        "base/allocator/partition_allocator/src/partition_alloc/partition_alloc_base/strings/cstring_builder.cc",
        "chrome/browser/component_updater/browservice_filter_lists.cc",
        "chrome/browser/component_updater/subresource_filter_component_installer.cc",
        "chrome/browser/chrome_browser_main.cc",
    ]
    # automate-git.py runs commands through cmd.exe on Windows, where ^ is the escape character.
    caret = "^^" if is_windows else "^"
    targets = " ".join("../../" + source + caret for source in sources)

    log(f"Check only: compiling the patched source files in '{build_path}'")
    run_command("autoninja -C " + build_path + " " + targets, chromium_src_dir)
    log("Check only: the patched source files compile; stopping before the full build")
    sys.exit(0)

if __name__ == "__main__":
    if len(sys.argv) != 2:
        fail("Usage: python browservice_cef_patcher.py <CEF src dir>")
    run(sys.argv[1])
"""

if __name__ == "__main__":
    sys.exit(run())
