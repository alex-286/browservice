#pragma once

#include "common.hpp"

namespace retrojsvice {

// Optional log of image responses for performance measurements (option
// frame-log). Writes one JSON object per line and image response, so that the
// time spent waiting for a frame, compressing it, sending it and in the client
// (the gap until the next image request) can be told apart. All times are
// milliseconds since the log was opened.
class FrameLog {
SHARED_ONLY_CLASS(FrameLog);
public:
    // Returns nullptr if the file cannot be opened for writing.
    static shared_ptr<FrameLog> open(string path);

    // Private constructor.
    FrameLog(CKey, unique_ptr<ofstream> file);

    double nowMs() const;

    // May be called from any thread.
    void writeLine(const string& line);

private:
    steady_clock::time_point start_;
    mutex mutex_;
    unique_ptr<ofstream> file_;
};

// What the window knows about an image request when it hands it to the image
// compressor.
struct FrameLogRequest {
    uint64_t window;
    uint64_t imgIdx;
    uint64_t newEvents;
    bool immediate;
    double arrivalMs;
};

}
