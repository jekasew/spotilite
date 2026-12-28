#include "config.hpp"
#include "crypto_util.hpp"
#include "mini_json.hpp"
#include "utf8.hpp"
#include <algorithm>
#include <shlwapi.h>

namespace sl {

namespace {
bool read_file_utf8(const std::wstring& path, std::string& out) {
    HANDLE f = CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (f == INVALID_HANDLE_VALUE) return false;
    LARGE_INTEGER sz{};
    if (!GetFileSizeEx(f, &sz) || sz.QuadPart <= 0 || sz.QuadPart > 2 * 1024 * 1024) {
        CloseHandle(f);
        return false;
    }
    out.resize(static_cast<size_t>(sz.QuadPart));
    DWORD read = 0;
    BOOL ok = ReadFile(f, out.data(), static_cast<DWORD>(out.size()), &read, nullptr);
    CloseHandle(f);
    if (!ok) return false;
    out.resize(read);
    return true;
}

bool write_file_utf8(const std::wstring& path, const std::string& data) {
    // Write a sibling so replacing the original never crosses volumes.
    const std::wstring temp = path + L".tmp";
    HANDLE f = CreateFileW(temp.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (f == INVALID_HANDLE_VALUE) return false;
    DWORD written = 0;
    BOOL ok = WriteFile(f, data.data(), static_cast<DWORD>(data.size()), &written, nullptr);
    bool complete = ok && written == data.size();
    if (!CloseHandle(f)) complete = false;
    if (complete && MoveFileExW(temp.c_str(), path.c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH)) return true;
    DeleteFileW(temp.c_str());
    return false;
}
} // namespace

std::wstring get_exe_dir() {
    wchar_t buf[MAX_PATH]{};
    GetModuleFileNameW(nullptr, buf, MAX_PATH);
    PathRemoveFileSpecW(buf);
    return std::wstring(buf);
}

static void ensure_dir(const std::wstring& path) {
    CreateDirectoryW(path.c_str(), nullptr);
}

std::wstring get_data_dir() {
    std::wstring d = get_exe_dir() + L"\\spotilite_data";
    ensure_dir(d);
    return d;
}

std::wstring get_soloist_data_dir() {
    std::wstring d = get_data_dir() + L"\\soloist_state";
    ensure_dir(d);
    return d;
}

std::wstring get_soloist_cache_dir() {
    std::wstring d = get_data_dir() + L"\\soloist_cache";
    ensure_dir(d);
    return d;
}

std::wstring get_default_soloist_exe() {
    std::wstring bin_dir = get_exe_dir() + L"\\bin";
    ensure_dir(bin_dir);
    return bin_dir + L"\\soloist.exe";
}

static std::wstring config_file_path() {
#ifdef SPOTILITE_TEST_CONFIG
    return get_exe_dir() + L"\\test_settings.json";
#else
    return get_data_dir() + L"\\config.json";
#endif
}

bool load_config(AppConfig& cfg) {
    std::lock_guard lock(config_mutex);
    std::string raw;
    if (!read_file_utf8(config_file_path(), raw)) return false;
    JsonValue root;
    if (!parse_json(raw, root) || !root.is_obj()) return false;

    if (root.has("device_name")) cfg.device_name = root.get("device_name").as_str("SpotiLite");
    if (root.has("soloist_path")) cfg.soloist_path = root.get("soloist_path").as_str();
    if (root.has("soloist_api_key_enc")) cfg.soloist_api_key = dpapi_decrypt_b64(root.get("soloist_api_key_enc").as_str());
    if (root.has("spotify_client_id")) cfg.spotify_client_id = root.get("spotify_client_id").as_str();
    if (root.has("access_token_enc")) cfg.access_token = dpapi_decrypt_b64(root.get("access_token_enc").as_str());
    if (root.has("refresh_token_enc")) cfg.refresh_token = dpapi_decrypt_b64(root.get("refresh_token_enc").as_str());
    if (root.has("token_expires_at")) cfg.token_expires_at = root.get("token_expires_at").as_i64(0);
    if (root.has("remote_only_mode")) cfg.remote_only_mode = root.get("remote_only_mode").as_bool(false);
    if (root.has("always_on_top")) cfg.always_on_top = root.get("always_on_top").as_bool(true);
    if (root.has("minimize_to_tray")) cfg.minimize_to_tray = root.get("minimize_to_tray").as_bool(true);
    if (root.has("auto_trim_ram")) cfg.auto_trim_ram = root.get("auto_trim_ram").as_bool(true);
    if (root.has("show_remaining_time")) cfg.show_remaining_time = root.get("show_remaining_time").as_bool(false);
    if (root.has("intercept_media_keys")) cfg.intercept_media_keys = root.get("intercept_media_keys").as_bool(true);
    if (root.has("show_visualizer")) cfg.show_visualizer = root.get("show_visualizer").as_bool(false);
    const auto theme = root.get("theme").as_num();
    const auto style = root.get("viz_style").as_num();
    cfg.theme = theme >= 0 && theme <= 3 ? static_cast<int>(theme) : 0;
    cfg.viz_style = style >= 0 && style <= 2 ? static_cast<int>(style) : 0;
    cfg.compact_mode = root.get("compact_mode").as_bool();
    cfg.remember_playlist = root.get("remember_playlist").as_bool();
    cfg.last_playlist_uri = cfg.remember_playlist ? root.get("last_playlist_uri").as_str() : "";
    cfg.last_playlist_title = cfg.remember_playlist ? root.get("last_playlist_title").as_str() : "";
    cfg.search_history.clear();
    for (const auto& item : root.get("search_history").as_arr()) {
        auto query = trim(item.as_str());
        if (query.empty() || query.size() > 1024) continue;
        if (std::find(cfg.search_history.begin(), cfg.search_history.end(), query) == cfg.search_history.end()) {
            cfg.search_history.push_back(std::move(query));
        }
        if (cfg.search_history.size() == kSearchHistoryLimit) break;
    }
    if (root.has("hk_play_pause")) cfg.hk_play_pause = root.get("hk_play_pause").as_str("Ctrl+Alt+Space");
    if (root.has("hk_next")) cfg.hk_next = root.get("hk_next").as_str("Ctrl+Alt+Right");
    if (root.has("hk_prev")) cfg.hk_prev = root.get("hk_prev").as_str("Ctrl+Alt+Left");
    if (root.has("hk_search")) cfg.hk_search = root.get("hk_search").as_str("Ctrl+Alt+F");
    if (root.has("hk_toggle_mode")) cfg.hk_toggle_mode = root.get("hk_toggle_mode").as_str("Ctrl+Alt+M");
    if (root.has("hk_like")) cfg.hk_like = root.get("hk_like").as_str("Ctrl+Alt+L");
    if (root.has("cache_size_mb")) cfg.cache_size_mb = static_cast<int>(root.get("cache_size_mb").as_i64(100));
    if (root.has("window_x")) cfg.window_x = static_cast<int>(root.get("window_x").as_i64(-1));
    if (root.has("window_y")) cfg.window_y = static_cast<int>(root.get("window_y").as_i64(-1));
    return true;
}

bool save_config(const AppConfig& cfg) {
    std::lock_guard lock(config_mutex);
    JsonObject obj;
    obj["device_name"] = cfg.device_name.empty() ? "SpotiLite" : cfg.device_name;
    obj["soloist_path"] = cfg.soloist_path;
    auto store_secret = [&](const char* key, const std::string& value) {
        auto encrypted = dpapi_encrypt_b64(value);
        if (!value.empty() && encrypted.empty()) return false;
        obj[key] = std::move(encrypted);
        return true;
    };
    if (!store_secret("soloist_api_key_enc", cfg.soloist_api_key) ||
        !store_secret("access_token_enc", cfg.access_token) ||
        !store_secret("refresh_token_enc", cfg.refresh_token)) return false;
    obj["spotify_client_id"] = cfg.spotify_client_id;
    obj["token_expires_at"] = cfg.token_expires_at;
    obj["remote_only_mode"] = cfg.remote_only_mode;
    obj["always_on_top"] = cfg.always_on_top;
    obj["minimize_to_tray"] = cfg.minimize_to_tray;
    obj["auto_trim_ram"] = cfg.auto_trim_ram;
    obj["show_remaining_time"] = cfg.show_remaining_time;
    obj["intercept_media_keys"] = cfg.intercept_media_keys;
    obj["show_visualizer"] = cfg.show_visualizer;
    obj["theme"] = cfg.theme;
    obj["viz_style"] = cfg.viz_style;
    obj["compact_mode"] = cfg.compact_mode;
    obj["remember_playlist"] = cfg.remember_playlist;
    if (cfg.remember_playlist) {
        obj["last_playlist_uri"] = cfg.last_playlist_uri;
        obj["last_playlist_title"] = cfg.last_playlist_title;
    }
    JsonArray history;
    for (const auto& query : cfg.search_history) {
        if (!query.empty() && query.size() <= 1024) history.emplace_back(query);
        if (history.size() == kSearchHistoryLimit) break;
    }
    obj["search_history"] = std::move(history);
    obj["hk_play_pause"] = cfg.hk_play_pause;
    obj["hk_next"] = cfg.hk_next;
    obj["hk_prev"] = cfg.hk_prev;
    obj["hk_search"] = cfg.hk_search;
    obj["hk_toggle_mode"] = cfg.hk_toggle_mode;
    obj["hk_like"] = cfg.hk_like;
    obj["cache_size_mb"] = cfg.cache_size_mb < 100 ? 100 : cfg.cache_size_mb;
    obj["window_x"] = cfg.window_x;
    obj["window_y"] = cfg.window_y;

    return write_file_utf8(config_file_path(), JsonValue(std::move(obj)).dump());
}

namespace {
std::string to_upper_ascii(std::string s) {
    for (char& c : s) {
        if (c >= 'a' && c <= 'z') c = static_cast<char>(c - 'a' + 'A');
    }
    return s;
}
} // namespace

bool parse_hotkey_spec(const std::string& spec, UINT& mods_out, UINT& vk_out) {
    std::string s = trim(spec);
    if (s.empty() || to_upper_ascii(s) == "NONE") return false;
    UINT mods = 0;
    UINT vk = 0;
    size_t pos = 0;
    while (pos <= s.size()) {
        size_t plus = s.find('+', pos);
        if (plus == std::string::npos) plus = s.size();
        std::string tok = to_upper_ascii(trim(s.substr(pos, plus - pos)));
        if (tok == "CTRL" || tok == "CONTROL") mods |= MOD_CONTROL;
        else if (tok == "ALT") mods |= MOD_ALT;
        else if (tok == "SHIFT") mods |= MOD_SHIFT;
        else if (tok == "WIN") mods |= MOD_WIN;
        else if (tok == "SPACE") vk = VK_SPACE;
        else if (tok == "RIGHT") vk = VK_RIGHT;
        else if (tok == "LEFT") vk = VK_LEFT;
        else if (tok == "UP") vk = VK_UP;
        else if (tok == "DOWN") vk = VK_DOWN;
        else if (tok == "ENTER" || tok == "RETURN") vk = VK_RETURN;
        else if (tok == "TAB") vk = VK_TAB;
        else if (tok == "ESC" || tok == "ESCAPE") vk = VK_ESCAPE;
        else if (tok == "BACK" || tok == "BACKSPACE") vk = VK_BACK;
        else if (tok == "INS" || tok == "INSERT") vk = VK_INSERT;
        else if (tok == "DEL" || tok == "DELETE") vk = VK_DELETE;
        else if (tok == "HOME") vk = VK_HOME;
        else if (tok == "END") vk = VK_END;
        else if (tok == "PGUP") vk = VK_PRIOR;
        else if (tok == "PGDN") vk = VK_NEXT;
        else if (tok == "MEDIAPLAY") vk = VK_MEDIA_PLAY_PAUSE;
        else if (tok == "MEDIANEXT") vk = VK_MEDIA_NEXT_TRACK;
        else if (tok == "MEDIAPREV") vk = VK_MEDIA_PREV_TRACK;
        else if (tok.size() >= 2 && tok[0] == 'F') {
            int fn = std::atoi(tok.c_str() + 1);
            if (fn >= 1 && fn <= 24) vk = static_cast<UINT>(VK_F1 + fn - 1);
        } else if (tok.size() == 1 && ((tok[0] >= 'A' && tok[0] <= 'Z') || (tok[0] >= '0' && tok[0] <= '9'))) {
            vk = static_cast<UINT>(static_cast<unsigned char>(tok[0]));
        } else if (tok == "-") vk = VK_OEM_MINUS;
        else if (tok == "=") vk = VK_OEM_PLUS;
        if (plus >= s.size()) break;
        pos = plus + 1;
    }
    if (vk == 0) return false;
    mods_out = mods | MOD_NOREPEAT;
    vk_out = vk;
    return true;
}

std::string format_hotkey_spec(UINT mods, UINT vk) {
    if (vk == 0) return {};
    std::string out;
    if (mods & MOD_CONTROL) out += "Ctrl+";
    if (mods & MOD_ALT) out += "Alt+";
    if (mods & MOD_SHIFT) out += "Shift+";
    if (mods & MOD_WIN) out += "Win+";
    if (vk == VK_SPACE) out += "Space";
    else if (vk == VK_RIGHT) out += "Right";
    else if (vk == VK_LEFT) out += "Left";
    else if (vk == VK_UP) out += "Up";
    else if (vk == VK_DOWN) out += "Down";
    else if (vk == VK_RETURN) out += "Enter";
    else if (vk == VK_TAB) out += "Tab";
    else if (vk == VK_INSERT) out += "Insert";
    else if (vk == VK_DELETE) out += "Delete";
    else if (vk == VK_HOME) out += "Home";
    else if (vk == VK_END) out += "End";
    else if (vk == VK_PRIOR) out += "PgUp";
    else if (vk == VK_NEXT) out += "PgDn";
    else if (vk == VK_OEM_MINUS) out += "-";
    else if (vk == VK_OEM_PLUS) out += "=";
    else if (vk >= VK_F1 && vk <= VK_F24) out += "F" + std::to_string(vk - VK_F1 + 1);
    else if ((vk >= 'A' && vk <= 'Z') || (vk >= '0' && vk <= '9')) out.push_back(static_cast<char>(vk));
    else return {};
    return out;
}

bool is_autostart_enabled() {
    HKEY key = nullptr;
    if (RegOpenKeyExW(HKEY_CURRENT_USER, L"Software\\Microsoft\\Windows\\CurrentVersion\\Run", 0, KEY_READ, &key) != ERROR_SUCCESS) {
        return false;
    }
    DWORD type = 0;
    DWORD sz = 0;
    LONG rc = RegQueryValueExW(key, L"SpotiLite", nullptr, &type, nullptr, &sz);
    RegCloseKey(key);
    return (rc == ERROR_SUCCESS && (type == REG_SZ || type == REG_EXPAND_SZ) && sz > sizeof(wchar_t));
}

bool set_autostart_enabled(bool enabled, bool start_in_tray, std::string& err) {
    HKEY key = nullptr;
    LONG rc = RegOpenKeyExW(HKEY_CURRENT_USER, L"Software\\Microsoft\\Windows\\CurrentVersion\\Run", 0, KEY_SET_VALUE, &key);
    if (rc != ERROR_SUCCESS) {
        err = "Не удалось открыть ключ автозапуска (" + std::to_string(rc) + ")";
        return false;
    }
    if (!enabled) {
        rc = RegDeleteValueW(key, L"SpotiLite");
        RegCloseKey(key);
        if (rc != ERROR_SUCCESS && rc != ERROR_FILE_NOT_FOUND) {
            err = "Не удалось удалить запись автозапуска (" + std::to_string(rc) + ")";
            return false;
        }
        return true;
    }
    wchar_t exe_buf[MAX_PATH]{};
    GetModuleFileNameW(nullptr, exe_buf, MAX_PATH);
    std::wstring cmd = L"\"";
    cmd += exe_buf;
    cmd += L"\"";
    if (start_in_tray) cmd += L" --tray";
    DWORD bytes = static_cast<DWORD>((cmd.size() + 1) * sizeof(wchar_t));
    rc = RegSetValueExW(key, L"SpotiLite", 0, REG_SZ, reinterpret_cast<const BYTE*>(cmd.c_str()), bytes);
    RegCloseKey(key);
    if (rc != ERROR_SUCCESS) {
        err = "Не удалось записать автозапуск (" + std::to_string(rc) + ")";
        return false;
    }
    return true;
}

} // namespace sl
