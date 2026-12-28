#pragma once
#include "main_window.hpp"
#include "http_client.hpp"
#include "utf8.hpp"
#include <commctrl.h>
#include <dwmapi.h>
#include <psapi.h>
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <thread>
#include <utility>

#ifndef DWMWA_USE_IMMERSIVE_DARK_MODE
#define DWMWA_USE_IMMERSIVE_DARK_MODE 20
#endif
#ifndef DWMWA_WINDOW_CORNER_PREFERENCE
#define DWMWA_WINDOW_CORNER_PREFERENCE 33
#endif
#ifndef DWMWCP_ROUND
#define DWMWCP_ROUND 2
#endif

namespace sl {
constexpr UINT WM_APP_STATE_UPDATED   = WM_APP + 1;
constexpr UINT WM_APP_COVER_READY     = WM_APP + 2;
constexpr UINT WM_APP_LIST_READY      = WM_APP + 3;
constexpr UINT WM_APP_TRAY_MSG        = WM_APP + 4;
constexpr UINT WM_APP_THUMB_READY     = WM_APP + 5;
constexpr UINT WM_APP_TOAST           = WM_APP + 6;
constexpr UINT WM_APP_SOLOIST_DONE    = WM_APP + 7;

constexpr UINT WM_APP_DEVICES_UPDATED = WM_APP + 8;
constexpr UINT WM_APP_SHOW_PLAYER = WM_APP + 9;
constexpr UINT WM_APP_OVERLAY_UPDATED = WM_APP + 10;
constexpr UINT WM_APP_REFRESH_QUEUE = WM_APP + 11;
constexpr UINT_PTR TIMER_SLEEP_ID = 106;
constexpr UINT_PTR TIMER_WAVE_REFRESH_ID = 107;
constexpr UINT_PTR TIMER_PROGRESS_ID = 101;
constexpr UINT_PTR TIMER_MEMORY_ID   = 102;
constexpr UINT_PTR TIMER_REMOTE_ID   = 103;
constexpr UINT_PTR TIMER_TOAST_ID    = 104;
constexpr UINT_PTR TIMER_VIZ_ID      = 105;

constexpr int HK_PLAY_PAUSE       = 1;
constexpr int HK_NEXT             = 2;
constexpr int HK_PREV             = 3;
constexpr int HK_SEARCH           = 4;
constexpr int HK_TOGGLE_MODE      = 5;
constexpr int HK_LIKE             = 6;
constexpr int HK_MEDIA_PLAY_PAUSE = 11;
constexpr int HK_MEDIA_NEXT       = 12;
constexpr int HK_MEDIA_PREV       = 13;

constexpr int IDC_SEARCH_EDIT = 3001;
constexpr int IDC_FILTER_EDIT = 3002;

enum HitId {
    HIT_PIN = 1,
    HIT_SETTINGS,
    HIT_MINIMIZE,
    HIT_CLOSE,
    HIT_TOGGLE_MODE,
    HIT_VISUALIZER,
    HIT_LIKE,
    HIT_SEEK_BAR,
    HIT_SHUFFLE,
    HIT_PREV,
    HIT_PLAY_PAUSE,
    HIT_NEXT,
    HIT_REPEAT,
    HIT_VOL_MUTE,
    HIT_VOL_BAR,
    HIT_COVER_ART,
    HIT_TIME_MODE,
    HIT_SCROLL_MAIN,
    HIT_SCROLL_SIDEBAR,
    HIT_TAB_SEARCH,
    HIT_TAB_QUEUE,
    HIT_TAB_LIBRARY,
    HIT_TAB_DEVICES,
    HIT_SEARCH_GO,
    HIT_LIB_SAVED,
    HIT_LIB_PLAYLISTS,
    HIT_PLAY_ALL_LIKED,
    HIT_REFRESH_LIST,
    HIT_ACTIVATE_PC,
    HIT_RESTART_SOLOIST,
    HIT_UPDATE_SOLOIST,
    HIT_OPEN_SETUP_HINT,

    // Full mode navigation & actions
    HIT_FULL_NAV_SEARCH,
    HIT_FULL_NAV_REC,
    HIT_FULL_NAV_LIKED,
    HIT_FULL_NAV_QUEUE,
    HIT_FULL_NAV_DEVICES,
    HIT_FULL_NAV_LYRICS,
    HIT_FULL_REFRESH_PLAYLISTS,
    HIT_FULL_PLAY_CONTEXT,
    HIT_FULL_REFRESH_MAIN,
    HIT_FULL_BACK_SEARCH,
    HIT_FULL_LOAD_MORE,
    HIT_LYRICS_REFRESH,
    HIT_REC_WAVE,
    HIT_REC_TASTE,
    HIT_REC_TOP,
    HIT_REC_START_WAVE,

    HIT_COMPACT,
    HIT_HISTORY,
    HIT_MORE_PLAYLISTS,
    HIT_EDIT_QUEUE,

    // High nibble = action, low 28 bits = original index, including filtered lists.
    HIT_ROW_PLAY_BASE   = 0x10000000,
    HIT_ROW_QUEUE_BASE  = 0x20000000,
    HIT_ROW_DEVICE_BASE = 0x30000000,
    HIT_SIDEBAR_PL_BASE = 0x40000000,
    HIT_ROW_OPEN_BASE   = 0x50000000,
    HIT_ROW_LIKE_BASE   = 0x60000000,
    HIT_LYRIC_SEEK_BASE = 0x70000000
};

enum TrayMenuId {
    TM_SHOW_HIDE = 6001,
    TM_TOGGLE_MODE,
    TM_PLAY_PAUSE,
    TM_NEXT,
    TM_PREV,
    TM_TRIM_RAM,
    TM_VISUALIZER,
    TM_SETTINGS,
    TM_COMPACT,
    TM_LYRICS,
    TM_SLEEP_OFF,
    TM_SLEEP_15,
    TM_SLEEP_30,
    TM_SLEEP_45,
    TM_SLEEP_60,
    TM_EXIT
};

void append_sleep_menu(HMENU menu, const SleepTimer& timer);

enum class VecIcon {
    Expand,
    Collapse,
    Pin,
    Gear,
    Minimize,
    Close,
    SpeakerOn,
    SpeakerMuted,
    HeartOutline,
    HeartFilled,
    Shuffle,
    Repeat,
    Refresh,
    Search,
    RecWave,
    QueueList,
    Devices,
    Lyrics,
    Plus,
    Play,
    ArrowLeft,
    MusicNote
};

struct ToastPayload {
    std::string text;
    int kind = 0;
    int ms = 2800;
};

struct SoloistUpdatePayload {
    bool ok = false;
    std::string err;
};

inline bool is_album_uri(const std::string& uri) {
    return uri.rfind("spotify:album:", 0) == 0;
}


} // namespace sl
