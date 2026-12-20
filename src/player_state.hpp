#pragma once

#include <cstdint>
#include <mutex>
#include <string>
#include <vector>

namespace sl {

struct TrackItem {
    std::string uri;
    std::string title;
    std::string subtitle; // artist(s) or owner
    std::string album;
    std::string cover_url;
    std::string source;   // queue | context | autoplay (from Soloist)
    int64_t duration_ms = 0;
    bool is_playlist = false;
};

struct DeviceItem {
    std::string id;
    std::string name;
    std::string type;
    bool is_active = false;
    int volume_percent = 50;
};

struct PlayerSnapshot {
    bool soloist_running = false;
    bool ws_connected = false;
    bool authenticated = false;
    bool is_active_device = false;

    bool playing = false;
    bool buffering = false;

    std::string track_uri;
    std::string track_name;
    std::string artist_name;
    std::string album_name;
    std::string cover_url;

    int64_t duration_ms = 0;
    int64_t position_ms = 0;
    uint64_t position_anchor_tick = 0;
    double speed = 1.0;

    int volume = 50;
    bool shuffle = false;
    std::string repeat_mode = "off"; // off | context | track
    int is_liked = -1;               // -1 unknown, 0 no, 1 yes

    std::string active_device_name;
    std::string status_text = "Не запущено";
    std::vector<TrackItem> queue;

    int64_t interpolated_position_ms(uint64_t now_tick) const {
        int64_t pos = position_ms;
        if (playing && !buffering && position_anchor_tick > 0 && now_tick >= position_anchor_tick) {
            double dt = static_cast<double>(now_tick - position_anchor_tick);
            pos += static_cast<int64_t>(dt * (speed > 0.0 ? speed : 1.0));
        }
        if (pos < 0) pos = 0;
        if (duration_ms > 0 && pos > duration_ms) pos = duration_ms;
        return pos;
    }
};

} // namespace sl
