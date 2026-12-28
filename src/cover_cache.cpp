#include "ui_common.hpp"

namespace sl {
void MainWindow::release_thumb_cache() {
    ++thumb_generation_;
    std::vector<RowThumb>().swap(row_thumbs_);
    std::vector<std::string>().swap(thumb_requested_urls_);
    decltype(failed_thumbs_){}.swap(failed_thumbs_);
    std::lock_guard lock(pending_thumbs_mtx_);
    std::vector<PendingThumb>().swap(pending_thumbs_);
}

Gdiplus::Bitmap* MainWindow::find_or_request_thumb(const std::string& url) {
    if (view_mode_ != ViewMode::Full || url.empty() || hidden_to_tray_) return nullptr;
    for (auto& rt : row_thumbs_) {
        if (rt.url == url) {
            rt.last_used = ++thumb_use_seq_;
            return rt.bmp.get();
        }
    }
    const auto now = GetTickCount64();
    std::erase_if(failed_thumbs_, [now](const auto& entry) { return entry.second <= now; });
    for (const auto& failed : failed_thumbs_) if (failed.first == url) return nullptr;
    // One viewport of outstanding requests. The next completion triggers another paint.
    if (thumb_requested_urls_.size() >= 12 ||
        std::find(thumb_requested_urls_.begin(), thumb_requested_urls_.end(), url) != thumb_requested_urls_.end()) return nullptr;
    const uint64_t gen = thumb_generation_.load();
    auto core = core_;
    if (core->jobs.post_low([this, core, hwnd = hwnd_, url, gen] {
        if (gen != thumb_generation_.load() || !core->ui_alive.load()) return;
        std::vector<uint8_t> bytes;
        std::string err;
        if (!http_download_bytes(url, bytes, err, 6000)) bytes.clear();
        {
            std::lock_guard lock(pending_thumbs_mtx_);
            if (!core->ui_alive.load() || gen != thumb_generation_.load()) return;
            pending_thumbs_.push_back(PendingThumb{gen, url, std::move(bytes)});
        }
        PostMessageW(hwnd, WM_APP_THUMB_READY, 0, 0);
    })) thumb_requested_urls_.push_back(url);
    return nullptr;
}

void MainWindow::start_cover_fetch(const std::string& url) {
    const uint64_t gen = ++core_->cover_req_gen;
    auto core = core_;
    // Suppress duplicate downloads while position and metadata events keep arriving.
    cover_retry_tick_ = UINT64_MAX;
    if (!core->jobs.post([core, url, gen, hwnd = hwnd_] {
        if (gen != core->cover_req_gen.load()) return;
        std::vector<uint8_t> bytes;
        std::string err;
        if (!http_download_bytes(url, bytes, err, 10000)) bytes.clear();
        {
            std::lock_guard lock(core->pending_cover_mtx);
            if (gen != core->cover_req_gen.load() || !core->ui_alive.load()) return;
            core->pending_cover_bytes = std::move(bytes);
            core->pending_cover_url = url;
        }
        PostMessageW(hwnd, WM_APP_COVER_READY, 0, 0);
    })) cover_retry_tick_ = GetTickCount64() + 2000;
}

void MainWindow::start_track_enrichment(const std::string& uri, bool need_meta) {
    auto core = core_;
    if (core->jobs.post([core, uri, need_meta] {
        if (core->shutting_down.load() || core->soloist.snapshot().track_uri != uri) return;
        if (need_meta) {
            std::string artist, album, cover;
            if (core->api.fetch_current_track_meta(uri, artist, album, cover)) {
                core->soloist.set_enrichment(uri, artist, album, cover);
            }
        }
        if (core->shutting_down.load()) return;
        auto results = core->api.check_saved_tracks({uri});
        if (!results.empty() && results.front() >= 0) core->soloist.set_liked_state(uri, results.front());
    })) enriching_uri_ = uri;
}
} // namespace sl
