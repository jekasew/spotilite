#include "ui_common.hpp"
#include <cstring>

namespace sl {
namespace {
std::wstring menu_text(const std::string& value) {
    std::wstring result;
    for (auto c : utf8_to_wide(value)) {
        if (result.size() >= 72 && (c < 0xdc00 || c > 0xdfff)) { result += L"…"; break; }
        if (c == L'&') result += L'&';
        result += c < 32 ? L' ' : c;
    }
    return result;
}

bool copy_link(HWND owner, const std::string& uri) {
    if (uri.rfind("spotify:track:", 0) != 0) return false;
    auto link = utf8_to_wide("https://open.spotify.com/track/" + uri.substr(14));
    const size_t bytes = (link.size() + 1) * sizeof(wchar_t);
    HGLOBAL mem = GlobalAlloc(GMEM_MOVEABLE, bytes);
    if (!mem) return false;
    auto ptr = GlobalLock(mem);
    if (!ptr) { GlobalFree(mem); return false; }
    std::memcpy(ptr, link.c_str(), bytes);
    GlobalUnlock(mem);
    if (!OpenClipboard(owner)) { GlobalFree(mem); return false; }
    bool ok = EmptyClipboard() && SetClipboardData(CF_UNICODETEXT, mem);
    CloseClipboard();
    if (!ok) GlobalFree(mem);
    return ok;
}
} // namespace

void MainWindow::remember_playlist(const std::string& uri, const std::string& title) {
    std::lock_guard lock(config_mutex);
    if (!core_->cfg.remember_playlist || uri.rfind("spotify:playlist:",0) != 0) return;
    core_->cfg.last_playlist_uri = uri;
    core_->cfg.last_playlist_title = title;
}

void MainWindow::show_history() {
    const auto history = core_->cfg.search_history;
    if (history.empty()) { show_toast("Недавних запросов пока нет"); return; }
    HMENU menu = CreatePopupMenu();
    if (!menu) return;
    for (size_t i=0; i<history.size(); ++i) AppendMenuW(menu, MF_STRING, i+1, menu_text(history[i]).c_str());
    AppendMenuW(menu, MF_SEPARATOR,0,nullptr);
    AppendMenuW(menu, MF_STRING, 100, L"Очистить историю");
    RECT r{}; GetWindowRect(ed_search_, &r);
    int id = TrackPopupMenu(menu,TPM_RETURNCMD | TPM_NONOTIFY, r.left,r.bottom+S(6),0,hwnd_,nullptr);
    DestroyMenu(menu);
    if (id == 100) {
        std::lock_guard lock(config_mutex);
        core_->cfg.search_history.clear();
        if (!save_config(core_->cfg)) show_toast("Не удалось сохранить изменения",2);
    } else if (id>0 && id<=static_cast<int>(history.size())) {
        SetWindowTextW(ed_search_,utf8_to_wide(history[id-1]).c_str());
        trigger_search_from_enter();
    }
}

void append_sleep_menu(HMENU menu, const SleepTimer& timer) {
    HMENU sub = CreatePopupMenu();
    if (!sub) return;
    std::wstring label = L"Таймер сна";
    if (timer.deadline) {
        auto now = GetTickCount64();
        auto left = (std::max(timer.deadline, now)-now+59999)/60000;
        label += L"   ·   " + std::to_wstring(left) + L" мин";
        AppendMenuW(sub, MF_STRING, TM_SLEEP_OFF, L"Отменить таймер");
        AppendMenuW(sub, MF_SEPARATOR, 0, nullptr);
    }
    for (int i=1; i<=4; ++i) AppendMenuW(sub, MF_STRING, TM_SLEEP_OFF+i, (std::to_wstring(i*15)+L" мин").c_str());
    AppendMenuW(menu, MF_POPUP, reinterpret_cast<UINT_PTR>(sub),label.c_str());
}

void MainWindow::show_context_menu(POINT screen_point) {
    enum { PlayTrack = 11, LikeTrack, QueueTrack, CopyTrack, Order, Big, Search };
    const auto snap = core_->soloist.snapshot();
    std::string uri = snap.track_uri;
    POINT pt = screen_point; ScreenToClient(hwnd_,&pt);
    for (auto it=hitboxes_.rbegin(); it!=hitboxes_.rend(); ++it) {
        if (PtInRect(&it->rc,pt) && it->id>=HIT_ROW_PLAY_BASE && it->id<HIT_LYRIC_SEEK_BASE) {
            uri = it->payload;
            break;
        }
    }
    HMENU menu=CreatePopupMenu();
    if (!menu) return;
    if (uri.rfind("spotify:track:",0)==0) {
        AppendMenuW(menu,MF_STRING,PlayTrack,L"Воспроизвести трек");
        AppendMenuW(menu,MF_STRING,QueueTrack,L"Добавить в очередь");
        AppendMenuW(menu,MF_STRING,LikeTrack,L"Добавить или убрать из любимых");
        AppendMenuW(menu,MF_STRING,CopyTrack,L"Копировать ссылку на трек");
        AppendMenuW(menu,MF_SEPARATOR,0,nullptr);
    }
    if (!snap.queue.empty()) AppendMenuW(menu,MF_STRING,Order,L"Изменить порядок треков…");
    AppendMenuW(menu,MF_STRING,Search,L"Поиск\tCtrl+F");
    AppendMenuW(menu,MF_STRING,Big,view_mode_==ViewMode::Full ? L"Свернуть плеер" : L"Большой режим");
    AppendMenuW(menu,MF_STRING | (view_mode_==ViewMode::Compact?MF_CHECKED:0),TM_COMPACT,L"Компактный режим\tF8");
    AppendMenuW(menu,MF_STRING | (lyrics_overlay_.visible()?MF_CHECKED:0),TM_LYRICS,L"Текст поверх окон\tF9");
    append_sleep_menu(menu,sleep_);
    AppendMenuW(menu,MF_SEPARATOR,0,nullptr);
    AppendMenuW(menu,MF_STRING,TM_SETTINGS,L"Настройки");
    AppendMenuW(menu,MF_STRING,TM_SHOW_HIDE,L"В трей");
    AppendMenuW(menu,MF_STRING,TM_EXIT,L"Выход");
    int id=TrackPopupMenu(menu,TPM_RETURNCMD|TPM_NONOTIFY|TPM_RIGHTBUTTON,screen_point.x,screen_point.y,0,hwnd_,nullptr);
    DestroyMenu(menu);
    if (!IsWindow(hwnd_)) return;
    switch (id) {
        case 0: break;
        case PlayTrack: do_play_uri(uri); break;
        case LikeTrack: do_toggle_row_like(uri); break;
        case QueueTrack: do_queue_uri(uri); break;
        case CopyTrack: {
            bool ok=copy_link(hwnd_,uri);
            show_toast(ok?"Ссылка скопирована":"Ошибка буфера обмена",ok?1:2); break;
        }
        case Order: show_queue_editor(); break;
        case Big: toggle_view_mode(); break;
        case Search: SendMessageW(hwnd_,WM_HOTKEY,HK_SEARCH,0); break;
        default: SendMessageW(hwnd_,WM_COMMAND,id,0); break;
    }
}

void MainWindow::toggle_lyrics_overlay() {
    if (lyrics_overlay_.visible()) lyrics_overlay_.close();
    else {
        lyrics_overlay_.open(hwnd_,dpi_);
        if (!lyrics_overlay_.visible()) { show_toast("Не удалось открыть текст",2); return; }
        update_overlay(core_->soloist.snapshot());
    }
    refresh_timers();
}
void MainWindow::update_overlay(const PlayerSnapshot& snap) {
    lyrics_overlay_.update(core_,snap);
}

void MainWindow::show_queue_editor() {
    auto tracks = core_->soloist.snapshot().queue;
    std::erase_if(tracks, [](const auto& track){ return track.uri.rfind("spotify:track:",0)!=0; });
    if (tracks.size()<2) { show_toast("Нужно хотя бы два трека в очереди",3); return; }
    if (!core_->api.is_signed_in()) { show_toast("Войдите в Spotify для запуска списка",3); return; }
    queue_editor_.open(hwnd_,dpi_,std::move(tracks),[this](std::vector<std::string> order) {
        // Do not fall back to appending duplicates to the user's existing queue.
        auto core = core_;
        if (!core->jobs.post_control([core, hwnd = hwnd_, order = std::move(order)] {
            std::string error, device;
            { std::lock_guard guard(config_mutex); device = core->cfg.device_name; }
            bool ok = core->api.play_uris(order, 0, device, error);
            if (!core->ui_alive.load()) return;
            auto* payload = new ToastPayload{ok ? "Запущен новый порядок" : (error.empty()?"Не удалось запустить список":error),ok?1:2,3000};
            if (!PostMessageW(hwnd, WM_APP_TOAST,0,reinterpret_cast<LPARAM>(payload))) delete payload;
            if (ok) PostMessageW(hwnd, WM_APP_REFRESH_QUEUE,0,0);
        })) show_toast("Плеер занят. Повторите действие",3);
    });
}

void MainWindow::set_sleep_timer(int minutes) {
    KillTimer(hwnd_, TIMER_SLEEP_ID);
    if (sleep_.sent_volume >= 0 && sleep_.device == core_->soloist.snapshot().active_device_name)
        do_volume(sleep_.initial_volume);
    sleep_ = {};
    if (minutes>0) {
        sleep_.deadline = GetTickCount64() + static_cast<uint64_t>(minutes)*60000;
        SetTimer(hwnd_,TIMER_SLEEP_ID,static_cast<UINT>(minutes*60000-SleepTimer::prepare_ms),nullptr);
        show_toast("Таймер сна на " + std::to_string(minutes) + " мин",1);
    } else show_toast("Таймер сна отменён");
    refresh_timers();
}
void MainWindow::tick_sleep_timer() {
    if (!sleep_.deadline) return;
    auto snap = core_->soloist.snapshot();
    auto now = GetTickCount64();
    const bool local = !core_->cfg.remote_only_mode && core_->soloist.is_ws_connected();
    if (now + SleepTimer::fade_ms < sleep_.deadline) {
        // Wake the remote player only shortly before the fade, even for a one-hour timer.
        if (!local && core_->api.is_signed_in()) do_poll_remote();
        refresh_timers();
        SetTimer(hwnd_,TIMER_SLEEP_ID,static_cast<UINT>(sleep_.deadline-now-SleepTimer::fade_ms),nullptr);
        return;
    }
    if (sleep_.initial_volume<0) {
        sleep_.initial_volume = std::clamp(snap.volume,0,100);
        sleep_.device = snap.active_device_name;
        SetTimer(hwnd_,TIMER_SLEEP_ID,local?500:1500,nullptr);
    }
    if (snap.active_device_name != sleep_.device) {
        KillTimer(hwnd_,TIMER_SLEEP_ID); sleep_={}; refresh_timers();
        show_toast("Устройство изменилось. Таймер отключён",3); return;
    }
    if (now < sleep_.deadline) {
        const int vol = sleep_.volume_at(now);
        if (snap.playing && vol!=sleep_.sent_volume) { do_volume(vol); sleep_.sent_volume=vol; }
        return;
    }
    KillTimer(hwnd_,TIMER_SLEEP_ID);
    const int restore = sleep_.sent_volume >= 0 ? sleep_.initial_volume : -1;
    sleep_={}; refresh_timers();
    if (local) {
        if (snap.playing) core_->soloist.cmd_pause();
        if (restore>=0) core_->soloist.cmd_set_volume(restore);
    } else if (core_->api.is_signed_in()) {
        auto core=core_;
        core->pending_volume.store(-1);
        if (!core->jobs.post_control([core,restore,hwnd=hwnd_] {
            std::string error;
            bool ok = core->api.remote_pause(error);
            if (restore>=0) ok = core->api.remote_volume(restore,error) && ok;
            if (!ok && core->ui_alive.load()) {
                auto* p = new ToastPayload{"Проверьте паузу и громкость на устройстве",3,4000};
                if (!PostMessageW(hwnd,WM_APP_TOAST,0,reinterpret_cast<LPARAM>(p))) delete p;
            }
        })) show_toast("Не удалось поставить на паузу",2);
    }
}
} // namespace sl
