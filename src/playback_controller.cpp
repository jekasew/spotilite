#include "ui_common.hpp"

namespace sl {
namespace {

using Core = std::shared_ptr<SharedCore>;

void playback_toast(const Core& core, HWND hwnd, const std::string& text, int kind = 2) {
    if (!core->ui_alive.load() || !IsWindow(hwnd)) return;
    auto* payload = new ToastPayload{text, kind, 2600};
    if (!PostMessageW(hwnd, WM_APP_TOAST, 0, reinterpret_cast<LPARAM>(payload))) delete payload;
}

template <class Job>
bool post_control(const Core& core, HWND hwnd, Job job) {
    if (core->jobs.post_control(std::move(job))) return true;
    playback_toast(core, hwnd, "Плеер занят. Повторите действие");
    return false;
}

bool local_player(const Core& core) {
    std::lock_guard lock(config_mutex);
    return !core->cfg.remote_only_mode && core->soloist.is_ws_connected();
}

std::string device_name(const Core& core) {
    std::lock_guard lock(config_mutex);
    return core->cfg.device_name;
}

void refresh_remote(const Core& core) {
    if (core->shutting_down.load() || local_player(core)) return;
    uint64_t generation = ++core->remote_state_generation;
    PlayerSnapshot remote;
    std::string error;
    if (!core->api.fetch_player_state(remote, error)) return;
    if (!core->shutting_down.load() && generation == core->remote_state_generation.load() &&
        !local_player(core) && core->api.is_signed_in()) {
        core->soloist.patch_remote_state(remote);
    }
}

template <class Command>
void remote_command(const Core& core, HWND hwnd, Command command, int delay_ms = 0) {
    if (!core->api.is_signed_in()) {
        playback_toast(core, hwnd, "Нет активного подключения. Откройте Настройки", 3);
        return;
    }
    post_control(core, hwnd, [core, hwnd, command = std::move(command), delay_ms] {
        if (local_player(core)) return;
        ++core->remote_state_generation;
        std::string error;
        if (!command(core->api, error)) {
            playback_toast(core, hwnd, error.empty() ? "Не удалось выполнить команду Spotify Connect" : error);
            return;
        }
        if (delay_ms > 0) std::this_thread::sleep_for(std::chrono::milliseconds(delay_ms));
        refresh_remote(core);
    });
}

void cache_like(const Core& core, const std::string& uri, int value) {
    core->soloist.set_liked_state(uri, value);
    std::lock_guard lock(core->list_mtx);
    for (auto* list : {&core->full_main_items, &core->search_items, &core->lib_items}) {
        for (auto& item : *list) if (item.uri == uri) item.is_liked = value;
    }
    ++core->list_revision;
}

} // namespace

void MainWindow::do_update_soloist_inline() {
    auto core = core_;
    if (updating_soloist_.load() || core->soloist_update_active.exchange(true)) return;
    updating_soloist_.store(true);
    show_toast("Загрузка актуального Soloist...", 3, 4000);
    InvalidateRect(hwnd_, nullptr, FALSE);
    if (!core->jobs.post([core, hwnd = hwnd_] {
        core->soloist.stop();
        std::wstring dest;
        {
            std::lock_guard lock(config_mutex);
            dest = core->cfg.soloist_path.empty() ? get_default_soloist_exe() : utf8_to_wide(core->cfg.soloist_path);
        }
        std::string error;
        bool ok = SoloistManager::download_official_soloist(dest, error);
        AppConfig snapshot;
        {
            std::lock_guard lock(config_mutex);
            snapshot = core->cfg;
        }
        if (!snapshot.remote_only_mode && !snapshot.soloist_api_key.empty() && !core->shutting_down.load()) {
            core->soloist.start(snapshot);
        }
        core->soloist_update_active.store(false);
        if (!core->ui_alive.load()) return;
        auto* msg = new SoloistUpdatePayload{ok, error};
        if (!IsWindow(hwnd) || !PostMessageW(hwnd, WM_APP_SOLOIST_DONE, 0, reinterpret_cast<LPARAM>(msg))) {
            delete msg;
        }
    })) {
        core->soloist_update_active.store(false);
        updating_soloist_.store(false);
        show_toast("Плеер занят. Повторите обновление", 2);
    }
}

void MainWindow::do_activate_this_pc() {
    show_toast("Активация устройства...", 0, 2000);
    auto core = core_;
    post_control(core, hwnd_, [core, hwnd = hwnd_] {
        bool ok = core->soloist.run_ctl_command("activate");
        std::string error;
        if (!ok && core->api.is_signed_in()) {
            auto devices = core->api.get_devices(error);
            auto name = device_name(core);
            for (const auto& device : devices) {
                if (device.name == name) {
                    ok = core->api.transfer_playback(device.id, true, error);
                    break;
                }
            }
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(400));
        if (!core->ui_alive.load() || !IsWindow(hwnd)) return;
        PostMessageW(hwnd, WM_APP_DEVICES_UPDATED, 0, 0);
        playback_toast(core, hwnd, ok ? "Этот ПК активирован" : (error.empty() ? "Не удалось активировать ПК" : error), ok ? 1 : 2);
    });
}

void MainWindow::do_toggle_play() {
    if (local_player(core_)) {
        if (core_->soloist.snapshot().playing) core_->soloist.cmd_pause();
        else core_->soloist.cmd_play();
    } else {
        remote_command(core_, hwnd_, [core = core_, hidden = hidden_to_tray_](SpotifyApi& api, std::string& error) {
            // The tray deliberately does not poll Connect. Resolve the current state on demand.
            auto current = core->soloist.snapshot();
            if (hidden && !api.fetch_player_state(current, error)) return false;
            return current.playing ? api.remote_pause(error) : api.remote_play(error);
        });
    }
}

void MainWindow::do_next() {
    if (local_player(core_)) core_->soloist.cmd_next();
    else remote_command(core_, hwnd_, [](SpotifyApi& api, std::string& error) { return api.remote_next(error); }, 250);
}

void MainWindow::do_prev() {
    if (local_player(core_)) core_->soloist.cmd_prev();
    else remote_command(core_, hwnd_, [](SpotifyApi& api, std::string& error) { return api.remote_prev(error); }, 250);
}

void MainWindow::do_seek(int64_t ms) {
    if (local_player(core_)) core_->soloist.cmd_seek(ms);
    else remote_command(core_, hwnd_, [ms](SpotifyApi& api, std::string& error) { return api.remote_seek(ms, error); });
}

void MainWindow::do_volume(int vol) {
    if (local_player(core_)) {
        core_->soloist.cmd_set_volume(vol);
    } else if (core_->api.is_signed_in()) {
        auto core = core_;
        // Replace an unsent slider value in place, keeping at most one queued job.
        if (core->pending_volume.exchange(std::clamp(vol, 0, 100)) != -1) return;
        if (!post_control(core, hwnd_, [core, hwnd = hwnd_] {
            int desired = core->pending_volume.exchange(-1);
            if (desired < 0 || local_player(core)) return;
            std::string error;
            if (!core->api.remote_volume(desired, error)) {
                playback_toast(core, hwnd, error.empty() ? "Не удалось изменить громкость" : error);
            }
        })) core->pending_volume.store(-1);
    }
}

void MainWindow::do_shuffle() {
    if (local_player(core_)) core_->soloist.cmd_set_shuffle(!core_->soloist.snapshot().shuffle);
    else remote_command(core_, hwnd_, [core = core_](SpotifyApi& api, std::string& error) {
        return api.remote_shuffle(!core->soloist.snapshot().shuffle, error);
    });
}

void MainWindow::do_repeat() {
    auto next = [](const std::string& mode) {
        return mode == "context" ? "track" : mode == "track" ? "off" : "context";
    };
    if (local_player(core_)) core_->soloist.cmd_set_repeat(next(core_->soloist.snapshot().repeat_mode));
    else remote_command(core_, hwnd_, [core = core_, next](SpotifyApi& api, std::string& error) {
        return api.remote_repeat(next(core->soloist.snapshot().repeat_mode), error);
    });
}

void MainWindow::do_toggle_like() {
    if (hidden_to_tray_ && core_->cfg.remote_only_mode && core_->api.is_signed_in()) {
        auto core = core_;
        post_control(core, hwnd_, [core, hwnd = hwnd_] {
            PlayerSnapshot current;
            std::string error;
            if (!core->api.fetch_player_state(current, error) || current.track_uri.empty()) {
                playback_toast(core, hwnd, error.empty() ? "Нет активного трека" : error, 3);
                return;
            }
            const auto& uri = current.track_uri;
            auto saved = core->api.check_saved_tracks({uri});
            if (saved.empty() || saved.front() < 0) { playback_toast(core, hwnd, "Не удалось проверить лайк"); return; }
            bool target = !saved.front();
            if (!core->api.set_saved_track(uri, target, error)) { playback_toast(core, hwnd, error); return; }
            cache_like(core, uri, target);
        });
        return;
    }
    PlayerSnapshot snap = core_->soloist.snapshot();
    if (snap.track_uri.empty()) {
        show_toast("Нет активного трека", 3, 2200);
        return;
    }
    if (!core_->api.is_signed_in()) {
        show_toast("Для лайков войдите в Spotify (Настройки)", 3, 3000);
        return;
    }
    do_toggle_row_like(snap.track_uri);
}

void MainWindow::do_toggle_row_like(const std::string& uri) {
    if (uri.find(":track:") == std::string::npos) return;
    if (!core_->api.is_signed_in()) {
        show_toast("Для лайков войдите в Spotify (Настройки)", 3, 3000);
        return;
    }

    int current = -1;
    PlayerSnapshot snap = core_->soloist.snapshot();
    if (snap.track_uri == uri) current = snap.is_liked;
    if (current == -1) {
        std::lock_guard<std::mutex> lk(core_->list_mtx);
        for (const auto& t : core_->full_main_items) if (t.uri == uri && t.is_liked != -1) { current = t.is_liked; break; }
        if (current == -1) for (const auto& t : core_->search_items) if (t.uri == uri && t.is_liked != -1) { current = t.is_liked; break; }
        if (current == -1) for (const auto& t : core_->lib_items) if (t.uri == uri && t.is_liked != -1) { current = t.is_liked; break; }
    }
    bool target = (current != 1);

    auto core = core_;
    cache_like(core, uri, target ? 1 : 0);
    InvalidateRect(hwnd_, nullptr, FALSE);
    if (!post_control(core, hwnd_, [core, hwnd = hwnd_, uri, target, current]() mutable {
        std::string error;
        if (current == -1) {
            auto saved = core->api.check_saved_tracks({uri});
            if (!saved.empty() && saved.front() >= 0) {
                current = saved.front();
                target = current != 1;
                cache_like(core, uri, target);
            }
        }
        bool ok = core->api.set_saved_track(uri, target, error);
        if (!ok) cache_like(core, uri, current);
        if (core->ui_alive.load() && IsWindow(hwnd)) PostMessageW(hwnd, WM_APP_LIST_READY, 0, 0);
        playback_toast(core, hwnd, ok ? (target ? "Добавлено в Любимые" : "Удалено из Любимых")
                                     : (error.empty() ? "Ошибка сохранения лайка" : error), ok ? 1 : 2);
    })) cache_like(core, uri, current);
}

void MainWindow::do_play_uri(const std::string& uri) {
    if (local_player(core_)) {
        if (!core_->soloist.cmd_play(uri)) show_toast("Не удалось запустить трек", 2);
    } else {
        remote_command(core_, hwnd_, [uri](SpotifyApi& api, std::string& error) {
            return api.play_uri(uri, {}, error);
        }, 300);
    }
}

namespace {
void run_play_uris_batch_async(const Core& core, HWND hwnd, std::vector<std::string> uris, int offset_pos) {
    if (uris.empty()) return;
    if (offset_pos < 0 || offset_pos >= static_cast<int>(uris.size())) offset_pos = 0;

    if (local_player(core) && !core->soloist.snapshot().is_active_device) {
        core->soloist.run_ctl_command("activate");
        std::this_thread::sleep_for(std::chrono::milliseconds(250));
    }
    std::string error;
    bool ok = core->api.play_uris(uris, offset_pos, device_name(core), error);
    if (!ok && local_player(core)) {
        ok = core->soloist.cmd_play(uris[static_cast<size_t>(offset_pos)]);
        if (ok) {
            std::this_thread::sleep_for(std::chrono::milliseconds(250));
            for (size_t i = static_cast<size_t>(offset_pos + 1); i < uris.size() && i < static_cast<size_t>(offset_pos + 25); ++i) {
                if (core->shutting_down.load() || !core->soloist.cmd_add_to_queue(uris[i])) break;
            }
            playback_toast(core, hwnd, "Через Soloist можно запустить до 25 треков за раз", 3);
        }
    }
    if (!ok) {
        playback_toast(core, hwnd, error.empty() ? "Не удалось запустить список" : error);
        return;
    }
    std::this_thread::sleep_for(std::chrono::milliseconds(500));
    if (core->shutting_down.load()) return;
    if (local_player(core)) core->soloist.cmd_refresh_queue();
    else refresh_remote(core);
    if (core->ui_alive.load() && IsWindow(hwnd)) PostMessageW(hwnd, WM_APP_LIST_READY, 0, 0);
}
} // namespace

void MainWindow::do_play_uris_batch(std::vector<std::string> uris, int offset_pos) {
    if (uris.empty()) return;
    if (!core_->api.is_signed_in()) {
        do_play_uri(uris[static_cast<size_t>(std::clamp(offset_pos, 0, static_cast<int>(uris.size()) - 1))]);
        return;
    }
    auto core = core_;
    post_control(core, hwnd_, [core, hwnd = hwnd_, uris = std::move(uris), offset_pos]() mutable {
        run_play_uris_batch_async(core, hwnd, std::move(uris), offset_pos);
    });
}

void MainWindow::do_play_all_liked() {
    if (!core_->api.is_signed_in()) {
        show_toast("Войдите в Spotify в Настройках для Любимых треков", 3, 2800);
        return;
    }
    std::vector<std::string> cached_uris;
    {
        std::lock_guard<std::mutex> lk(core_->list_mtx);
        const std::vector<TrackItem>* src = nullptr;
        if (view_mode_ == ViewMode::Full && full_section_ == FullSection::Liked) {
            src = &core_->full_main_items;
        } else if (view_mode_ == ViewMode::Mini && active_tab_ == DrawerTab::Library && lib_sub_ == LibrarySub::SavedTracks) {
            src = &core_->lib_items;
        }
        if (src) {
            for (const auto& it : *src) {
                if (!it.is_playlist && it.uri.find(":track:") != std::string::npos) {
                    cached_uris.push_back(it.uri);
                    if (cached_uris.size() >= 100) break;
                }
            }
        }
    }
    show_toast("Запуск Любимых треков (до 100)", 0, 2200);
    auto core = core_;
    post_control(core, hwnd_, [core, hwnd = hwnd_, uris = std::move(cached_uris)]() mutable {
        int offset = static_cast<int>(uris.size());
        bool more = true;
        // Reuse the visible page and request at most two more pages, including
        // the case where the mini player cached just the first 30 tracks.
        for (int page = 0; page < 2 && more && uris.size() < 100; ++page) {
            if (core->shutting_down.load()) return;
            std::string error;
            int count = std::min(50, 100 - static_cast<int>(uris.size()));
            auto saved = core->api.get_saved_tracks(offset, count, error, &more);
            if (!error.empty()) {
                playback_toast(core, hwnd, error);
                if (uris.empty()) return;
                break;
            }
            offset += count;
            for (const auto& item : saved) {
                if (item.uri.find(":track:") != std::string::npos &&
                    std::find(uris.begin(), uris.end(), item.uri) == uris.end()) uris.push_back(item.uri);
                if (uris.size() >= 100) break;
            }
        }
        if (uris.empty()) {
            playback_toast(core, hwnd, "В разделе Любимые нет треков", 3);
            return;
        }
        run_play_uris_batch_async(core, hwnd, std::move(uris), 0);
    });
}

void MainWindow::do_play_row(int row_index, const std::string& uri) {
    if (uri.empty()) return;

    std::string ctx_uri;
    bool use_context = false;
    std::vector<std::string> list_uris;
    int offset_in_list = 0;

    {
        std::lock_guard<std::mutex> lk(core_->list_mtx);
        if (view_mode_ == ViewMode::Full &&
            (full_section_ == FullSection::Playlist || full_section_ == FullSection::Album) &&
            !core_->full_context_uri.empty() &&
            uri.find(":track:") != std::string::npos) {
            ctx_uri = core_->full_context_uri;
            use_context = true;
        } else if (uri.find(":track:") != std::string::npos) {
            const std::vector<TrackItem>* src = nullptr;
            if (view_mode_ == ViewMode::Full) {
                if (full_section_ == FullSection::Liked ||
                    (full_section_ == FullSection::Recommendations && rec_sub_ != RecSub::Wave)) {
                    src = &core_->full_main_items;
                }
            } else if (active_tab_ == DrawerTab::Library && lib_sub_ == LibrarySub::SavedTracks) {
                src = &core_->lib_items;
            }

            if (src && !src->empty() && row_index >= 0 && row_index < static_cast<int>(src->size())) {
                int start = std::max(0, row_index - 20);
                int end = std::min(static_cast<int>(src->size()), start + 100);
                for (int i = start; i < end; ++i) {
                    const auto& it = (*src)[static_cast<size_t>(i)];
                    if (!it.is_playlist && it.uri.find(":track:") != std::string::npos) {
                        if (i == row_index) offset_in_list = static_cast<int>(list_uris.size());
                        list_uris.push_back(it.uri);
                    }
                }
            }
        }
    }

    if (use_context && core_->api.is_signed_in()) {
        auto core = core_;
        post_control(core, hwnd_, [core, hwnd = hwnd_, ctx_uri, uri] {
            if (local_player(core) && !core->soloist.snapshot().is_active_device) {
                core->soloist.run_ctl_command("activate");
                std::this_thread::sleep_for(std::chrono::milliseconds(250));
            }
            std::string error;
            if (!core->api.play_in_context(ctx_uri, uri, device_name(core), error) &&
                !(local_player(core) && core->soloist.cmd_play(uri))) {
                playback_toast(core, hwnd, error.empty() ? "Не удалось запустить трек" : error);
                return;
            }
            std::this_thread::sleep_for(std::chrono::milliseconds(400));
            if (core->shutting_down.load()) return;
            if (local_player(core)) core->soloist.cmd_refresh_queue();
            else refresh_remote(core);
        });
    } else if (list_uris.size() > 1) {
        do_play_uris_batch(std::move(list_uris), offset_in_list);
    } else {
        do_play_uri(uri);
    }
}

void MainWindow::do_queue_uri(const std::string& uri) {
    if (local_player(core_)) {
        if (core_->soloist.cmd_add_to_queue(uri)) {
            core_->soloist.cmd_refresh_queue();
            show_toast("Трек добавлен в очередь", 1, 2200);
        } else show_toast("Не удалось добавить в очередь", 2);
    } else if (core_->api.is_signed_in()) {
        auto core = core_;
        post_control(core, hwnd_, [core, hwnd = hwnd_, uri] {
            std::string error;
            bool ok = core->api.add_to_queue(uri, error);
            playback_toast(core, hwnd, ok ? "Трек добавлен в очередь" : (error.empty() ? "Не удалось добавить в очередь" : error), ok ? 1 : 2);
        });
    } else {
        show_toast("Войдите в Spotify в Настройках для очереди", 3, 2800);
    }
}

void MainWindow::do_poll_remote() {
    uint64_t now = GetTickCount64();
    if (now - last_remote_poll_tick_ < 800) return;
    auto core = core_;
    if (core->remote_poll_pending.exchange(true)) return;
    if (core->jobs.post([core] {
        refresh_remote(core);
        core->remote_poll_pending.store(false);
    })) last_remote_poll_tick_ = now;
    else core->remote_poll_pending.store(false);
}

} // namespace sl
