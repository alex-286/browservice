#include "image_compressor.hpp"

#include "http.hpp"
#include "jpeg.hpp"
#include "png.hpp"
#include "task_queue.hpp"

#include <iomanip>

namespace retrojsvice {

namespace {

ImageCompressor::CompressedImage whiteJPEGPixel() {
    // 1x1 white JPEG
    vector<uint8_t> data = {
        255, 216, 255, 224, 0, 16, 74, 70, 73, 70, 0, 1, 1, 1, 0, 72, 0, 72,
        0, 0, 255, 219, 0, 67, 0, 3, 2, 2, 3, 2, 2, 3, 3, 3, 3, 4, 3, 3, 4,
        5, 8, 5, 5, 4, 4, 5, 10, 7, 7, 6, 8, 12, 10, 12, 12, 11, 10, 11, 11,
        13, 14, 18, 16, 13, 14, 17, 14, 11, 11, 16, 22, 16, 17, 19, 20, 21,
        21, 21, 12, 15, 23, 24, 22, 20, 24, 18, 20, 21, 20, 255, 219, 0, 67,
        1, 3, 4, 4, 5, 4, 5, 9, 5, 5, 9, 20, 13, 11, 13, 20, 20, 20, 20, 20,
        20, 20, 20, 20, 20, 20, 20, 20, 20, 20, 20, 20, 20, 20, 20, 20, 20,
        20, 20, 20, 20, 20, 20, 20, 20, 20, 20, 20, 20, 20, 20, 20, 20, 20,
        20, 20, 20, 20, 20, 20, 20, 20, 20, 20, 20, 255, 192, 0, 17, 8, 0,
        1, 0, 1, 3, 1, 17, 0, 2, 17, 1, 3, 17, 1, 255, 196, 0, 20, 0, 1, 0,
        0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 9, 255, 196, 0, 20, 16, 1,
        0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 255, 196, 0, 20, 1,
        1, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 255, 196, 0, 20,
        17, 1, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 255, 218, 0,
        12, 3, 1, 0, 2, 17, 3, 17, 0, 63, 0, 84, 193, 255, 217
    };
    shared_ptr<vector<uint8_t>> shared =
        make_shared<vector<uint8_t>>(move(data));

    return {
        "image/jpeg",
        (uint64_t)shared->size(),
        [shared](ostream& out) {
            out.write((const char*)shared->data(), shared->size());
        },
        0, 0, 1, 1, 1, 1, -1.0, 0.0
    };
}

// A white GIF of the given size (at most 255 pixels): far smaller than a JPEG,
// whose tables alone take about 600 bytes, and supported by every browser.
ImageCompressor::CompressedImage whiteGIF(size_t width, size_t height) {
    REQUIRE(width >= 1 && height >= 1 && width * height <= 255);

    vector<uint8_t> gif = {'G', 'I', 'F', '8', '9', 'a'};
    auto put16 = [&](size_t v) {
        gif.push_back((uint8_t)(v & 255));
        gif.push_back((uint8_t)(v >> 8));
    };
    put16(width);
    put16(height);
    gif.insert(gif.end(), {0x80, 0, 0});  // global color table of 2 colors
    gif.insert(gif.end(), {255, 255, 255, 0, 0, 0});
    gif.push_back(0x2C);  // image descriptor
    put16(0);
    put16(0);
    put16(width);
    put16(height);
    gif.push_back(0);
    gif.push_back(2);  // LZW minimum code size: 3-bit codes, clear = 4, end = 5

    // Pixels (color 0) in pairs after a clear code, so that the code size
    // never grows past 3 bits.
    vector<int> codes;
    for(size_t i = 0; i < width * height; ++i) {
        if(i % 2 == 0) {
            codes.push_back(4);
        }
        codes.push_back(0);
    }
    codes.push_back(5);
    vector<uint8_t> data;
    uint32_t bits = 0;
    int bitCount = 0;
    for(int code : codes) {
        bits |= (uint32_t)code << bitCount;
        bitCount += 3;
        while(bitCount >= 8) {
            data.push_back((uint8_t)(bits & 255));
            bits >>= 8;
            bitCount -= 8;
        }
    }
    if(bitCount > 0) {
        data.push_back((uint8_t)(bits & 255));
    }
    REQUIRE(data.size() < 256);
    gif.push_back((uint8_t)data.size());
    gif.insert(gif.end(), data.begin(), data.end());
    gif.push_back(0);
    gif.push_back(0x3B);

    shared_ptr<vector<uint8_t>> shared = make_shared<vector<uint8_t>>(move(gif));
    ImageCompressor::CompressedImage ret;
    ret.mimeType = "image/gif";
    ret.length = shared->size();
    ret.writeBody = [shared](ostream& out) {
        out.write((const char*)shared->data(), shared->size());
    };
    return ret;
}

ImageCompressor::CompressedImage compressPNG_(
    const uint8_t* imageData,
    size_t imageWidth,
    size_t imageHeight,
    size_t imagePitch,
    shared_ptr<PNGCompressor> pngCompressor
) {
    REQUIRE(imageWidth && imageHeight);

    shared_ptr<vector<vector<uint8_t>>> png =
        make_shared<vector<vector<uint8_t>>>(
            pngCompressor->compress(
                imageData,
                imageWidth,
                imageHeight,
                imagePitch
            )
        );

    uint64_t length = 0;
    for(const vector<uint8_t>& chunk : *png) {
        length += chunk.size();
    }

    ImageCompressor::CompressedImage ret;
    ret.mimeType = "image/png";
    ret.length = length;
    ret.writeBody = [png](ostream& out) {
        for(const vector<uint8_t>& chunk : *png) {
            out.write((const char*)chunk.data(), chunk.size());
        }
    };
    return ret;
}

ImageCompressor::CompressedImage compressJPEG_(
    const uint8_t* imageData,
    size_t imageWidth,
    size_t imageHeight,
    size_t imagePitch,
    int quality
) {
    REQUIRE(imageWidth && imageHeight);
    REQUIRE(quality > 0 && quality <= 100);

    shared_ptr<JPEGData> jpeg = make_shared<JPEGData>(compressJPEG(
        imageData,
        imageWidth,
        imageHeight,
        imagePitch,
        quality
    ));

    ImageCompressor::CompressedImage ret;
    ret.mimeType = "image/jpeg";
    ret.length = jpeg->length;
    ret.writeBody = [jpeg](ostream& out) {
        out.write((const char*)jpeg->data.get(), jpeg->length);
    };
    return ret;
}

// The rectangle [x0, x1) x [y0, y1), cut to the image (width x height) and
// grown so that its width and height keep the signals of the image
// (width % widthMod, height % heightMod) and stay at least minWidth x
// minHeight. Empty if it would cover more than half the image.
optional<tuple<size_t, size_t, size_t, size_t>> signalRect(
    size_t x0,
    size_t y0,
    size_t x1,
    size_t y1,
    size_t width,
    size_t height,
    size_t minWidth,
    size_t minHeight,
    size_t widthMod,
    size_t heightMod
) {
    x1 = min(x1, width);
    y1 = min(y1, height);
    x0 = min(x0, x1);
    y0 = min(y0, y1);

    auto grow = [](size_t& lo, size_t& hi, size_t total, size_t minLen, size_t mod) {
        // total itself meets both conditions, so this ends at the latest at
        // [0, total).
        size_t want = total % mod;
        while(hi - lo < minLen || (hi - lo) % mod != want) {
            if(hi < total) {
                ++hi;
            } else {
                REQUIRE(lo > 0);
                --lo;
            }
        }
    };
    grow(x0, x1, width, minWidth, widthMod);
    grow(y0, y1, height, minHeight, heightMod);

    if(2 * (x1 - x0) * (y1 - y0) > width * height) {
        return {};
    }
    return tuple<size_t, size_t, size_t, size_t>(x0, y0, x1 - x0, y1 - y0);
}

// The smallest rectangle [x0, x1) x [y0, y1) outside of which the views in
// image a (width x height) and the base image b (bWidth wide) are equal, grown
// so that its width and height keep the signals of a (width % 2, height % 3)
// and stay larger than an unchanged image. Both images hold a view of
// viewWidth x viewHeight; only their padding, which carries the signals, may
// differ. Empty if the rectangle would cover more than half of a.
optional<tuple<size_t, size_t, size_t, size_t>> changedRect(
    const vector<uint8_t>& a,
    size_t width,
    size_t height,
    const vector<uint8_t>& b,
    size_t bWidth,
    size_t viewWidth,
    size_t viewHeight,
    size_t minWidth,
    size_t minHeight,
    size_t widthMod,
    size_t heightMod
) {
    REQUIRE(a.size() == 4 * width * height);
    REQUIRE(viewWidth <= width && viewWidth <= bWidth && viewHeight <= height);
    REQUIRE(b.size() >= 4 * bWidth * viewHeight);

    size_t aRowBytes = 4 * width;
    size_t bRowBytes = 4 * bWidth;
    size_t viewRowBytes = 4 * viewWidth;
    auto rowEqual = [&](size_t y) {
        return !memcmp(&a[y * aRowBytes], &b[y * bRowBytes], viewRowBytes);
    };
    size_t y0 = 0;
    while(y0 < viewHeight && rowEqual(y0)) {
        ++y0;
    }
    size_t y1 = viewHeight;
    while(y1 > y0 && rowEqual(y1 - 1)) {
        --y1;
    }
    size_t x0 = viewWidth;
    size_t x1 = 0;
    for(size_t y = y0; y < y1; ++y) {
        const uint8_t* ra = &a[y * aRowBytes];
        const uint8_t* rb = &b[y * bRowBytes];
        size_t x = 0;
        while(x < x0 && !memcmp(ra + 4 * x, rb + 4 * x, 4)) {
            ++x;
        }
        x0 = x;
        size_t xe = viewWidth;
        while(xe > x1 && !memcmp(ra + 4 * (xe - 1), rb + 4 * (xe - 1), 4)) {
            --xe;
        }
        x1 = xe;
    }
    if(y0 >= y1 || x0 >= x1) {
        // Nothing changed: the smallest patch at the top left corner.
        x0 = 0;
        x1 = 0;
        y0 = 0;
        y1 = 0;
    }
    return signalRect(
        x0, y0, x1, y1, width, height, minWidth, minHeight, widthMod, heightMod
    );
}

string formatMs(double ms) {
    stringstream ss;
    ss << std::fixed << std::setprecision(1) << ms;
    return ss.str();
}

}

ImageCompressor::ImageCompressor(CKey,
    weak_ptr<ImageCompressorEventHandler> eventHandler,
    steady_clock::duration sendTimeout,
    int quality,
    shared_ptr<FrameLog> frameLog,
    int pngThreads,
    string cookiePath
) {
    REQUIRE_API_THREAD();
    REQUIRE(quality >= 10 && quality <= 101);
    REQUIRE(pngThreads >= 1);

    eventHandler_ = eventHandler;
    cookiePath_ = move(cookiePath);
    sendTimeout_ = sendTimeout;

    quality_ = quality;
    frameLog_ = frameLog;
    frameCount_ = 0;

    iframeSignal_ = 1;
    cursorSignal_ = 1;

    int pngThreadCount = (int)thread::hardware_concurrency();
    pngThreadCount = min(pngThreadCount, pngThreads);
    pngThreadCount = max(pngThreadCount, 1);
    pngCompressor_ = make_shared<PNGCompressor>(pngThreadCount);

    compressorShutdownScheduled_ = false;
    compressorTaskScheduled_ = false;

    compressedImage_ = whiteJPEGPixel();

    fetchingStopped_ = false;
    imageUpdated_ = false;
    compressedImageUpdated_ = false;
    compressionInProgress_ = false;
    qualityChanged_ = false;
}

ImageCompressor::~ImageCompressor() {
    {
        lock_guard<mutex> lock(compressorMutex_);
        compressorShutdownScheduled_ = true;
    }
    compressorCv_.notify_one();
    compressorThread_.join();
}

int ImageCompressor::quality() {
    REQUIRE_API_THREAD();
    return quality_;
}

void ImageCompressor::setQuality(MCE, int quality) {
    REQUIRE_API_THREAD();
    REQUIRE(quality >= 10 && quality <= 101);

    if(quality != quality_) {
        quality_ = quality;
        qualityChanged_ = true;
        updateNotify(mce);
    }
}

void ImageCompressor::updateNotify(MCE) {
    REQUIRE_API_THREAD();

    imageUpdated_ = true;
    pump_(mce);
}

void ImageCompressor::sendCompressedImageNow(MCE,
    shared_ptr<HTTPRequest> httpRequest,
    uint64_t imgIdx,
    uint64_t shownImgIdx,
    bool patchOk,
    optional<FrameLogRequest> logRequest
) {
    REQUIRE_API_THREAD();

    flush(mce);

    steady_clock::time_point now = steady_clock::now();
    bool fullDue = now - lastFullImageTime_ >= FullImageInterval;
    bool unchanged = !fullDue && clientShowsCurrentImage_(shownImgIdx);
    bool patch =
        !fullDue && !unchanged && patchOk && compressedImage_.patch &&
        shownFrame_(shownImgIdx) == compressedImage_.patch->baseFrameIdx;

    CompressedImage image;
    char kind;
    if(unchanged) {
        image = unchangedImage_(compressedImage_);
        kind = 'U';
    } else if(patch) {
        image = *compressedImage_.patch;
        kind = 'P';
    } else {
        image = compressedImage_;
        kind = 'F';
        lastFullImageTime_ = now;
    }

    sentImages_.emplace_back(imgIdx, compressedImage_.frameIdx);
    if(sentImages_.size() > 32) {
        sentImages_.erase(sentImages_.begin());
    }

    // The page reads this in onload to tell full images from patches and to
    // place patches.
    vector<pair<string, string>> headers;
    headers.emplace_back(
        "Set-Cookie",
        "bsvimg=" + toString(imgIdx) + "_" + kind + "_" +
            toString(image.x) + "_" + toString(image.y) +
            "; path=" + cookiePath_
    );

    function<void(ostream&)> body = image.writeBody;

    if(frameLog_ && logRequest) {
        // Everything but the time the response was written is known now;
        // the line is completed and written by the HTTP thread.
        stringstream ss;
        ss << "{\"t\":" << formatMs(logRequest->arrivalMs);
        ss << ",\"win\":" << logRequest->window;
        ss << ",\"img\":" << logRequest->imgIdx;
        ss << ",\"ev\":" << logRequest->newEvents;
        ss << ",\"imm\":" << (logRequest->immediate ? 1 : 0);
        ss << ",\"frame\":" << image.frameIdx;
        ss << ",\"new\":" << (compressedImageUpdated_ ? 1 : 0);
        ss << ",\"same\":" << (unchanged ? 1 : 0);
        ss << ",\"patch\":" << (patch ? 1 : 0);
        if(patch) {
            ss << ",\"x\":" << image.x << ",\"y\":" << image.y;
        }
        ss << ",\"fmt\":\"" << image.mimeType.substr(6) << "\"";
        ss << ",\"q\":" << image.quality;
        ss << ",\"w\":" << image.width;
        ss << ",\"h\":" << image.height;
        ss << ",\"bytes\":" << image.length;
        ss << ",\"cap\":" << formatMs(image.captureMs);
        ss << ",\"cms\":" << formatMs(image.compressMs);
        ss << ",\"send\":" << formatMs(frameLog_->nowMs());
        string linePrefix = ss.str();

        shared_ptr<FrameLog> frameLog = frameLog_;
        body = [
            writeBody{image.writeBody},
            frameLog,
            linePrefix{move(linePrefix)}
        ](ostream& out) {
            writeBody(out);
            out.flush();
            bool ok = out.good();
            frameLog->writeLine(
                linePrefix +
                ",\"done\":" + formatMs(frameLog->nowMs()) +
                ",\"ok\":" + (ok ? "1" : "0") + "}"
            );
        };
    }

    httpRequest->sendResponse(
        200, image.mimeType, image.length, move(body), true, move(headers)
    );

    compressedImageUpdated_ = false;
    pump_(mce);
}

void ImageCompressor::sendCompressedImageWait(MCE,
    shared_ptr<HTTPRequest> httpRequest,
    uint64_t imgIdx,
    uint64_t shownImgIdx,
    bool patchOk,
    bool inputWait,
    optional<FrameLogRequest> logRequest
) {
    REQUIRE_API_THREAD();

    flush(mce);

    // Waiting only makes sense if the client already has the most recent
    // image (for example, it may have been sent in response to a request that
    // the client abandoned). Clients that do not tell which image they show
    // (shownImgIdx = 0) wait whenever no new image is available.
    bool wait = shownImgIdx == 0
        ? !compressedImageUpdated_
        : clientShowsCurrentImage_(shownImgIdx);
    if(!wait) {
        sendCompressedImageNow(
            mce, httpRequest, imgIdx, shownImgIdx, patchOk, logRequest
        );
    } else {
        shared_ptr<ImageCompressor> self = shared_from_this();
        waitTag_ = postDelayedTask(
            inputWait ? InputWaitTimeout : sendTimeout_,
            [self, httpRequest, imgIdx, shownImgIdx, patchOk, logRequest]() {
                REQUIRE_API_THREAD();
                self->sendCompressedImageNow(
                    mce, httpRequest, imgIdx, shownImgIdx, patchOk, logRequest
                );
            }
        );
    }
}

void ImageCompressor::resetSentImages() {
    REQUIRE_API_THREAD();
    sentImages_.clear();
}

void ImageCompressor::stopFetching() {
    REQUIRE_API_THREAD();
    fetchingStopped_ = true;
}

void ImageCompressor::flush(MCE) {
    REQUIRE_API_THREAD();

    if(waitTag_) {
        waitTag_->expedite();
    }
}

void ImageCompressor::setIframeSignal(MCE, int signal) {
    REQUIRE_API_THREAD();
    REQUIRE(signal >= 0 && signal < IframeSignalCount);

    if(iframeSignal_ != signal) {
        iframeSignal_ = signal;
        updateNotify(mce);
    }
}

void ImageCompressor::setCursorSignal(MCE, int signal) {
    REQUIRE_API_THREAD();
    REQUIRE(signal >= 0 && signal < CursorSignalCount);

    if(cursorSignal_ != signal) {
        cursorSignal_ = signal;
        updateNotify(mce);
    }
}

void ImageCompressor::afterConstruct_(shared_ptr<ImageCompressor> self) {
    shared_ptr<TaskQueue> taskQueue = TaskQueue::getActiveQueue();
    compressorThread_ = thread([this, taskQueue]() {
        ActiveTaskQueueLock activeTaskQueueLock(taskQueue);

        unique_lock<mutex> lock(compressorMutex_);
        while(true) {
            if(compressorShutdownScheduled_) {
                return;
            } else if(compressorTaskScheduled_) {
                compressorTaskScheduled_ = false;
                function<void()> task = compressorTask_;
                compressorTask_ = []() {};

                lock.unlock();
                task();
                lock = unique_lock<mutex>(compressorMutex_);
            } else {
                compressorCv_.wait(lock);
            }
        }
    });
}

tuple<vector<uint8_t>, size_t, size_t, size_t, size_t>
ImageCompressor::fetchImage_(MCE) {
    REQUIRE_API_THREAD();
    REQUIRE(!fetchingStopped_);

    vector<uint8_t> data;
    size_t width;
    size_t height;
    size_t viewWidth;
    size_t viewHeight;

    if(shared_ptr<ImageCompressorEventHandler> eventHandler = eventHandler_.lock()) {
        bool funcCalled = false;
        auto func = [&](
            const uint8_t* srcImage,
            size_t srcWidth,
            size_t srcHeight,
            size_t srcPitch
        ) {
            REQUIRE(!funcCalled);
            funcCalled = true;
            REQUIRE(srcWidth);
            REQUIRE(srcHeight);

            srcWidth = min(srcWidth, (size_t)16384);
            srcHeight = min(srcHeight, (size_t)16384);
            viewWidth = srcWidth;
            viewHeight = srcHeight;

            // Never as small as an unchanged image.
            width = max(srcWidth, UnchangedMaxWidth + 1);
            height = max(srcHeight, UnchangedMaxHeight + 1);

            while((int)(width % (size_t)IframeSignalCount) != iframeSignal_) {
                ++width;
            }
            while((int)(height % (size_t)CursorSignalCount) != cursorSignal_) {
                ++height;
            }

            data.resize(4 * width * height, (uint8_t)255);

            const uint8_t* srcLine = srcImage;
            uint8_t* line = data.data();
            for(size_t y = 0; y < srcHeight; ++y) {
                memcpy(line, srcLine, 4 * srcWidth - 1);
                srcLine += 4 * srcPitch;
                line += 4 * width;
            }
        };
        eventHandler->onImageCompressorFetchImage(func);
        REQUIRE(funcCalled);

        eventHandler->onImageCompressorRenderGUI(data, width, height);
    } else {
        data.resize(4, (uint8_t)255);
        width = 1;
        height = 1;
        viewWidth = 1;
        viewHeight = 1;
    }

    return {move(data), width, height, viewWidth, viewHeight};
}

optional<uint64_t> ImageCompressor::shownFrame_(uint64_t shownImgIdx) {
    REQUIRE_API_THREAD();

    if(shownImgIdx == 0) {
        return {};
    }
    for(const pair<uint64_t, uint64_t>& sent : sentImages_) {
        if(sent.first == shownImgIdx) {
            return sent.second;
        }
    }
    return {};
}

bool ImageCompressor::clientShowsCurrentImage_(uint64_t shownImgIdx) {
    REQUIRE_API_THREAD();

    return
        !compressedImageUpdated_ &&
        shownFrame_(shownImgIdx) == compressedImage_.frameIdx;
}

ImageCompressor::CompressedImage ImageCompressor::unchangedImage_(
    const CompressedImage& current
) {
    REQUIRE_API_THREAD();

    // Same signals as the current image: width % 2 and height % 3.
    size_t widthMod = current.width % (size_t)IframeSignalCount;
    size_t heightMod = current.height % (size_t)CursorSignalCount;
    optional<CompressedImage>& cached = unchangedImages_[widthMod][heightMod];
    if(!cached) {
        size_t width = 2 + widthMod;
        size_t height = 3 + heightMod;
        static_assert(UnchangedMaxWidth == 3 && UnchangedMaxHeight == 5);
        cached = whiteGIF(width, height);
        cached->quality = 0;
        cached->width = width;
        cached->height = height;
        cached->compressMs = 0.0;
    }

    CompressedImage ret = *cached;
    ret.frameIdx = current.frameIdx;
    ret.captureMs = current.captureMs;
    return ret;
}

void ImageCompressor::pump_(MCE) {
    REQUIRE_API_THREAD();

    if(
        fetchingStopped_ ||
        compressionInProgress_ ||
        !imageUpdated_ ||
        compressedImageUpdated_
    ) {
        return;
    }

    compressionInProgress_ = true;
    imageUpdated_ = false;

    int quality = quality_;
    uint64_t frameIdx = ++frameCount_;
    double captureMs = frameLog_ ? frameLog_->nowMs() : -1.0;

    vector<uint8_t> fetchedData;
    size_t imageWidth;
    size_t imageHeight;
    size_t viewWidth;
    size_t viewHeight;
    tie(fetchedData, imageWidth, imageHeight, viewWidth, viewHeight) =
        fetchImage_(mce);
    shared_ptr<const vector<uint8_t>> imageData =
        make_shared<const vector<uint8_t>>(move(fetchedData));

    // The patch of this frame is made against the previous frame, the one the
    // client most likely shows by the time this one is sent.
    // Only the views have to be the same size: when just a signal changes,
    // such as the mouse cursor while the page scrolls under it, the patch
    // brings the new signal.
    shared_ptr<const vector<uint8_t>> baseData;
    uint64_t baseFrameIdx = compressedImage_.frameIdx;
    size_t baseWidth = compressedImage_.width;
    if(
        compressedImageData_ &&
        compressedImage_.viewWidth == viewWidth &&
        compressedImage_.viewHeight == viewHeight
    ) {
        baseData = compressedImageData_;
    }
    if(qualityChanged_) {
        // Nothing in the view changed, so a patch would not show the new
        // quality.
        baseData.reset();
        qualityChanged_ = false;
    }

    shared_ptr<ImageCompressor> self = shared_from_this();
    shared_ptr<PNGCompressor> pngCompressor = pngCompressor_;
    function<void()> task = [
        self,
        pngCompressor,
        quality,
        frameIdx,
        captureMs,
        imageData,
        imageWidth,
        imageHeight,
        viewWidth,
        viewHeight,
        baseData,
        baseWidth,
        baseFrameIdx
    ]() {
        steady_clock::time_point compressStart = steady_clock::now();

        auto compress = [&](size_t x, size_t y, size_t w, size_t h) {
            const uint8_t* start = imageData->data() + 4 * (y * imageWidth + x);
            if(quality == 101) {
                return compressPNG_(start, w, h, imageWidth, pngCompressor);
            } else {
                return compressJPEG_(start, w, h, imageWidth, quality);
            }
        };

        CompressedImage compressedImage = compress(0, 0, imageWidth, imageHeight);
        compressedImage.frameIdx = frameIdx;
        compressedImage.quality = quality;
        compressedImage.width = imageWidth;
        compressedImage.height = imageHeight;
        compressedImage.viewWidth = viewWidth;
        compressedImage.viewHeight = viewHeight;
        compressedImage.captureMs = captureMs;
        compressedImage.compressMs = std::chrono::duration<double, std::milli>(
            steady_clock::now() - compressStart
        ).count();

        if(baseData) {
            steady_clock::time_point patchStart = steady_clock::now();
            optional<tuple<size_t, size_t, size_t, size_t>> rect = changedRect(
                *imageData, imageWidth, imageHeight, *baseData, baseWidth,
                viewWidth, viewHeight,
                UnchangedMaxWidth + 1, UnchangedMaxHeight + 1,
                (size_t)IframeSignalCount, (size_t)CursorSignalCount
            );
            if(rect) {
                size_t x, y, w, h;
                tie(x, y, w, h) = *rect;
                shared_ptr<CompressedImage> patch =
                    make_shared<CompressedImage>(compress(x, y, w, h));
                patch->frameIdx = frameIdx;
                patch->quality = quality;
                patch->width = w;
                patch->height = h;
                patch->captureMs = captureMs;
                patch->compressMs = std::chrono::duration<double, std::milli>(
                    steady_clock::now() - patchStart
                ).count();
                patch->x = x;
                patch->y = y;
                patch->baseFrameIdx = baseFrameIdx;
                compressedImage.patch = patch;
            }
        }

        postTask(
            self, &ImageCompressor::compressTaskDone_,
            mce, compressedImage, imageData
        );
    };

    {
        lock_guard<mutex> lock(compressorMutex_);
        REQUIRE(!compressorTaskScheduled_);
        compressorTask_ = task;
        compressorTaskScheduled_ = true;
    }
    compressorCv_.notify_one();
}

void ImageCompressor::compressTaskDone_(MCE,
    CompressedImage compressedImage,
    shared_ptr<const vector<uint8_t>> imageData
) {
    REQUIRE_API_THREAD();
    REQUIRE(compressionInProgress_);

    compressionInProgress_ = false;
    compressedImageUpdated_ = true;
    compressedImage_ = compressedImage;
    compressedImageData_ = imageData;

    flush(mce);
}

}
