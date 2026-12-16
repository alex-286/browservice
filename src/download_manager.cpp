#include "download_manager.hpp"

#include "temp_dir.hpp"

#include "include/cef_download_handler.h"

namespace browservice {

CompletedDownload::CompletedDownload(CKey,
    shared_ptr<TempDir> tempDir,
    PathStr path,
    string name
) {
    tempDir_ = tempDir;
    path_ = move(path);
    name_ = move(name);
}

CompletedDownload::~CompletedDownload() {
#ifdef _WIN32
    if(!DeleteFileW(path_.c_str())) {
        WARNING_LOG("Deleting file ", path_, " failed");
    }
#else
    if(unlink(path_.c_str())) {
        WARNING_LOG("Unlinking file ", path_, " failed");
    }
#endif
}

PathStr CompletedDownload::path() {
    REQUIRE_UI_THREAD();
    return path_;
}

string CompletedDownload::name() {
    REQUIRE_UI_THREAD();
    return name_;
}

namespace {

string failureReason(CefRefPtr<CefDownloadItem> downloadItem) {
    if(downloadItem->IsCanceled()) {
        return "canceled";
    }
    cef_download_interrupt_reason_t reason = downloadItem->GetInterruptReason();
    string text;
    switch(reason) {
        case CEF_DOWNLOAD_INTERRUPT_REASON_FILE_NO_SPACE:
            text = "no space left in the temporary directory";
            break;
        case CEF_DOWNLOAD_INTERRUPT_REASON_FILE_TOO_LARGE:
            text = "file too large";
            break;
        case CEF_DOWNLOAD_INTERRUPT_REASON_FILE_ACCESS_DENIED:
            text = "access to the temporary directory denied";
            break;
        case CEF_DOWNLOAD_INTERRUPT_REASON_FILE_FAILED:
            text = "writing the file failed";
            break;
        case CEF_DOWNLOAD_INTERRUPT_REASON_NETWORK_FAILED:
        case CEF_DOWNLOAD_INTERRUPT_REASON_NETWORK_TIMEOUT:
        case CEF_DOWNLOAD_INTERRUPT_REASON_NETWORK_DISCONNECTED:
        case CEF_DOWNLOAD_INTERRUPT_REASON_NETWORK_SERVER_DOWN:
            text = "network error";
            break;
        default:
            if(
                reason >= CEF_DOWNLOAD_INTERRUPT_REASON_SERVER_FAILED &&
                reason < CEF_DOWNLOAD_INTERRUPT_REASON_USER_CANCELED
            ) {
                text = "server error";
            } else {
                text = "interrupted";
            }
    }
    return text + " (Chromium interrupt reason " + toString((int)reason) + ")";
}

}

class DownloadManager::DownloadHandler : public CefDownloadHandler {
public:
    DownloadHandler(shared_ptr<DownloadManager> downloadManager) {
        downloadManager_ = downloadManager;
    }

    // CefDownloadHandler:
    virtual bool OnBeforeDownload(
        CefRefPtr<CefBrowser> browser,
        CefRefPtr<CefDownloadItem> downloadItem,
        const CefString& suggestedName,
        CefRefPtr<CefBeforeDownloadCallback> callback
    ) override {
        REQUIRE_UI_THREAD();
        REQUIRE(downloadItem->IsValid());

        uint32_t id = downloadItem->GetId();
        REQUIRE(!downloadManager_->infos_.count(id));
        DownloadInfo& info = downloadManager_->infos_[id];

        info.fileIdx = downloadManager_->nextFileIdx_++;
        info.name = suggestedName;
        info.startCallback = callback;
        info.cancelCallback = nullptr;
        info.progress = 0;

        downloadManager_->pending_.push(id);
        downloadManager_->pendingDownloadCountChanged_();

        return true;
    }

    virtual void OnDownloadUpdated(
        CefRefPtr<CefBrowser> browser,
        CefRefPtr<CefDownloadItem> downloadItem,
        CefRefPtr<CefDownloadItemCallback> callback
    ) override {
        REQUIRE_UI_THREAD();
        REQUIRE(downloadItem->IsValid());

        uint32_t id = downloadItem->GetId();
        if(!downloadManager_->infos_.count(id)) {
            return;
        }
        DownloadInfo& info = downloadManager_->infos_[id];
        if(info.startCallback) {
            return;
        }
        info.cancelCallback = callback;

        if(downloadItem->IsComplete()) {
            shared_ptr<CompletedDownload> file = CompletedDownload::create(
                downloadManager_->tempDir_,
                downloadManager_->getFilePath_(info.fileIdx),
                move(info.name)
            );
            downloadManager_->infos_.erase(id);
            postTask(
                downloadManager_->eventHandler_,
                &DownloadManagerEventHandler::onDownloadCompleted,
                file
            );
        } else if(!downloadItem->IsInProgress()) {
            // Chromium writes the file already while it waits for the Download
            // button, but reports a failure there (such as a full temporary
            // directory) only after the download has been accepted.
            WARNING_LOG(
                "Download of file '", info.name, "' failed: ",
                failureReason(downloadItem)
            );
            info.cancelCallback->Cancel();
            downloadManager_->unlinkFile_(info.fileIdx);
            downloadManager_->infos_.erase(id);
            postTask(
                downloadManager_->eventHandler_,
                &DownloadManagerEventHandler::onDownloadFailed
            );
        } else {
            info.progress = downloadItem->GetPercentComplete();
            if(info.progress == -1) {
                info.progress = 50;
            }
            info.progress = max(0, min(100, info.progress));
        }
        downloadManager_->downloadProgressChanged_();
    }

private:
    shared_ptr<DownloadManager> downloadManager_;

    IMPLEMENT_REFCOUNTING(DownloadHandler);
};

DownloadManager::DownloadManager(CKey,
    weak_ptr<DownloadManagerEventHandler> eventHandler
) {
    REQUIRE_UI_THREAD();

    eventHandler_ = eventHandler;
    nextFileIdx_ = 1;
}

DownloadManager::~DownloadManager() {
    for(const auto& p : infos_) {
        const DownloadInfo& info = p.second;
        if(!info.startCallback) {
            if(info.cancelCallback) {
                info.cancelCallback->Cancel();
            }
            unlinkFile_(info.fileIdx);
        }
    }
}

void DownloadManager::acceptPendingDownload() {
    REQUIRE_UI_THREAD();

    if(!pending_.empty()) {
        uint32_t id = pending_.front();
        pending_.pop();
        pendingDownloadCountChanged_();

        REQUIRE(infos_.count(id));
        DownloadInfo& info = infos_[id];
        
        PathStr path = getFilePath_(info.fileIdx);

        REQUIRE(info.startCallback);
        info.startCallback->Continue(path, false);
        info.startCallback = nullptr;

        downloadProgressChanged_();
    }
}

CefRefPtr<CefDownloadHandler> DownloadManager::createCefDownloadHandler() {
    REQUIRE_UI_THREAD();
    return new DownloadHandler(shared_from_this());
}

PathStr DownloadManager::getFilePath_(int fileIdx) {
    if(!tempDir_) {
        tempDir_ = TempDir::create();
    }

    return tempDir_->path() + PathSep + PATHSTR("file_") + toPathStr(fileIdx) + PATHSTR(".bin");
}

void DownloadManager::unlinkFile_(int fileIdx) {
    PathStr path = getFilePath_(fileIdx);
#ifdef _WIN32
    if(!DeleteFileW(path.c_str())) {
        WARNING_LOG("Deleting file ", path, " failed");
    }
#else
    if(unlink(path.c_str())) {
        WARNING_LOG("Unlinking file ", path, " failed");
    }
#endif
}

void DownloadManager::pendingDownloadCountChanged_() {
    postTask(
        eventHandler_,
        &DownloadManagerEventHandler::onPendingDownloadCountChanged,
        (int)pending_.size()
    );
}

void DownloadManager::downloadProgressChanged_() {
    vector<pair<int, int>> pairs;
    for(const auto& elem : infos_) {
        if(!elem.second.startCallback) {
            pairs.emplace_back(elem.second.fileIdx, elem.second.progress);
        }
    }
    sort(pairs.begin(), pairs.end());
    vector<int> progress;
    for(pair<int, int> p : pairs) {
        progress.push_back(p.second);
    }
    postTask(
        eventHandler_,
        &DownloadManagerEventHandler::onDownloadProgressChanged,
        progress
    );
}

}
