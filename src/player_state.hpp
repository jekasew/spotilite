#pragma once

#include "utf8.hpp"
#include <algorithm>
#include <cstdlib>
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
    int is_liked = -1;    // -1 unknown, 0 not saved, 1 saved
};

struct LyricLine {
    int64_t time_ms = -1; // -1 for plain unsynced lyrics
    std::string text;
};

struct LyricsData {
    bool loaded = false;
    bool instrumental = false;
    bool synced = false;
    std::string track_uri;
    std::string track_title;
    std::string artist_name;
    std::string source_note;
    std::string error;
    std::vector<LyricLine> lines;
};

inline std::vector<LyricLine> parse_lrc_lines(const std::string& lrc) {
    std::vector<LyricLine> out;
    size_t pos = 0;
    while (pos < lrc.size()) {
        size_t nl = lrc.find('\n', pos);
        if (nl == std::string::npos) nl = lrc.size();
        std::string line = trim(lrc.substr(pos, nl - pos));
        pos = nl + 1;
        if (line.empty()) continue;

        std::vector<int64_t> times;
        size_t p = 0;
        while (p < line.size() && line[p] == '[') {
            size_t close = line.find(']', p + 1);
            if (close == std::string::npos) break;
            std::string tag = line.substr(p + 1, close - p - 1);
            auto colon = tag.find(':');
            if (colon != std::string::npos && colon > 0) {
                bool digits_ok = true;
                for (size_t k = 0; k < colon; ++k) {
                    if (tag[k] < '0' || tag[k] > '9') { digits_ok = false; break; }
                }
                if (digits_ok) {
                    int64_t mins = std::strtoll(tag.substr(0, colon).c_str(), nullptr, 10);
                    double secs = std::strtod(tag.substr(colon + 1).c_str(), nullptr);
                    if (secs >= 0.0) {
                        times.push_back(mins * 60000 + static_cast<int64_t>(secs * 1000.0 + 0.5));
                    }
                }
            }
            p = close + 1;
        }
        std::string body = trim(line.substr(p));
        if (!times.empty()) {
            for (int64_t t : times) {
                out.push_back(LyricLine{t, body});
            }
        } else {
            out.push_back(LyricLine{-1, line});
        }
    }
    std::stable_sort(out.begin(), out.end(), [](const LyricLine& a, const LyricLine& b) {
        if (a.time_ms < 0 || b.time_ms < 0) return a.time_ms >= 0 && b.time_ms < 0;
        return a.time_ms < b.time_ms;
    });
    return out;
}

inline std::vector<LyricLine> split_plain_lyrics(const std::string& plain) {
    std::vector<LyricLine> out;
    size_t pos = 0;
    while (pos < plain.size()) {
        size_t nl = plain.find('\n', pos);
        if (nl == std::string::npos) nl = plain.size();
        std::string line = plain.substr(pos, nl - pos);
        if (!line.empty() && line.back() == '\r') line.pop_back();
        out.push_back(LyricLine{-1, trim(line)});
        pos = nl + 1;
    }
    return out;
}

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
    bool soloist_expired = false;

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
    uint64_t queue_revision = 0;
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
