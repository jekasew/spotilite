#include <winsock2.h>
#include "soloist_manager.hpp"
#include "http_client.hpp"
#include "mini_json.hpp"
#include "utf8.hpp"
#include <chrono>
#include <filesystem>
#include <fstream>

namespace sl {

namespace {
constexpr const char* kSoloistCdnUrl = "https://soloist-builds.spotifycdn.com/soloist_release_windows_x86_64.zip";

std::wstring resolve_soloist_exe(const AppConfig& cfg) {
    if (!cfg.soloist_path.empty()) {
        std::wstring custom = utf8_to_wide(cfg.soloist_path);
        if (GetFileAttributesW(custom.c_str()) != INVALID_FILE_ATTRIBUTES) {
            return custom;
        }
    }
    return get_default_soloist_exe();
}

bool read_small_file(const std::wstring& path, std::string& out) {
    HANDLE f = CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE,
                           nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (f == INVALID_HANDLE_VALUE) return false;
    char buf[256]{};
    DWORD read = 0;
    BOOL ok = ReadFile(f, buf, sizeof(buf) - 1, &read, nullptr);
    CloseHandle(f);
    if (!ok || read == 0) return false;
    out.assign(buf, read);
    out = trim(out);
    return !out.empty();
}

bool store_api_key_with_soloist(const std::wstring& exe, const std::wstring& data_dir,
                                const std::string& key, const std::atomic<bool>& running) {
    SECURITY_ATTRIBUTES sa{};
    sa.nLength = sizeof(sa);
    sa.bInheritHandle = TRUE;

    HANDLE rd = nullptr, wr = nullptr;
    if (!CreatePipe(&rd, &wr, &sa, 0)) return false;
    SetHandleInformation(wr, HANDLE_FLAG_INHERIT, 0);

    STARTUPINFOW si{};
    si.cb = sizeof(si);
    si.dwFlags = STARTF_USESTDHANDLES | STARTF_USESHOWWINDOW;
    si.hStdInput = rd;
    si.hStdOutput = GetStdHandle(STD_OUTPUT_HANDLE);
    si.hStdError = GetStdHandle(STD_ERROR_HANDLE);
    si.wShowWindow = SW_HIDE;

    std::wstring cmd = L"\"" + exe + L"\" setup-api-key --data-dir \"" + data_dir + L"\"";
    PROCESS_INFORMATION pi{};
    BOOL created = CreateProcessW(nullptr, cmd.data(), nullptr, nullptr, TRUE, CREATE_NO_WINDOW, nullptr, nullptr, &si, &pi);
    CloseHandle(rd);

    if (!created) {
        CloseHandle(wr);
        return false;
    }

    std::string line = key + "\r\n";
    DWORD written = 0;
    WriteFile(wr, line.data(), static_cast<DWORD>(line.size()), &written, nullptr);
    CloseHandle(wr);

    DWORD wait = WAIT_TIMEOUT;
    for (int i = 0; i < 40 && running.load() && wait == WAIT_TIMEOUT; ++i)
        wait = WaitForSingleObject(pi.hProcess, 100);
    DWORD exit_code = 1;
    if (wait == WAIT_OBJECT_0) {
        GetExitCodeProcess(pi.hProcess, &exit_code);
    } else {
        TerminateProcess(pi.hProcess, 1);
    }
    CloseHandle(pi.hThread);
    CloseHandle(pi.hProcess);
    return exit_code == 0;
}

TrackItem parse_entity(const JsonValue& raw) {
    TrackItem t;
    const JsonValue& step1 = (raw.has("item") && raw.get("item").is_obj()) ? raw.get("item") : raw;
    const JsonValue& entity = (step1.has("entity") && step1.get("entity").is_obj()) ? step1.get("entity") : step1;

    t.uri = entity.get("uri").as_str();
    std::string etype = entity.get("entity_type").as_str();
    t.is_playlist = (etype == "playlist" || etype == "album");

    const JsonValue& dec = entity.get("decorations");
    const JsonValue& id = dec.get("identity");
    t.title = id.get("name").as_str();
    if (t.title.empty()) t.title = id.get("title").as_str();

    // Soloist stores artists in decorations.creators[].entity.decorations.identity.name
    const JsonValue& creators = dec.get("creators");
    if (creators.is_arr() && !creators.as_arr().empty()) {
        std::string joined;
        for (const auto& c : creators.as_arr()) {
            const JsonValue& ce = (c.has("entity") && c.get("entity").is_obj()) ? c.get("entity") : c;
            std::string an = ce.get("decorations").get("identity").get("name").as_str();
            if (an.empty()) an = ce.get("name").as_str();
            if (!an.empty()) {
                if (!joined.empty()) joined += ", ";
                joined += an;
            }
        }
        t.subtitle = joined;
    }

    // Fallback artists / subtitle variations
    if (t.subtitle.empty()) {
        const JsonValue& artists = id.get("artists");
        if (artists.is_arr() && !artists.as_arr().empty()) {
            std::string joined;
            for (const auto& a : artists.as_arr()) {
                std::string an = a.get("name").as_str();
                if (an.empty()) an = a.get("decorations").get("identity").get("name").as_str();
                if (!an.empty()) {
                    if (!joined.empty()) joined += ", ";
                    joined += an;
                }
            }
            t.subtitle = joined;
        }
    }
    if (t.subtitle.empty()) t.subtitle = id.get("subtitle").as_str();
    if (t.subtitle.empty()) t.subtitle = id.get("artist").as_str();

    // Soloist stores album in decorations.parent.entity.decorations.identity.name
    const JsonValue& parent = dec.get("parent");
    if (parent.is_obj()) {
        const JsonValue& pe = (parent.has("entity") && parent.get("entity").is_obj()) ? parent.get("entity") : parent;
        t.album = pe.get("decorations").get("identity").get("name").as_str();
        if (t.album.empty()) t.album = pe.get("name").as_str();
    }
    if (t.album.empty()) {
        const JsonValue& album = id.get("album");
        if (album.is_obj()) {
            t.album = album.get("name").as_str();
            if (t.album.empty()) t.album = album.get("decorations").get("identity").get("name").as_str();
        }
    }

    const JsonValue& covers = dec.get("visual_identity").get("cover");
    if (covers.is_arr() && !covers.as_arr().empty()) {
        std::string best;
        for (const auto& c : covers.as_arr()) {
            std::string u = c.get("url").as_str();
            std::string sz = c.get("size").as_str();
            if (u.empty()) continue;
            if (best.empty() || sz == "default" || sz == "medium" || sz == "large") {
                best = u;
                if (sz == "default" || sz == "medium") break;
            }
        }
        t.cover_url = best;
    }

    t.duration_ms = dec.get("playback").get("duration_ms").as_i64(0);
    if (t.duration_ms == 0) t.duration_ms = id.get("duration_ms").as_i64(0);
    return t;
}
} // namespace

SoloistManager::~SoloistManager() {
    stop();
}

void SoloistManager::set_notify_callback(NotifyFn cb) {
    std::lock_guard<std::mutex> lk(mtx_);
    notify_cb_ = std::move(cb);
}

void SoloistManager::start(const AppConfig& cfg) {
    std::lock_guard lifecycle(lifecycle_mtx_);
    stop_locked();
    {
        std::lock_guard<std::mutex> lk(mtx_);
        cfg_ = cfg;
        state_ = PlayerSnapshot{};
        if (cfg.remote_only_mode) {
            state_.status_text = "Режим пульта Spotify Connect";
        } else {
            state_.status_text = "Запуск Soloist...";
        }
    }
    if (cfg.remote_only_mode) return;

    running_.store(true);
    worker_ = std::thread(&SoloistManager::worker_loop, this);
}

void SoloistManager::stop() {
    std::lock_guard lifecycle(lifecycle_mtx_);
    stop_locked();
}

void SoloistManager::stop_locked() {
    running_.store(false);
    ws_.interrupt();
    if (worker_.joinable()) {
        worker_.join();
    }
    // The worker owns the receive buffer and process handles until it has exited.
    ws_.close();
    terminate_soloist_process();
    std::lock_guard<std::mutex> lk(mtx_);
    state_.soloist_running = false;
    state_.ws_connected = false;
    state_.playing = false;
}

void SoloistManager::restart(const AppConfig& cfg) {
    start(cfg);
}

PlayerSnapshot SoloistManager::snapshot() const {
    std::lock_guard<std::mutex> lk(mtx_);
    return state_;
}

void SoloistManager::patch_remote_state(const PlayerSnapshot& remote) {
    NotifyFn cb;
    bool changed = false;
    {
        std::lock_guard<std::mutex> lk(mtx_);
        changed = (state_.track_uri != remote.track_uri || state_.cover_url != remote.cover_url);
        state_.playing = remote.playing;
        state_.buffering = remote.buffering;
        state_.authenticated = remote.authenticated;
        state_.is_active_device = remote.is_active_device;
        state_.track_uri = remote.track_uri;
        state_.track_name = remote.track_name;
        state_.artist_name = remote.artist_name;
        state_.album_name = remote.album_name;
        state_.cover_url = remote.cover_url;
        state_.duration_ms = remote.duration_ms;
        state_.position_ms = remote.position_ms;
        state_.position_anchor_tick = remote.position_anchor_tick;
        state_.volume = remote.volume;
        state_.shuffle = remote.shuffle;
        state_.repeat_mode = remote.repeat_mode;
        state_.active_device_name = remote.active_device_name;
        state_.status_text = remote.status_text;
        if (changed) state_.is_liked = -1;
        cb = notify_cb_;
    }
    if (cb) cb(changed);
}

void SoloistManager::patch_queue(std::vector<TrackItem> items) {
    NotifyFn cb;
    {
        std::lock_guard<std::mutex> lk(mtx_);
        ++state_.queue_revision;
        state_.queue = std::move(items);
        cb = notify_cb_;
    }
    if (cb) cb(false);
}

void SoloistManager::apply_json_event(const std::string& json_text) {
    handle_ws_message(json_text);
}

void SoloistManager::set_liked_state(const std::string& track_uri, int liked) {
    NotifyFn cb;
    {
        std::lock_guard<std::mutex> lk(mtx_);
        if (state_.track_uri == track_uri) {
            state_.is_liked = liked;
            cb = notify_cb_;
        }
    }
    if (cb) cb(false);
}

void SoloistManager::set_enrichment(const std::string& track_uri, const std::string& artist, const std::string& album, const std::string& cover_url) {
    NotifyFn cb;
    bool cover_updated = false;
    {
        std::lock_guard<std::mutex> lk(mtx_);
        if (state_.track_uri == track_uri) {
            if (!artist.empty() && state_.artist_name.empty()) state_.artist_name = artist;
            if (!album.empty() && state_.album_name.empty()) state_.album_name = album;
            if (!cover_url.empty() && state_.cover_url.empty()) {
                state_.cover_url = cover_url;
                cover_updated = true;
            }
            cb = notify_cb_;
        }
    }
    if (cb) cb(cover_updated);
}

bool SoloistManager::is_process_alive() const {
    std::lock_guard lk(mtx_);
    if (!proc_handle_) return false;
    return WaitForSingleObject(static_cast<HANDLE>(proc_handle_), 0) == WAIT_TIMEOUT;
}

bool SoloistManager::launch_soloist_process(std::string& err) {
    AppConfig cfg;
    {
        std::lock_guard<std::mutex> lk(mtx_);
        cfg = cfg_;
    }

    std::wstring exe = resolve_soloist_exe(cfg);
    if (GetFileAttributesW(exe.c_str()) == INVALID_FILE_ATTRIBUTES) {
        err = "Не найден soloist.exe. Скачайте в Настройках.";
        return false;
    }
    if (trim(cfg.soloist_api_key).empty()) {
        err = "Укажите Soloist API Key в Настройках.";
        return false;
    }

    std::wstring data_dir = get_soloist_data_dir();
    std::wstring cache_dir = get_soloist_cache_dir();
    if (!running_.load()) return false;

    // Remove stale port files before starting
    DeleteFileW((data_dir + L"\\ws.port").c_str());
    DeleteFileW((data_dir + L"\\ws.addr").c_str());

    bool key_stored = store_api_key_with_soloist(exe, data_dir, trim(cfg.soloist_api_key), running_);
    if (!running_.load()) return false;

    std::wstring dev_name = utf8_to_wide(cfg.device_name.empty() ? "SpotiLite" : cfg.device_name);
    int cache_mb = cfg.cache_size_mb < 100 ? 100 : cfg.cache_size_mb;

    std::wstring cmd = L"\"" + exe + L"\" -n \"" + dev_name + L"\""
                       L" -D \"" + data_dir + L"\""
                       L" -C \"" + cache_dir + L"\""
                       L" -z " + std::to_wstring(cache_mb) +
                       L" -w 127.0.0.1:0";
    if (!key_stored) {
        cmd += L" -k \"" + utf8_to_wide(trim(cfg.soloist_api_key)) + L"\"";
    }

    if (!job_handle_) {
        HANDLE jh = CreateJobObjectW(nullptr, nullptr);
        if (jh) {
            JOBOBJECT_EXTENDED_LIMIT_INFORMATION jeli{};
            jeli.BasicLimitInformation.LimitFlags = JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE;
            SetInformationJobObject(jh, JobObjectExtendedLimitInformation, &jeli, sizeof(jeli));
        }
        job_handle_ = jh;
    }

    STARTUPINFOW si{};
    si.cb = sizeof(si);
    si.dwFlags = STARTF_USESHOWWINDOW;
    si.wShowWindow = SW_HIDE;

    PROCESS_INFORMATION pi{};
    if (!running_.load()) return false;
    if (!CreateProcessW(nullptr, cmd.data(), nullptr, nullptr, FALSE, CREATE_NO_WINDOW, nullptr, nullptr, &si, &pi)) {
        err = "Ошибка запуска soloist.exe (" + std::to_string(GetLastError()) + ")";
        return false;
    }

    if (job_handle_) {
        AssignProcessToJobObject(static_cast<HANDLE>(job_handle_), pi.hProcess);
    }
    CloseHandle(pi.hThread);
    std::lock_guard lk(mtx_);
    proc_handle_ = pi.hProcess;
    active_exe_path_ = std::move(exe);
    active_data_dir_ = std::move(data_dir);
    return true;
}

void SoloistManager::terminate_soloist_process() {
    HANDLE ph;
    {
        std::lock_guard lk(mtx_);
        ph = static_cast<HANDLE>(proc_handle_);
        proc_handle_ = nullptr;
        active_exe_path_.clear();
        active_data_dir_.clear();
        state_.soloist_running = false;
    }
    if (ph) {
        if (WaitForSingleObject(ph, 0) == WAIT_TIMEOUT) {
            TerminateProcess(ph, 0);
            WaitForSingleObject(ph, 1500);
        }
        CloseHandle(ph);
    }
    if (job_handle_) {
        CloseHandle(static_cast<HANDLE>(job_handle_));
        job_handle_ = nullptr;
    }
}

void SoloistManager::worker_loop() {
    auto retry_delay = [this](int ms) {
        for (; ms > 0 && running_.load(); ms -= 100)
            std::this_thread::sleep_for(std::chrono::milliseconds(100));
    };
    while (running_.load()) {
        std::string launch_err;
        if (!launch_soloist_process(launch_err)) {
            terminate_soloist_process();
            if (!running_.load()) break;
            NotifyFn cb;
            {
                std::lock_guard<std::mutex> lk(mtx_);
                state_.soloist_running = false;
                state_.ws_connected = false;
                state_.status_text = launch_err;
                cb = notify_cb_;
            }
            if (cb) cb(false);
            return;
        }

        {
            std::lock_guard<std::mutex> lk(mtx_);
            state_.soloist_running = true;
            state_.status_text = "Ожидание WebSocket Soloist...";
        }

        // Wait up to 12s for ws.port
        uint16_t port = 0;
        for (int i = 0; i < 120 && running_.load(); ++i) {
            if (!is_process_alive()) break;
            std::string port_str;
            if (read_small_file(active_data_dir_ + L"\\ws.port", port_str)) {
                int p = std::atoi(port_str.c_str());
                if (p > 0 && p <= 65535) {
                    port = static_cast<uint16_t>(p);
                    break;
                }
            }
            std::this_thread::sleep_for(std::chrono::milliseconds(100));
        }

        if (!running_.load()) break;

        if (port == 0) {
            bool dead = !is_process_alive();
            terminate_soloist_process();
            NotifyFn cb;
            {
                std::lock_guard<std::mutex> lk(mtx_);
                state_.ws_connected = false;
                state_.soloist_expired = dead;
                state_.status_text = dead
                    ? "Soloist завершился: обновите сборку или проверьте API Key"
                    : "Soloist не открыл ws.port";
                cb = notify_cb_;
            }
            if (cb) cb(false);
            retry_delay(3000);
            continue;
        }

        std::string ws_err;
        if (!ws_.connect_localhost(port, ws_err, &running_)) {
            terminate_soloist_process();
            if (!running_.load()) break;
            NotifyFn cb;
            {
                std::lock_guard<std::mutex> lk(mtx_);
                state_.ws_connected = false;
                state_.status_text = "Ошибка WS: " + ws_err;
                cb = notify_cb_;
            }
            if (cb) cb(false);
            retry_delay(1000);
            continue;
        }
        if (!running_.load()) break;

        {
            NotifyFn cb;
            {
                std::lock_guard<std::mutex> lk(mtx_);
                state_.ws_connected = true;
                state_.soloist_expired = false;
                state_.status_text = "Подключено к Soloist (ожидание Spotify)";
                cb = notify_cb_;
            }
            if (cb) cb(false);
        }

        cmd_refresh_state();
        cmd_refresh_queue();

        std::string msg;
        while (running_.load() && ws_.recv_text(msg)) {
            handle_ws_message(msg);
        }

        ws_.close();
        terminate_soloist_process();
        if (!running_.load()) break;

        {
            NotifyFn cb;
            {
                std::lock_guard<std::mutex> lk(mtx_);
                state_.ws_connected = false;
                state_.playing = false;
                state_.status_text = "Переподключение к Soloist...";
                cb = notify_cb_;
            }
            if (cb) cb(false);
        }
        retry_delay(800);
    }
}

void SoloistManager::handle_ws_message(const std::string& json_text) {
    JsonValue root;
    if (!parse_json(json_text, root) || !root.is_obj()) return;

    std::string type = root.get("type").as_str();
    bool track_changed = false;
    NotifyFn cb;

    {
        std::lock_guard<std::mutex> lk(mtx_);

        auto apply_entity = [&](const JsonValue& item) {
            if (!item.is_obj()) return;
            TrackItem t = parse_entity(item);
            if (t.uri.empty() && t.title.empty()) return;
            if (t.uri != state_.track_uri) {
                track_changed = true;
                state_.is_liked = -1;
            }
            state_.track_uri = t.uri;
            if (!t.title.empty()) state_.track_name = t.title;
            if (!t.subtitle.empty()) state_.artist_name = t.subtitle;
            else if (track_changed) state_.artist_name.clear();
            if (!t.album.empty()) state_.album_name = t.album;
            else if (track_changed) state_.album_name.clear();
            if (!t.cover_url.empty()) {
                if (t.cover_url != state_.cover_url) track_changed = true;
                state_.cover_url = t.cover_url;
            } else if (track_changed) {
                state_.cover_url.clear();
            }
            if (t.duration_ms > 0) state_.duration_ms = t.duration_ms;
            else if (track_changed) state_.duration_ms = 0;
        };

        auto apply_status = [&](const std::string& st) {
            if (st == "playing") {
                state_.playing = true;
                state_.buffering = false;
            } else if (st == "buffering") {
                state_.playing = true;
                state_.buffering = true;
            } else if (st == "paused" || st == "stopped") {
                state_.playing = false;
                state_.buffering = false;
            }
        };

        auto apply_position = [&](const JsonValue& msg) {
            if (msg.has("position")) {
                const JsonValue& p = msg.get("position");
                if (p.is_obj()) {
                    if (p.has("position_ms")) state_.position_ms = p.get("position_ms").as_i64(state_.position_ms);
                    if (p.has("speed")) state_.speed = p.get("speed").as_num(state_.speed);
                } else if (p.is_num()) {
                    state_.position_ms = p.as_i64(state_.position_ms);
                }
            } else if (msg.has("position_ms")) {
                state_.position_ms = msg.get("position_ms").as_i64(state_.position_ms);
            }
            if (msg.has("speed")) state_.speed = msg.get("speed").as_num(state_.speed);
            state_.position_anchor_tick = GetTickCount64();
        };

        if (type == "auth_state") {
            std::string st = root.get("status").as_str();
            bool auth = root.get("authenticated").as_bool(false) ||
                        root.get("logged_in").as_bool(false) ||
                        (st == "authenticated" || st == "logged_in" || st == "ready");
            state_.authenticated = auth;
            if (auth) {
                state_.status_text = "Soloist готов (" + cfg_.device_name + ")";
            } else {
                state_.status_text = "Выберите «" + cfg_.device_name + "» в приложении Spotify для привязки";
            }
        } else if (type == "playback_state") {
            state_.authenticated = true;
            apply_status(root.get("status").as_str());
            if (root.has("is_active")) state_.is_active_device = root.get("is_active").as_bool(false);
            apply_position(root);

            if (root.has("volume")) state_.volume = static_cast<int>(root.get("volume").as_i64(state_.volume));
            if (root.has("item")) apply_entity(root.get("item"));

            const JsonValue& opts = root.get("options");
            if (opts.is_obj()) {
                if (opts.has("shuffle")) state_.shuffle = opts.get("shuffle").as_bool(false);
                if (opts.has("repeat")) state_.repeat_mode = opts.get("repeat").as_str("off");
            }
            state_.status_text = state_.is_active_device
                ? ("Играет на «" + cfg_.device_name + "»")
                : ("Soloist онлайн (" + cfg_.device_name + ")");
        } else if (type == "track_changed") {
            if (root.has("item")) apply_entity(root.get("item"));
            state_.position_ms = 0;
            state_.position_anchor_tick = GetTickCount64();
        } else if (type == "playback_changed") {
            apply_status(root.get("status").as_str());
            if (root.has("is_active")) state_.is_active_device = root.get("is_active").as_bool(state_.is_active_device);
            apply_position(root);
            if (root.has("item")) apply_entity(root.get("item"));
            state_.status_text = state_.playing ? ("Играет (" + cfg_.device_name + ")") : ("Пауза (" + cfg_.device_name + ")");
        } else if (type == "position_sync") {
            apply_position(root);
            if (state_.playing) return; // The UI already interpolates on its playback timer.
        } else if (type == "volume_changed") {
            if (root.has("volume")) state_.volume = static_cast<int>(root.get("volume").as_i64(state_.volume));
        } else if (type == "options_changed") {
            if (root.has("shuffle")) state_.shuffle = root.get("shuffle").as_bool(state_.shuffle);
            if (root.has("repeat")) state_.repeat_mode = root.get("repeat").as_str(state_.repeat_mode);
        } else if (type == "device_changed") {
            if (root.has("is_active")) state_.is_active_device = root.get("is_active").as_bool(state_.is_active_device);
            if (root.has("device_name")) state_.active_device_name = root.get("device_name").as_str();
        } else if (type == "queue_changed") {
            ++state_.queue_revision;
            state_.queue.clear();
            const JsonValue& upcoming = root.has("upcoming") ? root.get("upcoming")
                                        : (root.has("items") ? root.get("items") : root.get("queue"));
            if (upcoming.is_arr()) {
                for (const auto& q : upcoming.as_arr()) {
                    TrackItem ti = parse_entity(q);
                    ti.source = q.get("source").as_str();
                    if (ti.source == "queue") {
                        ti.subtitle = ti.subtitle.empty() ? "В очереди" : ("В очереди • " + ti.subtitle);
                    }
                    if (!ti.title.empty() || !ti.uri.empty()) {
                        state_.queue.push_back(std::move(ti));
                        if (state_.queue.size() >= 40) break;
                    }
                }
            }
        }
        cb = notify_cb_;
    }

    if (track_changed && running_.load()) {
        cmd_refresh_queue();
    }
    if (cb) cb(track_changed);
}

bool SoloistManager::send_ws_command(const std::string& cmd_json) {
    return ws_.send_text(cmd_json);
}

bool SoloistManager::cmd_play(const std::string& uri) {
    JsonObject obj;
    obj["type"] = "command";
    obj["command"] = "play";
    if (!uri.empty()) obj["uri"] = uri;
    return send_ws_command(JsonValue(std::move(obj)).dump());
}

bool SoloistManager::cmd_pause() {
    return send_ws_command(R"({"type":"command","command":"pause"})");
}

bool SoloistManager::cmd_next() {
    return send_ws_command(R"({"type":"command","command":"skip_next"})");
}

bool SoloistManager::cmd_prev() {
    return send_ws_command(R"({"type":"command","command":"skip_prev"})");
}

bool SoloistManager::cmd_seek(int64_t position_ms) {
    JsonObject obj;
    obj["type"] = "command";
    obj["command"] = "seek";
    obj["position_ms"] = position_ms < 0 ? int64_t(0) : position_ms;
    return send_ws_command(JsonValue(std::move(obj)).dump());
}

bool SoloistManager::cmd_set_volume(int volume) {
    if (volume < 0) volume = 0;
    if (volume > 100) volume = 100;
    JsonObject obj;
    obj["type"] = "command";
    obj["command"] = "set_volume";
    obj["volume"] = volume;
    return send_ws_command(JsonValue(std::move(obj)).dump());
}

bool SoloistManager::cmd_set_shuffle(bool enabled) {
    JsonObject obj;
    obj["type"] = "command";
    obj["command"] = "set_shuffle";
    obj["enabled"] = enabled;
    return send_ws_command(JsonValue(std::move(obj)).dump());
}

bool SoloistManager::cmd_set_repeat(const std::string& mode) {
    if (mode == "track") {
        return send_ws_command(R"({"type":"command","command":"set_repeat_track","enabled":true})");
    }
    if (mode == "context") {
        return send_ws_command(R"({"type":"command","command":"set_repeat_context","enabled":true})");
    }
    send_ws_command(R"({"type":"command","command":"set_repeat_track","enabled":false})");
    return send_ws_command(R"({"type":"command","command":"set_repeat_context","enabled":false})");
}

bool SoloistManager::cmd_add_to_queue(const std::string& uri) {
    JsonObject obj;
    obj["type"] = "command";
    obj["command"] = "add_to_queue";
    obj["uri"] = uri;
    return send_ws_command(JsonValue(std::move(obj)).dump());
}

bool SoloistManager::cmd_refresh_queue() {
    return send_ws_command(R"({"type":"command","command":"get_queue","limit":35})");
}

bool SoloistManager::cmd_refresh_state() {
    return send_ws_command(R"({"type":"command","command":"get_state"})");
}

bool SoloistManager::run_ctl_command(const std::string& subcmd) {
    std::wstring exe, data_dir;
    {
        std::lock_guard lk(mtx_);
        if (!running_.load() || active_exe_path_.empty() || active_data_dir_.empty()) return false;
        exe = active_exe_path_;
        data_dir = active_data_dir_;
    }
    STARTUPINFOW si{};
    si.cb = sizeof(si);
    si.dwFlags = STARTF_USESHOWWINDOW;
    si.wShowWindow = SW_HIDE;

    std::wstring cmd = L"\"" + exe + L"\" ctl " + utf8_to_wide(subcmd) +
                       L" --data-dir \"" + data_dir + L"\"";
    PROCESS_INFORMATION pi{};
    if (!CreateProcessW(nullptr, cmd.data(), nullptr, nullptr, FALSE, CREATE_NO_WINDOW, nullptr, nullptr, &si, &pi)) {
        return false;
    }
    WaitForSingleObject(pi.hProcess, 4000);
    DWORD code = 1;
    GetExitCodeProcess(pi.hProcess, &code);
    CloseHandle(pi.hThread);
    CloseHandle(pi.hProcess);
    return code == 0;
}

bool SoloistManager::download_official_soloist(const std::wstring& dest_exe, std::string& err) {
    namespace fs = std::filesystem;
    std::wstring data_dir = get_data_dir();
    std::wstring zip_path = data_dir + L"\\soloist_dl.zip";
    std::wstring tmp_dir = data_dir + L"\\soloist_unpack";

    std::error_code ec;
    fs::remove_all(fs::path(tmp_dir), ec);
    fs::create_directories(fs::path(tmp_dir), ec);
    fs::create_directories(fs::path(dest_exe).parent_path(), ec);

    if (!http_download_file(kSoloistCdnUrl, zip_path, err, 90000)) {
        return false;
    }

    STARTUPINFOW si{};
    si.cb = sizeof(si);
    si.dwFlags = STARTF_USESHOWWINDOW;
    si.wShowWindow = SW_HIDE;
    std::wstring cmd = L"tar.exe -xf \"" + zip_path + L"\" -C \"" + tmp_dir + L"\"";
    PROCESS_INFORMATION pi{};
    if (!CreateProcessW(nullptr, cmd.data(), nullptr, nullptr, FALSE, CREATE_NO_WINDOW, nullptr, nullptr, &si, &pi)) {
        err = "Не удалось запустить tar.exe для распаковки";
        DeleteFileW(zip_path.c_str());
        return false;
    }
    WaitForSingleObject(pi.hProcess, 30000);
    DWORD exit_code = 1;
    GetExitCodeProcess(pi.hProcess, &exit_code);
    CloseHandle(pi.hThread);
    CloseHandle(pi.hProcess);
    DeleteFileW(zip_path.c_str());

    if (exit_code != 0) {
        err = "Ошибка распаковки архива Soloist";
        fs::remove_all(fs::path(tmp_dir), ec);
        return false;
    }

    std::wstring found_exe;
    for (const auto& entry : fs::recursive_directory_iterator(fs::path(tmp_dir), ec)) {
        if (entry.is_regular_file() && entry.path().filename() == L"soloist.exe") {
            found_exe = entry.path().wstring();
            break;
        }
    }
    if (found_exe.empty()) {
        err = "soloist.exe не найден внутри архива";
        fs::remove_all(fs::path(tmp_dir), ec);
        return false;
    }

    if (!CopyFileW(found_exe.c_str(), dest_exe.c_str(), FALSE)) {
        err = "Не удалось сохранить soloist.exe (возможно, он сейчас запущен)";
        fs::remove_all(fs::path(tmp_dir), ec);
        return false;
    }

    fs::remove_all(fs::path(tmp_dir), ec);
    return true;
}

} // namespace sl
