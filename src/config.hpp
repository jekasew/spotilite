#pragma once

#include <cstdint>
#include <string>

namespace sl {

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

} // namespace sl
