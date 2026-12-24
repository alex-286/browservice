#pragma once

#include "frame_log.hpp"

class PNGCompressor;

namespace retrojsvice {

class ImageCompressorEventHandler {
public:
    // The handler must call func exactly once with the image specs before
    // returning. The image is specified using the argument set
    // (image, width, height, pitch), where width > 0 and height > 0. For all
    // 0 <= y < height and 0 <= x < width, image[4 * (y * pitch + x) + c] is the
    // value for color blue, green and red for c = 0, 1, 2, respectively. The
    // callback func will not retain the image pointer; it will copy the data
    // before returning.
    virtual void onImageCompressorFetchImage(
        function<void(const uint8_t*, size_t, size_t, size_t)> func
    ) = 0;

    virtual void onImageCompressorRenderGUI(
        vector<uint8_t>& data, size_t width, size_t height
    ) = 0;
};

class DelayedTaskTag;
class HTTPRequest;

// Image compressor service for a single browser window. The image pipeline is
// run asynchronously: when an updated image is available, the service is
// notified by calling updateNotify(); when it is ready to begin compressing it,
// it uses the onImageCompressorFetchImage event handler to fetch the most
// recent image. At most one image is being compressed at a time in a separate
// background thread. At most one HTTP request is kept waiting for a new image
// to complete at a time; the previous requests are responded to upon each
// sendCompressedImage* call.
class ImageCompressor : public enable_shared_from_this<ImageCompressor> {
SHARED_ONLY_CLASS(ImageCompressor);
public:
    ImageCompressor(CKey,
        weak_ptr<ImageCompressorEventHandler> eventHandler,
        steady_clock::duration sendTimeout,
        int quality,
        shared_ptr<FrameLog> frameLog,
        int pngThreads,
        string cookiePath
    );
    ~ImageCompressor();

    struct Rect {
        size_t x, y, w, h;
    };

    // A compressed image ready to be sent, with its metadata.
    struct CompressedImage {
        string mimeType;
        uint64_t length;
        function<void(ostream&)> writeBody;

        // Data for the frame log. frameIdx is 0 for the initial placeholder;
        // captureMs is the frame log time the image was taken from the
        // program, or -1 without a frame log.
        uint64_t frameIdx;
        int quality;
        size_t width;
        size_t height;
        // Only for full images: the size of the view in the image; the rest
        // is padding whose size carries the signals.
        size_t viewWidth = 0;
        size_t viewHeight = 0;
        double captureMs;
        double compressMs;

        // Only for patches: the position of the patch in the full image and
        // the frame it applies to.
        size_t x = 0;
        size_t y = 0;
        uint64_t baseFrameIdx = 0;

        // Whether a large part of the view changed from the previous frame
        // (automatic quality).
        bool largeChange = false;

        // For frames taken from the program: the part of the image that
        // changed from the previous frame (all of it if that is not known),
        // empty if nothing changed (automatic quality).
        optional<Rect> changeRect;

        // For full images: the part that changed since the previous frame, if
        // it is small enough to be worth sending on its own.
        shared_ptr<CompressedImage> patch;
    };

    // Supported values: 10..100 for JPEG, 101 for PNG and AutoQuality.
    int quality();
    void setQuality(MCE, int quality);

    void updateNotify(MCE);

    // To be called for each wheel event: the user scrolls, so a large change
    // that follows soon is motion (automatic quality).
    void scrollInput();

    // Send the most recent compressed image immediately. imgIdx is the index
    // of the request and shownImgIdx the index of the request whose image the
    // client shows (0 if none). If the client already shows the most recent
    // image, a tiny "unchanged" image (at most UnchangedMaxWidth x
    // UnchangedMaxHeight pixels, carrying the same signals in its size) is sent
    // in its place; the client keeps showing its image. If patchOk is set and
    // the client shows the previous frame, only the changed part is sent (a
    // patch). Every FullImageInterval, the full image is sent anyway. Every
    // response sets the cookie "bsvimg" (path cookiePath) to
    // "<imgIdx>_<kind>_<x>_<y>", where kind is F (full image), P (patch at x,
    // y) or U (unchanged). If logRequest is given and the frame log is
    // enabled, the response is logged.
    void sendCompressedImageNow(MCE,
        shared_ptr<HTTPRequest> httpRequest,
        uint64_t imgIdx,
        uint64_t shownImgIdx,
        bool patchOk,
        optional<FrameLogRequest> logRequest
    );

    // Like sendCompressedImageNow, but if the client already shows the most
    // recent image, wait until a new compressed image is available or the
    // timeout is reached: sendTimeout (given in constructor), or InputWaitTimeout
    // if inputWait is set. The page sets it on a request that it sent at once to
    // deliver input; the picture that the input changes usually follows within a
    // few frames, and sending it in reply saves the client a round trip. Such a
    // request also waits if the most recent image was sent but the client does
    // not show it: the client gave it up to send the input.
    void sendCompressedImageWait(MCE,
        shared_ptr<HTTPRequest> httpRequest,
        uint64_t imgIdx,
        uint64_t shownImgIdx,
        bool patchOk,
        bool inputWait,
        optional<FrameLogRequest> logRequest
    );

    // Forget which image was sent for which request index; must be called
    // when the client starts counting the request indices from 1 again.
    void resetSentImages();

    static constexpr size_t UnchangedMaxWidth = 3;
    static constexpr size_t UnchangedMaxHeight = 5;
    static constexpr steady_clock::duration FullImageInterval =
        std::chrono::seconds(30);
    static constexpr steady_clock::duration InputWaitTimeout =
        std::chrono::milliseconds(100);

    // Quality value of the automatic mode: PNG, except while a large part of
    // the view keeps changing (scrolling, video); such frames are sent as JPEG,
    // as a patch if some of the view stays the same, so that the rest keeps
    // its picture. The parts the client shows as JPEG are sent again as PNG
    // once they have been still for AutoRefreshDelay: all of them once the
    // whole view is still, and while a part keeps changing, those outside of
    // it, as patches (for example the text around a video after a full JPEG
    // image). The JPEG quality is lowered
    // while the client needs long for each JPEG image and smaller images
    // arrive sooner, which shows that the network is the bottleneck (not
    // decoding on the client).
    static constexpr int AutoQuality = 102;
    // A large change counts as motion if one of the last AutoMotionFrames
    // frames was a large change too (small changes in between, such as a
    // scrollbar that Chromium paints in a frame of its own, do not end it) and
    // the page changed again less than AutoMotionGap after each of these frames
    // was taken (the time between frames is no measure: on a slow link, frames
    // are taken only as fast as the client fetches them). It also counts as
    // motion less than AutoScrollMotionTime after a wheel event (see
    // scrollInput), so that scrolling is JPEG from its first frame on.
    static constexpr int AutoMotionFrames = 3;
    static constexpr steady_clock::duration AutoMotionGap =
        std::chrono::milliseconds(300);
    static constexpr steady_clock::duration AutoScrollMotionTime =
        std::chrono::milliseconds(500);
    // Long enough that a short pause between turns of the mouse wheel does
    // not cost a PNG image of the whole view.
    static constexpr steady_clock::duration AutoRefreshDelay =
        std::chrono::milliseconds(700);
    // A change is large if it covers at least 1/AutoLargeChangeDiv of the view.
    static constexpr size_t AutoLargeChangeDiv = 8;
    static constexpr int AutoMinJPEGQuality = 30;
    static constexpr int AutoMaxJPEGQuality = 80;
    static constexpr int AutoJPEGQualityStep = 10;
    // Time from sending a JPEG image until the client asks for the next one:
    // above AutoSlowCycleMs in the median of AutoCycleSamples images (or of at
    // least AutoMinCycleSamples images that took AutoCycleSamplesMs in all, as
    // on a slow link), a lower quality is tried, one step lower for every
    // doubling of the time above AutoSlowCycleMs; it is kept if at least
    // AutoTrialMinShare of the bytes it saves shows as time saved (the network
    // is a large part of the time; each image also costs a fixed time, so the
    // time cannot drop as much as the bytes), else the old quality returns for
    // AutoTrialHold. Below AutoFastCycleMs, the quality goes up again.
    static constexpr double AutoSlowCycleMs = 100.0;
    static constexpr double AutoFastCycleMs = 80.0;
    static constexpr double AutoTrialMinShare = 0.5;
    static constexpr size_t AutoCycleSamples = 8;
    static constexpr size_t AutoMinCycleSamples = 3;
    static constexpr double AutoCycleSamplesMs = 2000.0;
    static constexpr steady_clock::duration AutoTrialHold =
        std::chrono::seconds(30);

    // Make sure that the compressor will never call onImageCompressorFetchImage
    // again (effectively stopping the compressor from starting to compress new
    // images).
    void stopFetching();

    // Flush possible pending sendCompressedImageWait request with the latest
    // image available immediately.
    void flush(MCE);

    // Functions for changing the signal propagated in the size of the
    // compressed image. By default both are 1.
    static constexpr int IframeSignalTrue = 0;
    static constexpr int IframeSignalFalse = 1;
    static constexpr int IframeSignalCount = 2;

    void setIframeSignal(MCE, int signal);

    static constexpr int CursorSignalHand = 0;
    static constexpr int CursorSignalNormal = 1;
    static constexpr int CursorSignalText = 2;
    static constexpr int CursorSignalCount = 3;

    void setCursorSignal(MCE, int signal);

private:
    void afterConstruct_(shared_ptr<ImageCompressor> self);


    // Returns the image, its width and height, and the width and height of
    // the view in it (the rest is padding whose size carries the signals).
    tuple<vector<uint8_t>, size_t, size_t, size_t, size_t> fetchImage_(MCE);

    optional<uint64_t> shownFrame_(uint64_t shownImgIdx);
    bool clientShowsCurrentImage_(uint64_t shownImgIdx);
    CompressedImage unchangedImage_(const CompressedImage& current);

    void pump_(MCE);
    // refresh: send the frame the client shows again (automatic quality), as
    // a patch of refreshRect, or as a full image if it is empty.
    void startCompression_(MCE,
        shared_ptr<const vector<uint8_t>> imageData,
        size_t imageWidth,
        size_t imageHeight,
        size_t viewWidth,
        size_t viewHeight,
        bool refresh,
        optional<Rect> refreshRect
    );
    void scheduleRefresh_(MCE);
    void refresh_(MCE);
    // Starts sending parts the client shows as JPEG again as PNG, if any are
    // due: during motion those outside the moving part, otherwise (unless
    // onlyDuringMotion is set) all of them. Returns whether it started.
    bool startRefresh_(MCE, bool onlyDuringMotion);
    // The part of the image that changed within AutoRefreshDelay, if any.
    optional<Rect> motionRect_();
    void addAutoSample_(MCE, uint64_t shownImgIdx);
    void adaptAutoQuality_(MCE);
    void compressTaskDone_(MCE,
        CompressedImage compressedImage,
        shared_ptr<const vector<uint8_t>> imageData,
        bool refresh
    );

    weak_ptr<ImageCompressorEventHandler> eventHandler_;
    steady_clock::duration sendTimeout_;
    int quality_;
    shared_ptr<FrameLog> frameLog_;
    string cookiePath_;
    uint64_t frameCount_;

    int iframeSignal_;
    int cursorSignal_;

    shared_ptr<PNGCompressor> pngCompressor_;

    thread compressorThread_;
    mutex compressorMutex_;
    condition_variable compressorCv_;
    bool compressorShutdownScheduled_;
    bool compressorTaskScheduled_;
    function<void()> compressorTask_;

    shared_ptr<DelayedTaskTag> waitTag_;
    CompressedImage compressedImage_;

    // The uncompressed pixels of compressedImage_ (the base for the patch of
    // the next frame); null if not available.
    shared_ptr<const vector<uint8_t>> compressedImageData_;

    // (request index, frame index) of the most recent responses, oldest
    // first.
    vector<pair<uint64_t, uint64_t>> sentImages_;

    // Automatic quality (quality_ == AutoQuality).
    // The parts of the picture the client shows that came as JPEG.
    vector<Rect> clientLossyRects_;
    // Whether the client took patches in its last request.
    bool clientPatchOk_;
    // The parts that changed in the recent frames, with the time each frame
    // was taken.
    vector<pair<steady_clock::time_point, Rect>> recentChanges_;
    steady_clock::time_point lastCaptureTime_;
    steady_clock::time_point lastScrollInputTime_;
    // The first change of the view after lastCaptureTime_.
    steady_clock::time_point firstUpdateTime_;
    // Frames compressed since the last one with a large change.
    int framesSinceLargeChange_;
    shared_ptr<DelayedTaskTag> refreshTag_;
    int autoJPEGQuality_;
    // The last JPEG images sent in the automatic mode.
    struct LossySend {
        uint64_t imgIdx;
        steady_clock::time_point sendTime;
        uint64_t bytes;
        int quality;
    };
    vector<LossySend> lossySends_;
    // Time until the next request (ms) and size of JPEG images at the
    // current quality.
    vector<pair<double, double>> autoSamples_;
    // The sum of the times in autoSamples_.
    double autoSamplesMs_;
    // A lower quality on trial: the previous quality, its average time until
    // the next request (ms) and its average size.
    struct AutoTrial {
        int quality;
        double ms;
        double bytes;
    };
    optional<AutoTrial> autoTrial_;
    steady_clock::time_point autoHoldUntil_;
    steady_clock::time_point lastFullImageTime_;
    // Set by setQuality: the next frame, the first with the new quality, gets
    // no patch, so that the client shows the new quality at once.
    bool qualityChanged_;
    // Unchanged images by [width % 2][height % 3] of the image they stand for.
    optional<CompressedImage> unchangedImages_[2][3];

    bool fetchingStopped_;
    bool imageUpdated_;
    bool compressedImageUpdated_;
    bool compressionInProgress_;
};

}
