#include "config.hpp"
#include "crypto_util.hpp"
#include "mini_json.hpp"
#include "utf8.hpp"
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
    HANDLE f = CreateFileW(path.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (f == INVALID_HANDLE_VALUE) return false;
    DWORD written = 0;
    BOOL ok = WriteFile(f, data.data(), static_cast<DWORD>(data.size()), &written, nullptr);
    CloseHandle(f);
    return ok && written == data.size();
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
    return get_data_dir() + L"\\config.json";
}

bool load_config(AppConfig& cfg) {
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
    if (root.has("cache_size_mb")) cfg.cache_size_mb = static_cast<int>(root.get("cache_size_mb").as_i64(100));
    if (root.has("window_x")) cfg.window_x = static_cast<int>(root.get("window_x").as_i64(-1));
    if (root.has("window_y")) cfg.window_y = static_cast<int>(root.get("window_y").as_i64(-1));
    return true;
}

bool save_config(const AppConfig& cfg) {
    JsonObject obj;
    obj["device_name"] = cfg.device_name.empty() ? "SpotiLite" : cfg.device_name;
    obj["soloist_path"] = cfg.soloist_path;
    obj["soloist_api_key_enc"] = dpapi_encrypt_b64(cfg.soloist_api_key);
    obj["spotify_client_id"] = cfg.spotify_client_id;
    obj["access_token_enc"] = dpapi_encrypt_b64(cfg.access_token);
    obj["refresh_token_enc"] = dpapi_encrypt_b64(cfg.refresh_token);
    obj["token_expires_at"] = cfg.token_expires_at;
    obj["remote_only_mode"] = cfg.remote_only_mode;
    obj["always_on_top"] = cfg.always_on_top;
    obj["minimize_to_tray"] = cfg.minimize_to_tray;
    obj["auto_trim_ram"] = cfg.auto_trim_ram;
    obj["cache_size_mb"] = cfg.cache_size_mb < 100 ? 100 : cfg.cache_size_mb;
    obj["window_x"] = cfg.window_x;
    obj["window_y"] = cfg.window_y;

    return write_file_utf8(config_file_path(), JsonValue(std::move(obj)).dump());
}

} // namespace sl
