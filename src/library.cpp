#include "ui_common.hpp"

namespace sl {
namespace {

using Core = std::shared_ptr<SharedCore>;

void notify_list(const Core& core, HWND hwnd) {
    if (core->ui_alive.load() && IsWindow(hwnd)) PostMessageW(hwnd, WM_APP_LIST_READY, 0, 0);
}

void report_error(const Core& core, HWND hwnd, const std::string& error) {
    if (!core->ui_alive.load() || error.empty() || !IsWindow(hwnd)) return;
    auto* payload = new ToastPayload{error, 2, 2800};
    if (!PostMessageW(hwnd, WM_APP_TOAST, 0, reinterpret_cast<LPARAM>(payload))) delete payload;
}

template <class Job>
void submit(const Core& core, HWND hwnd, ListRequest req, Job job) {
    InvalidateRect(hwnd, nullptr, FALSE);
    if (core->jobs.post([core, req, job = std::move(job)] {
        {
            std::lock_guard lock(core->list_mtx);
            if (!req.current(*core)) return;
        }
        job();
    })) return;
    const std::string error = "Слишком много запросов. Повторите попытку";
    {
        std::lock_guard lock(core->list_mtx);
        if (!req.current(*core)) return;
        req.finish(*core, error);
        if (req.area == ListRequest::Main && core->full_lyrics_loading) {
            core->full_lyrics_loading = false;
            core->full_lyrics.error = error;
        }
    }
    report_error(core, hwnd, error);
}

void sync_likes(const Core& core, HWND hwnd, ListRequest req, std::vector<std::string> uris) {
    if (uris.empty() || !core->api.is_signed_in()) return;
    core->jobs.post([core, hwnd, req, uris = std::move(uris)] {
        {
            std::lock_guard lock(core->list_mtx);
            if (!req.current(*core)) return;
        }
        auto states = core->api.check_saved_tracks(uris);
        {
            std::lock_guard lock(core->list_mtx);
            if (!req.current(*core)) return;
            for (auto* list : {&core->full_main_items, &core->search_items, &core->lib_items}) {
                for (auto& track : *list) {
                    if (track.is_liked != -1) continue; // Keep newer user actions.
                    for (size_t i = 0; i < states.size(); ++i) {
                        if (states[i] != -1 && track.uri == uris[i]) {
                            track.is_liked = states[i];
                            break;
                        }
                    }
                }
            }
            ++core->list_revision;
        }
        notify_list(core, hwnd);
    });
}

constexpr int page_size = TrackPageRequest::page_size;

template <class Fetch>
void load_track_page(const Core& core, HWND hwnd, const std::string& title,
                     const std::string& context, bool append, Fetch fetch) {
    auto request = TrackPageRequest::begin(*core, title, context, append);
    if (!request) return;
    submit(core, hwnd, request->owner, [core, hwnd, request = *request, fetch = std::move(fetch)] {
        std::string error;
        auto page = fetch(core->api, request.offset, error);
        std::vector<std::string> unknown;
        for (const auto& track : page.items) {
            if (track.is_liked == -1) unknown.push_back(track.uri);
        }
        if (!request.commit(*core, std::move(page), error)) return;
        notify_list(core, hwnd);
        if (request.offset > 0 && !error.empty()) report_error(core, hwnd, error);
        if (error.empty()) sync_likes(core, hwnd, request.owner, std::move(unknown));
    });
}

} // namespace

void MainWindow::do_search(const std::string& query) {
    std::string q = trim(query);
    if (q.empty()) return;
    last_search_query_ = q;
    {
        std::lock_guard lock(config_mutex);
        remember_query(core_->cfg.search_history, q);
    }
    list_scroll_ = 0;
    auto core = core_;
    ListRequest req;
    {
        std::lock_guard lock(core->list_mtx);
        req = ListRequest::begin(*core, view_mode_ == ViewMode::Full);
        core->search_items.clear();
        ++core->list_revision;
        if (req.area == ListRequest::Main) {
            core->full_header_title = "Поиск: " + q;
            core->full_context_uri.clear();
            core->full_has_more = false;
        }
    }
    submit(core, hwnd_, req, [core, hwnd = hwnd_, q, req] {
        auto result = core->api.search(q);
        std::vector<std::string> uris;
        for (const auto& track : result.tracks) uris.push_back(track.uri);
        for (auto& album : result.albums) result.tracks.push_back(std::move(album));
        for (auto& playlist : result.playlists) result.tracks.push_back(std::move(playlist));
        {
            std::lock_guard lock(core->list_mtx);
            if (!req.current(*core)) return;
            if (result.error.empty() && result.tracks.empty()) result.error = "Ничего не найдено";
            req.finish(*core, std::move(result.error));
            core->search_items = std::move(result.tracks);
            ++core->list_revision;
        }
        notify_list(core, hwnd);
        sync_likes(core, hwnd, req, std::move(uris));
    });
}

void MainWindow::do_load_queue() {
    auto core = core_;
    bool ws = !core->cfg.remote_only_mode && core->soloist.is_ws_connected();
    if (ws) core->soloist.cmd_refresh_queue();
    if (!core->api.is_signed_in() || (ws && core->soloist.snapshot().is_active_device)) return;
    ListRequest req;
    {
        std::lock_guard lock(core->list_mtx);
        req = ListRequest::begin(*core, view_mode_ == ViewMode::Full);
    }
    submit(core, hwnd_, req, [core, hwnd = hwnd_, req] {
        std::string error;
        auto queue = core->api.get_queue(error);
        {
            std::lock_guard lock(core->list_mtx);
            if (!req.current(*core)) return;
            req.finish(*core, error);
            if (error.empty()) {
                core->soloist.patch_queue(std::move(queue));
                ++core->list_revision;
            }
        }
        notify_list(core, hwnd);
    });
}

void MainWindow::do_load_library(LibrarySub sub) {
    auto core = core_;
    ListRequest req;
    {
        std::lock_guard lock(core->list_mtx);
        req = ListRequest::begin(*core, false);
        core->lib_items.clear();
        ++core->list_revision;
    }
    submit(core, hwnd_, req, [core, hwnd = hwnd_, req, sub] {
        std::string error;
        auto items = sub == LibrarySub::SavedTracks ? core->api.get_saved_tracks(0, 30, error)
                                                    : core->api.get_playlists(0, 25, error);
        {
            std::lock_guard lock(core->list_mtx);
            if (!req.current(*core)) return;
            if (error.empty() && items.empty()) error = "Список пуст";
            req.finish(*core, std::move(error));
            core->lib_items = std::move(items);
            ++core->list_revision;
        }
        notify_list(core, hwnd);
    });
}

void MainWindow::do_load_devices() {
    auto core = core_;
    ListRequest req;
    {
        std::lock_guard lock(core->list_mtx);
        req = ListRequest::begin(*core, view_mode_ == ViewMode::Full);
    }
    submit(core, hwnd_, req, [core, hwnd = hwnd_, req] {
        std::string error;
        auto devices = core->api.get_devices(error);
        {
            std::lock_guard lock(core->list_mtx);
            if (!req.current(*core)) return;
            req.finish(*core, std::move(error));
            core->device_items = std::move(devices);
            ++core->list_revision;
        }
        notify_list(core, hwnd);
    });
}

void MainWindow::do_full_load_playlists(bool append) {
    auto core = core_;
    ListRequest req;
    int offset = 0;
    {
        std::lock_guard lock(core->list_mtx);
        if (append && (core->full_playlists_loading || !core->full_playlists_has_more)) return;
        if (append) offset = core->full_playlists_next_offset;
        req = {ListRequest::Sidebar, ++core->sidebar_req_gen};
        core->full_playlists_loading = true;
        core->full_playlists_status.clear();
    }
    submit(core, hwnd_, req, [core, hwnd = hwnd_, req, offset, append] {
        std::string error;
        bool more = false;
        auto playlists = core->api.get_playlists(offset, page_size, error, &more);
        {
            std::lock_guard lock(core->list_mtx);
            if (!req.current(*core)) return;
            req.finish(*core, error);
            if (error.empty()) {
                if (!append) core->full_playlists = std::move(playlists);
                else for (auto& item : playlists) core->full_playlists.push_back(std::move(item));
                core->full_playlists_has_more = more;
                core->full_playlists_next_offset = offset + page_size;
                ++core->list_revision;
            }
        }
        notify_list(core, hwnd);
        if (append && !error.empty()) report_error(core, hwnd, error);
    });
}

void MainWindow::do_full_load_liked(bool append) {
    load_track_page(core_, hwnd_, "Любимые треки", {}, append, [](SpotifyApi& api, int offset, std::string& error) {
        PagedTracks page;
        page.items = api.get_saved_tracks(offset, page_size, error, &page.has_more);
        return page;
    });
}

void MainWindow::do_full_load_recommendations() {
    auto core = core_;
    ListRequest req;
    {
        std::lock_guard lock(core->list_mtx);
        req = ListRequest::begin(*core, true);
        core->full_main_items.clear();
        ++core->list_revision;
        core->full_has_more = false;
        core->full_next_offset = 0;
        core->full_context_uri.clear();
        core->full_header_title = "Рекомендации";
        core->full_loading = rec_sub_ != RecSub::Wave;
    }
    if (rec_sub_ == RecSub::Wave) {
        InvalidateRect(hwnd_, nullptr, FALSE);
        if (!core->cfg.remote_only_mode && core->soloist.is_ws_connected()) core->soloist.cmd_refresh_queue();
        return;
    }
    auto artist = core->soloist.snapshot().artist_name;
    submit(core, hwnd_, req, [core, hwnd = hwnd_, req, sub = rec_sub_, salt = rec_salt_, artist] {
        std::vector<TrackItem> out;
        std::string status;
        if (sub == RecSub::TasteMix) {
            std::string error;
            out = core->api.build_taste_recommendations(artist, salt, status, error);
            if (!error.empty()) status = error;
        } else {
            std::string e1, e2;
            out = core->api.get_top_tracks(25, e1);
            auto recent = core->api.get_recently_played(20, e2);
            for (auto& item : recent) {
                if (std::none_of(out.begin(), out.end(), [&](const auto& t) { return t.uri == item.uri; })) {
                    out.push_back(std::move(item));
                }
            }
            if (!out.empty()) status = "Ваш топ и недавние треки";
            else if (e1 == "SCOPE_MISSING" || e2 == "SCOPE_MISSING") {
                status = "Выйдите и снова войдите в Spotify в Настройках для Топа/Истории";
            } else status = !e1.empty() ? e1 : (!e2.empty() ? e2 : "Пока нет истории прослушиваний");
        }
        std::vector<std::string> uris;
        for (const auto& track : out) uris.push_back(track.uri);
        {
            std::lock_guard lock(core->list_mtx);
            if (!req.current(*core)) return;
            req.finish(*core, std::move(status));
            core->full_main_items = std::move(out);
            ++core->list_revision;
        }
        notify_list(core, hwnd);
        sync_likes(core, hwnd, req, std::move(uris));
    });
}

void MainWindow::do_full_load_lyrics() {
    auto core = core_;
    auto snap = core->soloist.snapshot();
    ListRequest req;
    {
        std::lock_guard lock(core->list_mtx);
        req = ListRequest::begin(*core, true);
        core->full_header_title = snap.track_name.empty() ? "Текст песни" : snap.track_name;
        core->full_context_uri.clear();
        core->full_has_more = false;
        core->full_lyrics = LyricsData{};
        core->full_lyrics.track_uri = snap.track_uri;
        core->full_lyrics_loading = !snap.track_name.empty();
        core->full_loading = false;
    }
    if (snap.track_name.empty()) {
        InvalidateRect(hwnd_, nullptr, FALSE);
        return;
    }
    submit(core, hwnd_, req, [core, hwnd = hwnd_, req, artist = snap.artist_name, title = snap.track_name,
                               album = snap.album_name, duration = snap.duration_ms, uri = snap.track_uri] {
        LyricsData result;
        core->api.fetch_lyrics_lrclib(artist, title, album, duration, result);
        result.track_uri = uri;
        {
            std::lock_guard lock(core->list_mtx);
            if (!req.current(*core) || core->full_lyrics.track_uri != uri) return;
            core->full_lyrics = std::move(result);
            core->full_lyrics_loading = false;
        }
        notify_list(core, hwnd);
    });
}

void MainWindow::do_full_open_playlist(const std::string& uri, const std::string& title, bool append, bool from_search) {
    full_section_ = FullSection::Playlist;
    can_go_back_to_search_ = from_search;
    if (!append) remember_playlist(uri, title);
    load_track_page(core_, hwnd_, title.empty() ? "Плейлист" : title, uri, append,
                    [uri](SpotifyApi& api, int offset, std::string& error) {
        return api.get_playlist_items(uri, offset, page_size, error);
    });
    apply_window_size(false);
}

void MainWindow::do_full_open_album(const std::string& uri, const std::string& title, const std::string& cover_url, bool append, bool from_search) {
    full_section_ = FullSection::Album;
    can_go_back_to_search_ = from_search;
    active_album_cover_ = cover_url;
    load_track_page(core_, hwnd_, title.empty() ? "Альбом" : title, uri, append,
                    [uri, title, cover_url](SpotifyApi& api, int offset, std::string& error) {
        return api.get_album_tracks(uri, title, cover_url, offset, page_size, error);
    });
    apply_window_size(false);
}

} // namespace sl
