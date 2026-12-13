#include "frame_log.hpp"

namespace retrojsvice {

shared_ptr<FrameLog> FrameLog::open(string path) {
    unique_ptr<ofstream> file = make_unique<ofstream>(
        path, std::ios::out | std::ios::app | std::ios::binary
    );
    if(!file->is_open()) {
        return nullptr;
    }
    return FrameLog::create(move(file));
}

FrameLog::FrameLog(CKey, unique_ptr<ofstream> file) {
    start_ = steady_clock::now();
    file_ = move(file);

    stringstream ss;
    ss << "{\"log\":\"retrojsvice-frame-log\",\"version\":1}";
    writeLine(ss.str());
}

double FrameLog::nowMs() const {
    return std::chrono::duration<double, std::milli>(
        steady_clock::now() - start_
    ).count();
}

void FrameLog::writeLine(const string& line) {
    lock_guard<mutex> lock(mutex_);
    *file_ << line << '\n';
    file_->flush();
}

}
