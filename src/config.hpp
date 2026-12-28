#pragma once

#include <windows.h>
#include <cstdint>
#include <mutex>
#include <string>
#include <vector>

namespace sl {

// Shared with the Web API workers. Never hold this across a network call.
inline std::recursive_mutex config_mutex;
inline constexpr size_t kSearchHistoryLimit = 10;

struct AppConfig {
    std::string device_name = "SpotiLite";
    std::string soloist_path;        // empty -> auto <exe_dir>\bin\soloist.exe
    std::string soloist_api_key;     // DPAPI encrypted on disk
    std::string spotify_client_id;   // Spotify Developer Dashboard Client ID
    std::string access_token;        // DPAPI encrypted on disk
    std::string refresh_token;       // DPAPI encrypted on disk
    int64_t token_expires_at = 0;    // unix epoch seconds

    bool remote_only_mode = false;   // true -> do not launch Soloist, control Spotify Connect via Web API
    bool always_on_top = true;
    bool minimize_to_tray = true;
    bool auto_trim_ram = true;
    bool show_remaining_time = false;
    bool intercept_media_keys = true;
    bool show_visualizer = false;
    int theme = 0;      // green, blue, violet, album art
    int viz_style = 0;  // bars, line, dots
    bool compact_mode = false;
    bool remember_playlist = false;
    std::string last_playlist_uri;
    std::string last_playlist_title;
    std::vector<std::string> search_history; // newest first
    std::string hk_play_pause = "Ctrl+Alt+Space";
    std::string hk_next = "Ctrl+Alt+Right";
    std::string hk_prev = "Ctrl+Alt+Left";
    std::string hk_search = "Ctrl+Alt+F";
    std::string hk_toggle_mode = "Ctrl+Alt+M";
    std::string hk_like = "Ctrl+Alt+L";
    int cache_size_mb = 100;
    int window_x = -1;
    int window_y = -1;
};

std::wstring get_exe_dir();
std::wstring get_data_dir();
std::wstring get_soloist_data_dir();
std::wstring get_soloist_cache_dir();
std::wstring get_default_soloist_exe();

bool load_config(AppConfig& cfg);
bool save_config(const AppConfig& cfg);

bool parse_hotkey_spec(const std::string& spec, UINT& mods_out, UINT& vk_out);
std::string format_hotkey_spec(UINT mods, UINT vk);
bool is_autostart_enabled();
bool set_autostart_enabled(bool enabled, bool start_in_tray, std::string& err);

} // namespace sl
