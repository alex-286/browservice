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

using Rect = ImageCompressor::Rect;

// The rectangle [x0, x1) x [y0, y1), cut to the image (width x height) and
// grown so that its width and height keep the signals of the image
// (width % widthMod, height % heightMod) and stay at least minWidth x
// minHeight.
Rect signalRect(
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

    return Rect{x0, y0, x1 - x0, y1 - y0};
}

// The smallest rectangle outside of which the views in image a (width x
// height) and the base image b (bWidth wide) are equal, or empty if they are
// equal. Both images hold a view of viewWidth x viewHeight; only their padding,
// which carries the signals, may differ.
optional<Rect> changedRect(
    const vector<uint8_t>& a,
    size_t width,
    size_t height,
    const vector<uint8_t>& b,
    size_t bWidth,
    size_t viewWidth,
    size_t viewHeight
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
        return {};
    }
    return Rect{x0, y0, x1 - x0, y1 - y0};
}

size_t area(const Rect& r) {
    return r.w * r.h;
}

bool contains(const Rect& outer, const Rect& inner) {
    return
        outer.x <= inner.x && outer.y <= inner.y &&
        outer.x + outer.w >= inner.x + inner.w &&
        outer.y + outer.h >= inner.y + inner.h;
}

Rect boundingRect(const Rect& a, const Rect& b) {
    size_t x0 = min(a.x, b.x);
    size_t y0 = min(a.y, b.y);
    size_t x1 = max(a.x + a.w, b.x + b.w);
    size_t y1 = max(a.y + a.h, b.y + b.h);
    return Rect{x0, y0, x1 - x0, y1 - y0};
}

// The parts of r outside of cut, as at most 4 rectangles: above, below, left
// and right of it.
vector<Rect> subtractRect(const Rect& r, const Rect& cut) {
    size_t rx1 = r.x + r.w;
    size_t ry1 = r.y + r.h;
    size_t cx1 = cut.x + cut.w;
    size_t cy1 = cut.y + cut.h;
    if(cut.x >= rx1 || cx1 <= r.x || cut.y >= ry1 || cy1 <= r.y) {
        return {r};
    }
    vector<Rect> ret;
    size_t y0 = max(r.y, cut.y);
    size_t y1 = min(ry1, cy1);
    if(cut.y > r.y) {
        ret.push_back(Rect{r.x, r.y, r.w, cut.y - r.y});
    }
    if(cy1 < ry1) {
        ret.push_back(Rect{r.x, cy1, r.w, ry1 - cy1});
    }
    if(cut.x > r.x) {
        ret.push_back(Rect{r.x, y0, cut.x - r.x, y1 - y0});
    }
    if(cx1 < rx1) {
        ret.push_back(Rect{cx1, y0, rx1 - cx1, y1 - y0});
    }
    return ret;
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
    REQUIRE(quality >= 10 && quality <= AutoQuality);
    REQUIRE(pngThreads >= 1);

    eventHandler_ = eventHandler;
    cookiePath_ = move(cookiePath);
    sendTimeout_ = sendTimeout;

    quality_ = quality;
    frameLog_ = frameLog;
    frameCount_ = 0;

    iframeSignal_ = 1;
    cursorSignal_ = 1;

    clientPatchOk_ = false;
    autoJPEGQuality_ = AutoMaxJPEGQuality;
    autoSamplesMs_ = 0.0;
    framesSinceLargeChange_ = AutoMotionFrames;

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
    REQUIRE(quality >= 10 && quality <= AutoQuality);

    if(quality != quality_) {
        quality_ = quality;
        qualityChanged_ = true;
        updateNotify(mce);
    }
}

void ImageCompressor::updateNotify(MCE) {
    REQUIRE_API_THREAD();

    if(!imageUpdated_) {
        firstUpdateTime_ = steady_clock::now();
    }
    imageUpdated_ = true;
    pump_(mce);
}

void ImageCompressor::scrollInput() {
    REQUIRE_API_THREAD();

    lastScrollInputTime_ = steady_clock::now();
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

    // Keep track of the parts of the client's picture that came as JPEG.
    bool lossy = image.quality >= 10 && image.quality <= 100;
    if(kind == 'F') {
        clientLossyRects_.clear();
        if(lossy) {
            // The padding beyond the view lies outside the client's window.
            clientLossyRects_.push_back(Rect{0, 0, image.viewWidth, image.viewHeight});
        }
    } else if(kind == 'P') {
        Rect rect{image.x, image.y, image.width, image.height};
        vector<Rect> rects;
        if(lossy) {
            // A part that keeps changing (a video) comes as the same patch
            // again and again.
            bool covered = false;
            for(const Rect& old : clientLossyRects_) {
                covered = covered || contains(old, rect);
            }
            if(covered) {
                rects = clientLossyRects_;
            } else {
                for(const Rect& old : clientLossyRects_) {
                    if(!contains(rect, old)) {
                        rects.push_back(old);
                    }
                }
                rects.push_back(rect);
            }
        } else {
            for(const Rect& old : clientLossyRects_) {
                for(const Rect& rest : subtractRect(old, rect)) {
                    rects.push_back(rest);
                }
            }
        }
        // Many small pieces: keep their bounding rectangle, which may also
        // cover parts that are not JPEG.
        if(rects.size() > 16) {
            Rect all = rects[0];
            for(const Rect& r : rects) {
                all = boundingRect(all, r);
            }
            rects = {all};
        }
        clientLossyRects_ = move(rects);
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

    bool autoMode = quality_ == AutoQuality;
    if(autoMode && lossy && kind != 'U') {
        lossySends_.push_back({imgIdx, now, image.length, image.quality});
        if(lossySends_.size() > 8) {
            lossySends_.erase(lossySends_.begin());
        }
    }

    httpRequest->sendResponse(
        200, image.mimeType, image.length, move(body), true, move(headers)
    );

    compressedImageUpdated_ = false;
    // An unchanged image does not put off the refresh: the client gets one for
    // every mouse movement over a page that stands still.
    if(autoMode && kind != 'U' && !clientLossyRects_.empty()) {
        scheduleRefresh_(mce);
    }
    pump_(mce);
}

void ImageCompressor::scheduleRefresh_(MCE) {
    REQUIRE_API_THREAD();

    weak_ptr<ImageCompressor> weakSelf = shared_from_this();
    refreshTag_ = postDelayedTask(AutoRefreshDelay, [weakSelf]() {
        REQUIRE_API_THREAD();
        if(shared_ptr<ImageCompressor> self = weakSelf.lock()) {
            self->refresh_(mce);
        }
    });
}

void ImageCompressor::refresh_(MCE) {
    REQUIRE_API_THREAD();

    if(
        quality_ != AutoQuality ||
        clientLossyRects_.empty() ||
        fetchingStopped_ ||
        !compressedImageData_
    ) {
        return;
    }
    if(compressionInProgress_ || imageUpdated_ || compressedImageUpdated_) {
        // A newer frame is on its way; sending it schedules the next refresh.
        return;
    }
    if(!startRefresh_(mce, false)) {
        // The JPEG parts are still moving.
        scheduleRefresh_(mce);
    }
}

bool ImageCompressor::startRefresh_(MCE, bool onlyDuringMotion) {
    REQUIRE_API_THREAD();
    REQUIRE(!compressionInProgress_);

    if(
        quality_ != AutoQuality ||
        clientLossyRects_.empty() ||
        fetchingStopped_ ||
        !compressedImageData_
    ) {
        return false;
    }

    size_t imageWidth = compressedImage_.width;
    size_t imageHeight = compressedImage_.height;
    optional<Rect> refreshRect;
    if(optional<Rect> motion = motionRect_()) {
        // Only the JPEG parts outside the moving part, one at a time, as a
        // patch: a full image would send the moving part too.
        if(!clientPatchOk_) {
            return false;
        }
        for(const Rect& lossy : clientLossyRects_) {
            for(const Rect& still : subtractRect(lossy, *motion)) {
                if(!refreshRect || area(still) > area(*refreshRect)) {
                    refreshRect = still;
                }
            }
        }
        if(!refreshRect) {
            return false;
        }
    } else {
        if(onlyDuringMotion) {
            return false;
        }
        Rect all = clientLossyRects_[0];
        for(const Rect& r : clientLossyRects_) {
            all = boundingRect(all, r);
        }
        // A refresh of more than half the view goes out as a full image. So
        // does one at the top left corner: IE5 does not show a patch at (0, 0),
        // where it only moves to the front without changing its position.
        bool asFullImage =
            2 * area(all) > imageWidth * imageHeight ||
            (all.x == 0 && all.y == 0);
        if(!asFullImage) {
            refreshRect = all;
        }
    }

    // Send the frame the client shows again, with these JPEG parts as PNG.
    compressionInProgress_ = true;
    startCompression_(
        mce,
        compressedImageData_,
        imageWidth,
        imageHeight,
        compressedImage_.viewWidth,
        compressedImage_.viewHeight,
        true,
        refreshRect
    );
    return true;
}

optional<ImageCompressor::Rect> ImageCompressor::motionRect_() {
    REQUIRE_API_THREAD();

    steady_clock::time_point now = steady_clock::now();
    recentChanges_.erase(
        remove_if(
            recentChanges_.begin(),
            recentChanges_.end(),
            [&](const pair<steady_clock::time_point, Rect>& change) {
                return now - change.first >= AutoRefreshDelay;
            }
        ),
        recentChanges_.end()
    );
    optional<Rect> ret;
    for(const pair<steady_clock::time_point, Rect>& change : recentChanges_) {
        ret = ret ? boundingRect(*ret, change.second) : change.second;
    }
    return ret;
}

void ImageCompressor::addAutoSample_(MCE, uint64_t shownImgIdx) {
    REQUIRE_API_THREAD();

    // The client asks for the next image as soon as it has shown the last
    // one, so the time since sending it covers the transfer and decoding.
    for(const LossySend& sent : lossySends_) {
        if(sent.imgIdx == shownImgIdx) {
            if(sent.quality == autoJPEGQuality_) {
                double ms = std::chrono::duration<double, std::milli>(
                    steady_clock::now() - sent.sendTime
                ).count();
                autoSamples_.emplace_back(ms, (double)sent.bytes);
                autoSamplesMs_ += ms;
                if(
                    autoSamples_.size() >= AutoCycleSamples ||
                    (
                        autoSamples_.size() >= AutoMinCycleSamples &&
                        autoSamplesMs_ >= AutoCycleSamplesMs
                    )
                ) {
                    adaptAutoQuality_(mce);
                }
            }
            break;
        }
    }
}

void ImageCompressor::adaptAutoQuality_(MCE) {
    REQUIRE_API_THREAD();

    // Medians: a single image that takes long (a busy network or client) must
    // not decide, because a quality step changes the time by only about 10%.
    vector<double> msSamples;
    vector<double> bytesSamples;
    for(const pair<double, double>& sample : autoSamples_) {
        msSamples.push_back(sample.first);
        bytesSamples.push_back(sample.second);
    }
    autoSamples_.clear();
    autoSamplesMs_ = 0.0;
    auto median =[](vector<double>& values) {
        size_t mid = values.size() / 2;
        nth_element(values.begin(), values.begin() + mid, values.end());
        return values[mid];
    };
    double ms = median(msSamples);
    double bytes = median(bytesSamples);

    steady_clock::time_point now = steady_clock::now();
    if(autoTrial_) {
        AutoTrial trial = *autoTrial_;
        autoTrial_.reset();
        double bytesSaved = 1.0 - bytes / max(trial.bytes, 1.0);
        double timeSaved = 1.0 - ms / max(trial.ms, 1.0);
        if(bytesSaved <= 0.0 || timeSaved < bytesSaved * AutoTrialMinShare) {
            // Smaller images did not arrive correspondingly sooner: the
            // client's decoding, not the network, is the bottleneck.
            autoJPEGQuality_ = trial.quality;
            autoHoldUntil_ = now + AutoTrialHold;
            return;
        }
    }

    if(
        ms > AutoSlowCycleMs &&
        autoJPEGQuality_ > AutoMinJPEGQuality &&
        now >= autoHoldUntil_
    ) {
        // One step for every doubling of the time above AutoSlowCycleMs: on a
        // slow link, the quality reaches its level within a few seconds.
        int steps = 1;
        for(double limit = 2.0 * AutoSlowCycleMs; ms >= limit; limit *= 2.0) {
            ++steps;
        }
        autoTrial_ = AutoTrial{autoJPEGQuality_, ms, bytes};
        autoJPEGQuality_ = max(
            autoJPEGQuality_ - steps * AutoJPEGQualityStep, AutoMinJPEGQuality
        );
    } else if(ms < AutoFastCycleMs && autoJPEGQuality_ < AutoMaxJPEGQuality) {
        autoJPEGQuality_ += AutoJPEGQualityStep;
    }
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

    clientPatchOk_ = patchOk;
    if(quality_ == AutoQuality && !inputWait && shownImgIdx != 0) {
        addAutoSample_(mce, shownImgIdx);
    }

    // Waiting only makes sense if the client already has the most recent
    // image (for example, it may have been sent in response to a request that
    // the client abandoned). Clients that do not tell which image they show
    // (shownImgIdx = 0) wait whenever no new image is available. A request
    // that brings input also waits if the most recent image was sent already:
    // the client gave it up to send the input, and sending it again would cost
    // the whole transfer once more (on a slow link, seconds), although the
    // picture that the input changes follows within a few frames.
    bool wait = shownImgIdx == 0 || inputWait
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
    lossySends_.clear();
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

    // While a part of the view keeps changing, the JPEG parts outside of it
    // become sharp before the next frame.
    if(startRefresh_(mce, true)) {
        return;
    }

    compressionInProgress_ = true;
    imageUpdated_ = false;

    vector<uint8_t> fetchedData;
    size_t imageWidth;
    size_t imageHeight;
    size_t viewWidth;
    size_t viewHeight;
    tie(fetchedData, imageWidth, imageHeight, viewWidth, viewHeight) =
        fetchImage_(mce);
    startCompression_(
        mce,
        make_shared<const vector<uint8_t>>(move(fetchedData)),
        imageWidth,
        imageHeight,
        viewWidth,
        viewHeight,
        false,
        {}
    );
}

void ImageCompressor::startCompression_(MCE,
    shared_ptr<const vector<uint8_t>> imageData,
    size_t imageWidth,
    size_t imageHeight,
    size_t viewWidth,
    size_t viewHeight,
    bool refresh,
    optional<Rect> refreshRect
) {
    REQUIRE_API_THREAD();
    REQUIRE(compressionInProgress_);

    int quality = quality_;
    bool autoMode = quality == AutoQuality;
    int jpegQuality = quality;
    bool motion = false;
    if(!refresh) {
        steady_clock::time_point now = steady_clock::now();
        // A page that stood still in between ends the motion.
        bool busy = firstUpdateTime_ - lastCaptureTime_ < AutoMotionGap;
        if(!busy) {
            framesSinceLargeChange_ = AutoMotionFrames;
        }
        motion =
            (busy && framesSinceLargeChange_ < AutoMotionFrames) ||
            now - lastScrollInputTime_ < AutoScrollMotionTime;
        lastCaptureTime_ = now;
    }
    if(autoMode) {
        jpegQuality = autoJPEGQuality_;
    }

    uint64_t frameIdx = ++frameCount_;
    double captureMs = frameLog_ ? frameLog_->nowMs() : -1.0;

    // The patch of this frame is made against the previous frame, the one the
    // client most likely shows by the time this one is sent. A refresh sends
    // the same pixels again, so its patch is the part the client shows as JPEG.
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
    if(qualityChanged_ && !refresh) {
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
        autoMode,
        jpegQuality,
        motion,
        refresh,
        refreshRect,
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
        // A patch keeps the image size signals of the frame (width % 2, height
        // % 3) and is larger than an unchanged image.
        auto patchRect = [&](size_t x0, size_t y0, size_t x1, size_t y1) {
            return signalRect(
                x0, y0, x1, y1, imageWidth, imageHeight,
                UnchangedMaxWidth + 1, UnchangedMaxHeight + 1,
                (size_t)IframeSignalCount, (size_t)CursorSignalCount
            );
        };

        steady_clock::time_point rectStart = steady_clock::now();
        // The part that changed; without a base frame (the view size
        // changed), all of it.
        optional<Rect> change;
        optional<Rect> rect;
        if(refresh) {
            // The part the client shows as JPEG may come from patches of
            // frames with other signals, so it is fitted to this frame.
            if(refreshRect) {
                rect = patchRect(
                    refreshRect->x, refreshRect->y,
                    refreshRect->x + refreshRect->w,
                    refreshRect->y + refreshRect->h
                );
            }
        } else if(baseData) {
            change = changedRect(
                *imageData, imageWidth, imageHeight, *baseData, baseWidth,
                viewWidth, viewHeight
            );
            // Nothing changed (only a signal): the smallest patch at the top
            // left corner.
            Rect c = change.value_or(Rect{0, 0, 0, 0});
            rect = patchRect(c.x, c.y, c.x + c.w, c.y + c.h);
            if(change) {
                // The patch, a little larger, is what the client gets.
                change = rect;
            }
        } else {
            change = Rect{0, 0, imageWidth, imageHeight};
        }
        double rectMs = std::chrono::duration<double, std::milli>(
            steady_clock::now() - rectStart
        ).count();

        // JPEG only for large changes in quick succession (automatic quality);
        // a single change, such as a newly loaded page or a typed letter, stays
        // sharp. Without a base frame, the change is not known.
        bool large =
            !refresh && baseData && rect &&
            area(*rect) * AutoLargeChangeDiv >= imageWidth * imageHeight;
        int frameQuality = quality;
        if(autoMode) {
            frameQuality = motion && large ? jpegQuality : 101;
        }

        // A patch of more than half the view goes out as a full image, except
        // a JPEG patch in the automatic quality: the rest of the view, which
        // stays the same, keeps its picture (for example the text around a
        // video), and the client sends no full image.
        bool lossyAuto = autoMode && frameQuality != 101;
        if(
            !refresh && rect &&
            2 * area(*rect) > imageWidth * imageHeight &&
            !(lossyAuto && area(*rect) < imageWidth * imageHeight)
        ) {
            rect.reset();
        }

        auto compress = [&](size_t x, size_t y, size_t w, size_t h) {
            const uint8_t* start = imageData->data() + 4 * (y * imageWidth + x);
            if(frameQuality == 101) {
                return compressPNG_(start, w, h, imageWidth, pngCompressor);
            } else {
                return compressJPEG_(start, w, h, imageWidth, frameQuality);
            }
        };

        steady_clock::time_point compressStart = steady_clock::now();
        CompressedImage compressedImage = compress(0, 0, imageWidth, imageHeight);
        compressedImage.frameIdx = frameIdx;
        compressedImage.quality = frameQuality;
        compressedImage.width = imageWidth;
        compressedImage.height = imageHeight;
        compressedImage.viewWidth = viewWidth;
        compressedImage.viewHeight = viewHeight;
        compressedImage.captureMs = captureMs;
        compressedImage.largeChange = large;
        compressedImage.changeRect = change;
        compressedImage.compressMs = std::chrono::duration<double, std::milli>(
            steady_clock::now() - compressStart
        ).count();

        if(baseData && rect) {
            steady_clock::time_point patchStart = steady_clock::now();
            shared_ptr<CompressedImage> patch = make_shared<CompressedImage>(
                compress(rect->x, rect->y, rect->w, rect->h)
            );
            patch->frameIdx = frameIdx;
            patch->quality = frameQuality;
            patch->width = rect->w;
            patch->height = rect->h;
            patch->captureMs = captureMs;
            patch->compressMs = rectMs + std::chrono::duration<double, std::milli>(
                steady_clock::now() - patchStart
            ).count();
            patch->x = rect->x;
            patch->y = rect->y;
            patch->baseFrameIdx = baseFrameIdx;
            compressedImage.patch = patch;
        }

        postTask(
            self, &ImageCompressor::compressTaskDone_,
            mce, compressedImage, imageData, refresh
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
    shared_ptr<const vector<uint8_t>> imageData,
    bool refresh
) {
    REQUIRE_API_THREAD();
    REQUIRE(compressionInProgress_);

    compressionInProgress_ = false;
    compressedImageUpdated_ = true;
    // A refresh shows no change of the page, so it neither starts nor ends
    // the motion.
    if(!refresh) {
        if(compressedImage.largeChange) {
            framesSinceLargeChange_ = 0;
        } else if(framesSinceLargeChange_ < AutoMotionFrames) {
            ++framesSinceLargeChange_;
        }
        if(quality_ == AutoQuality && compressedImage.changeRect) {
            recentChanges_.emplace_back(lastCaptureTime_, *compressedImage.changeRect);
            // (drops the changes that are too old)
            motionRect_();
        }
    }
    compressedImage_ = compressedImage;
    compressedImageData_ = imageData;

    flush(mce);
}

}
