#pragma once

#include "config.hpp"
#include "player_state.hpp"
#include "ws_client.hpp"
#include <atomic>
#include <functional>
#include <mutex>
#include <string>
#include <thread>

namespace sl {

class SoloistManager {
public:
    using NotifyFn = std::function<void(bool track_changed)>;

    SoloistManager() = default;
    ~SoloistManager();

    SoloistManager(const SoloistManager&) = delete;
    SoloistManager& operator=(const SoloistManager&) = delete;

    void set_notify_callback(NotifyFn cb);
    void start(const AppConfig& cfg);
    void stop();
    void restart(const AppConfig& cfg);

    PlayerSnapshot snapshot() const;
    void patch_remote_state(const PlayerSnapshot& remote);
    void patch_queue(std::vector<TrackItem> items);
    void apply_json_event(const std::string& json_text);
    void set_liked_state(const std::string& track_uri, int liked);
    void set_enrichment(const std::string& track_uri, const std::string& artist, const std::string& album, const std::string& cover_url);

    bool is_ws_connected() const { return ws_.is_connected(); }
    bool is_process_alive() const;

    // Soloist WebSocket commands
    bool cmd_play(const std::string& uri = {});
    bool cmd_pause();
    bool cmd_next();
    bool cmd_prev();
    bool cmd_seek(int64_t position_ms);
    bool cmd_set_volume(int volume);
    bool cmd_set_shuffle(bool enabled);
    bool cmd_set_repeat(const std::string& mode); // off | context | track
    bool cmd_add_to_queue(const std::string& uri);
    bool cmd_refresh_queue();
    bool cmd_refresh_state();
    bool run_ctl_command(const std::string& subcmd);

    static bool download_official_soloist(const std::wstring& dest_exe, std::string& err);

private:
    std::mutex lifecycle_mtx_;
    mutable std::mutex mtx_;
    PlayerSnapshot state_;
    AppConfig cfg_;
    NotifyFn notify_cb_;

    void* job_handle_ = nullptr;
    void* proc_handle_ = nullptr;
    std::wstring active_exe_path_;
    std::wstring active_data_dir_;

    WsClient ws_;
    std::atomic<bool> running_{false};
    std::thread worker_;

    void stop_locked();
    void worker_loop();
    bool launch_soloist_process(std::string& err);
    void terminate_soloist_process();
    void handle_ws_message(const std::string& json_text);
    bool send_ws_command(const std::string& cmd_json);
};

} // namespace sl
