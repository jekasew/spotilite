#pragma once

#include "config.hpp"
#include "player_state.hpp"
#include "soloist_manager.hpp"
#include "spotify_api.hpp"
#include "task_queue.hpp"
#include <atomic>
#include <cstdint>
#include <memory>
#include <iterator>
#include <optional>
#include <mutex>
#include <string>
#include <vector>

namespace sl {

struct SharedCore {
    AppConfig cfg;
    SoloistManager soloist;
    SpotifyApi api;
    std::atomic<bool> shutting_down{false};
    std::atomic<bool> ui_alive{true};
    std::atomic<bool> soloist_update_active{false};
    std::atomic<bool> remote_poll_pending{false};
    std::atomic<int> pending_volume{-1};
    std::atomic<uint64_t> remote_state_generation{0};

    // Cover fetch handoff
    std::mutex pending_cover_mtx;
    std::vector<uint8_t> pending_cover_bytes;
    std::string pending_cover_url;
    std::atomic<uint64_t> cover_req_gen{0};

    // Mini drawer & Full browser lists
    std::mutex list_mtx;
    // The visible section owns its request. The playlist sidebar loads independently.
    // Read, invalidate and commit a generation only while holding list_mtx.
    uint64_t main_req_gen = 0;
    uint64_t drawer_req_gen = 0;
    uint64_t sidebar_req_gen = 0;
    std::atomic<uint64_t> list_revision{0};
    std::vector<TrackItem> search_items;
    std::vector<TrackItem> lib_items;
    std::vector<DeviceItem> device_items;
    std::string drawer_status;
    bool drawer_loading = false;

    // Full mode state (allocated lazily only in Full mode, freed immediately on return to Mini)
    std::vector<TrackItem> full_playlists;
    std::vector<TrackItem> full_main_items;
    std::string full_header_title;
    std::string full_context_uri;
    std::string full_status;
    std::string full_filter_query;
    LyricsData full_lyrics;
    bool full_loading = false;
    bool full_playlists_loading = false;
    bool full_playlists_has_more = false;
    int full_playlists_next_offset = 0;
    std::string full_playlists_status;
    bool full_lyrics_loading = false;
    bool full_has_more = false;
    int full_next_offset = 0;

    TaskQueue jobs;

    SharedCore() : api(cfg) {}

    void invalidate_main() {
        std::lock_guard lock(list_mtx);
        ++main_req_gen;
        full_loading = false;
        full_lyrics_loading = false;
        full_status.clear();
    }

    void invalidate_drawer() {
        std::lock_guard lock(list_mtx);
        ++drawer_req_gen;
        drawer_loading = false;
        drawer_status.clear();
    }

    void release_full_mode_memory() {
        std::lock_guard<std::mutex> lk(list_mtx);
        ++main_req_gen;
        ++drawer_req_gen;
        ++sidebar_req_gen;
        ++list_revision;
        std::vector<TrackItem>().swap(full_playlists);
        std::vector<TrackItem>().swap(full_main_items);
        std::vector<TrackItem>().swap(search_items);
        std::vector<TrackItem>().swap(lib_items);
        std::vector<DeviceItem>().swap(device_items);
        std::string().swap(full_header_title);
        std::string().swap(full_context_uri);
        std::string().swap(full_status);
        std::string().swap(full_filter_query);
        std::string().swap(drawer_status);
        LyricsData{}.lines.swap(full_lyrics.lines);
        full_lyrics = LyricsData{};
        full_has_more = false;
        full_next_offset = 0;
        full_loading = false;
        full_playlists_loading = false;
        full_playlists_has_more = false;
        full_playlists_next_offset = 0;
        std::string().swap(full_playlists_status);
        full_lyrics_loading = false;
        drawer_loading = false;
    }

    void release_drawer_memory() {
        std::lock_guard<std::mutex> lk(list_mtx);
        ++drawer_req_gen;
        ++list_revision;
        std::vector<TrackItem>().swap(search_items);
        std::vector<TrackItem>().swap(lib_items);
        std::vector<DeviceItem>().swap(device_items);
        std::string().swap(drawer_status);
        drawer_loading = false;
    }
};

// A main section (including lyrics or devices), the drawer, and the sidebar
// can change independently. Check at dispatch and again under the commit lock.
struct ListRequest {
    enum Area { Main, Drawer, Sidebar } area;
    uint64_t generation;

    static ListRequest begin(SharedCore& core, bool full) {
        if (full) {
            core.full_status.clear();
            core.full_loading = true;
            core.full_lyrics_loading = false;
            return {Main, ++core.main_req_gen};
        }
        core.drawer_status.clear();
        core.drawer_loading = true;
        return {Drawer, ++core.drawer_req_gen};
    }

    bool current(const SharedCore& core) const {
        return core.ui_alive.load() && generation == (area == Main ? core.main_req_gen :
               area == Drawer ? core.drawer_req_gen : core.sidebar_req_gen);
    }

    void finish(SharedCore& core, std::string message = {}) const {
        if (area == Main) {
            core.full_loading = false;
            core.full_status = std::move(message);
        } else if (area == Drawer) {
            core.drawer_loading = false;
            core.drawer_status = std::move(message);
        } else {
            core.full_playlists_loading = false;
            core.full_playlists_status = std::move(message);
        }
    }
};

struct TrackPageRequest {
    static constexpr int page_size = 50;
    ListRequest owner;
    int offset;

    static std::optional<TrackPageRequest> begin(SharedCore& core, const std::string& title,
                                                  const std::string& context, bool append) {
        std::lock_guard lock(core.list_mtx);
        if (append) {
            if (core.full_loading || !core.full_has_more || core.full_context_uri != context) return std::nullopt;
            core.full_loading = true;
            core.full_status.clear();
            return TrackPageRequest{{ListRequest::Main, core.main_req_gen}, core.full_next_offset};
        }
        auto owner = ListRequest::begin(core, true);
        core.full_main_items.clear();
        ++core.list_revision;
        core.full_next_offset = 0;
        core.full_has_more = false;
        core.full_header_title = title;
        core.full_context_uri = context;
        return TrackPageRequest{owner, 0};
    }

    bool commit(SharedCore& core, PagedTracks page, const std::string& error) const {
        std::lock_guard lock(core.list_mtx);
        if (!owner.current(core) || !core.full_loading || offset != core.full_next_offset) return false;
        owner.finish(core, error);
        if (error.empty()) {
            auto& list = core.full_main_items;
            if (offset == 0) list = std::move(page.items);
            else list.insert(list.end(), std::make_move_iterator(page.items.begin()),
                             std::make_move_iterator(page.items.end()));
            core.full_next_offset = offset + page_size;
            core.full_has_more = page.has_more;
            ++core.list_revision;
        }
        return true;
    }
};

} // namespace sl
