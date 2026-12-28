#pragma once
#include "player_state.hpp"
#include <windows.h>
#include <algorithm>
#include <atomic>
#include <functional>
#include <memory>
#include <vector>

namespace sl {
struct SharedCore;

inline POINT fit_origin(POINT desired, int width, int height, RECT work) {
    return {std::clamp(desired.x, work.left, std::max(work.left, work.right - width)),
            std::clamp(desired.y, work.top, std::max(work.top, work.bottom - height))};
}

inline void remember_query(std::vector<std::string>& history, const std::string& query) {
    if (query.empty() || query.size() > 1024) return;
    std::erase(history, query);
    history.insert(history.begin(), query);
    if (history.size() > 10) history.resize(10);
}

struct SleepTimer {
    uint64_t deadline = 0;
    int initial_volume = -1;
    int sent_volume = -1;
    std::string device;
    static constexpr uint64_t fade_ms = 15000;
    static constexpr uint64_t prepare_ms = fade_ms + 5000;
    int volume_at(uint64_t now) const {
        if (now >= deadline || initial_volume <= 0) return 0;
        return static_cast<int>(initial_volume * std::min(deadline - now, fade_ms) / fade_ms);
    }
};

class LyricsOverlay {
    struct Request {
        std::atomic<bool> ready{false};
        LyricsData data;
    };
    HWND hwnd_ = nullptr;
    HWND owner_ = nullptr;
    std::shared_ptr<Request> request_;
    std::string uri_;
    std::wstring text_, next_;
    int index_ = 0, dpi_ = 96;
    HFONT primary_ = nullptr, secondary_ = nullptr;
    int S(int x) const { return MulDiv(x, dpi_, 96); }
    static LRESULT CALLBACK proc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp);
    void paint();
    void set_text(std::wstring text, std::wstring next = {});
public:
    bool visible() const { return hwnd_ != nullptr; }
    void open(HWND owner, int dpi);
    void close();
    void update(const std::shared_ptr<SharedCore>& core, const PlayerSnapshot& snap);
};

inline bool move_row(std::vector<TrackItem>& rows, int from, int to) {
    if (from < 0 || to < 0 || from == to || std::max(from, to) >= static_cast<int>(rows.size())) return false;
    if (to > from) std::rotate(rows.begin() + from, rows.begin() + from + 1, rows.begin() + to + 1);
    else std::rotate(rows.begin() + to, rows.begin() + from, rows.begin() + from + 1);
    return true;
}

class QueueEditor {
    HWND hwnd_ = nullptr, list_ = nullptr;
    HFONT font_ = nullptr;
    HBRUSH bg_ = nullptr;
    int drag_ = -1;
    std::vector<TrackItem> items_;
    std::function<void(std::vector<std::string>)> play_;
    void rebuild(int selection);
    void move(int from, int to);
    static LRESULT CALLBACK proc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp);
    static LRESULT CALLBACK list_proc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp, UINT_PTR, DWORD_PTR data);
public:
    void open(HWND parent, int dpi, std::vector<TrackItem> items, std::function<void(std::vector<std::string>)> play);
    void close() { if (hwnd_) DestroyWindow(hwnd_); }
};
} // namespace sl
