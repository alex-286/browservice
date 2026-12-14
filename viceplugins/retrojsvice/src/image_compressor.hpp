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

        // For full images: the part that changed since the previous frame, if
        // it is small enough to be worth sending on its own.
        shared_ptr<CompressedImage> patch;
    };

    // Supported values: 10..100 for JPEG and 101 for PNG.
    int quality();
    void setQuality(MCE, int quality);

    void updateNotify(MCE);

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
    // few frames, and sending it in reply saves the client a round trip.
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
    void compressTaskDone_(MCE,
        CompressedImage compressedImage,
        shared_ptr<const vector<uint8_t>> imageData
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
