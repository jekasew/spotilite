#pragma once

#include "config.hpp"
#include "player_state.hpp"
#include "soloist_manager.hpp"
#include "spotify_api.hpp"
#include <atomic>
#include <cstdint>
#include <memory>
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

    // Cover fetch handoff
    std::mutex pending_cover_mtx;
    std::vector<uint8_t> pending_cover_bytes;
    std::string pending_cover_url;
    std::atomic<uint64_t> cover_req_gen{0};

    // Mini drawer & Full browser lists
    std::mutex list_mtx;
    std::vector<TrackItem> search_items;
    std::vector<TrackItem> lib_items;
    std::vector<DeviceItem> device_items;
    std::string drawer_status;
    bool drawer_loading = false;

    // Full mode state (allocated lazily only in Full mode, freed immediately on return to Mini)
    std::atomic<uint64_t> full_req_gen{0};
    std::vector<TrackItem> full_playlists;
    std::vector<TrackItem> full_main_items;
    std::string full_header_title;
    std::string full_context_uri;
    std::string full_status;
    bool full_loading = false;
    bool full_playlists_loading = false;
    bool full_has_more = false;
    int full_next_offset = 0;

    SharedCore() : api(cfg) {}

    void release_full_mode_memory() {
        ++full_req_gen;
        std::lock_guard<std::mutex> lk(list_mtx);
        std::vector<TrackItem>().swap(full_playlists);
        std::vector<TrackItem>().swap(full_main_items);
        std::vector<TrackItem>().swap(search_items);
        std::vector<TrackItem>().swap(lib_items);
        std::vector<DeviceItem>().swap(device_items);
        std::string().swap(full_header_title);
        std::string().swap(full_context_uri);
        std::string().swap(full_status);
        std::string().swap(drawer_status);
        full_has_more = false;
        full_next_offset = 0;
        full_loading = false;
        full_playlists_loading = false;
        drawer_loading = false;
    }

    void release_drawer_memory() {
        std::lock_guard<std::mutex> lk(list_mtx);
        std::vector<TrackItem>().swap(search_items);
        std::vector<TrackItem>().swap(lib_items);
        std::vector<DeviceItem>().swap(device_items);
        std::string().swap(drawer_status);
        drawer_loading = false;
    }
};

} // namespace sl
