#include "draw.hpp"
#include "ui_memory.hpp"

namespace sl {

namespace {
std::unique_ptr<Gdiplus::Bitmap> decode_and_shrink_cover(const std::vector<uint8_t>& bytes, int target_px) {
    if (bytes.empty()) return nullptr;
    HGLOBAL hg = GlobalAlloc(GMEM_MOVEABLE, bytes.size());
    if (!hg) return nullptr;
    void* ptr = GlobalLock(hg);
    if (!ptr) {
        GlobalFree(hg);
        return nullptr;
    }
    memcpy(ptr, bytes.data(), bytes.size());
    GlobalUnlock(hg);

    IStream* stm = nullptr;
    if (CreateStreamOnHGlobal(hg, TRUE, &stm) != S_OK || !stm) {
        GlobalFree(hg);
        return nullptr;
    }

    std::unique_ptr<Gdiplus::Bitmap> src(Gdiplus::Bitmap::FromStream(stm));
    auto release_stream = [](IStream* stream) { stream->Release(); };
    std::unique_ptr<IStream, decltype(release_stream)> stream(stm, release_stream);
    // The source bitmap may still decode lazily from the stream.
    auto bitmap = std::move(src);
    if (!bitmap || bitmap->GetLastStatus() != Gdiplus::Ok || bitmap->GetWidth() == 0) {
        return nullptr;
    }

    auto small = std::make_unique<Gdiplus::Bitmap>(target_px, target_px, PixelFormat32bppPARGB);
    Gdiplus::Graphics g(small.get());
    g.SetInterpolationMode(Gdiplus::InterpolationModeHighQualityBicubic);
    g.SetSmoothingMode(Gdiplus::SmoothingModeAntiAlias);
    if (g.DrawImage(bitmap.get(), 0, 0, target_px, target_px) != Gdiplus::Ok) return nullptr;
    return small;
}

HICON create_tray_hicon() {
    Gdiplus::Bitmap bmp(32, 32, PixelFormat32bppPARGB);
    Gdiplus::Graphics g(&bmp);
    g.SetSmoothingMode(Gdiplus::SmoothingModeAntiAlias);
    g.Clear(Gdiplus::Color(0, 0, 0, 0));

    Gdiplus::SolidBrush bg(pal::Accent());
    g.FillEllipse(&bg, 1.0f, 1.0f, 30.0f, 30.0f);

    Gdiplus::SolidBrush glyph(pal::Deep());
    Gdiplus::PointF tri[3] = {{12.0f, 9.0f}, {24.0f, 16.0f}, {12.0f, 23.0f}};
    g.FillPolygon(&glyph, tri, 3);

    HICON icon = nullptr;
    bmp.GetHICON(&icon);
    return icon;
}

} // namespace

MainWindow::MainWindow() : core_(std::make_shared<SharedCore>()) {}

MainWindow::~MainWindow() {
    if (hwnd_tooltip_ && IsWindow(hwnd_tooltip_)) {
        DestroyWindow(hwnd_tooltip_);
        hwnd_tooltip_ = nullptr;
    }
    unregister_hotkeys();
    remove_tray();
    if (br_edit_) DeleteObject(br_edit_);
    if (font_edit_) DeleteObject(font_edit_);
}

bool MainWindow::create(HINSTANCE hInst, int nCmdShow, bool start_in_tray) {
    hinst_ = hInst;
    const bool first_run = !load_config(core_->cfg);
    if (core_->cfg.compact_mode) view_mode_ = ViewMode::Compact;
    pal::set_theme(core_->cfg.theme, nullptr);
    hidden_to_tray_ = start_in_tray;

    WNDCLASSEXW wc{};
    wc.cbSize = sizeof(wc);
    wc.style = CS_HREDRAW | CS_VREDRAW | CS_DBLCLKS;
    wc.lpfnWndProc = MainWindow::WndProc;
    wc.hInstance = hInst;
    wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    wc.lpszClassName = L"SpotiLiteMainClass";
    tray_icon_ = reinterpret_cast<HICON>(LoadImageW(hInst, MAKEINTRESOURCEW(1), IMAGE_ICON, 32, 32, LR_DEFAULTCOLOR));
    if (!tray_icon_) tray_icon_ = create_tray_hicon();
    wc.hIcon = reinterpret_cast<HICON>(LoadImageW(hInst, MAKEINTRESOURCEW(1), IMAGE_ICON, 0, 0, LR_DEFAULTSIZE | LR_SHARED));
    if (!wc.hIcon) wc.hIcon = tray_icon_;
    wc.hIconSm = tray_icon_;
    if (!RegisterClassExW(&wc)) return false;

    HDC screen = GetDC(nullptr);
    dpi_ = GetDeviceCaps(screen, LOGPIXELSX);
    if (dpi_ <= 0) dpi_ = 96;
    ReleaseDC(nullptr, screen);

    int w = window_width();
    int h = window_height();
    int x = core_->cfg.window_x;
    int y = core_->cfg.window_y;
    if (x == -1 && y == -1) {
        RECT wa{};
        SystemParametersInfoW(SPI_GETWORKAREA, 0, &wa, 0);
        x = wa.right - w - S(24);
        y = wa.bottom - h - S(24);
    }
    mini_x_ = x;
    mini_y_ = y;

    DWORD ex_style = WS_EX_APPWINDOW;
    if (core_->cfg.always_on_top) ex_style |= WS_EX_TOPMOST;

    hwnd_ = CreateWindowExW(
        ex_style,
        L"SpotiLiteMainClass",
        L"SpotiLite",
        WS_POPUP | WS_CLIPCHILDREN,
        x, y, w, h,
        nullptr, nullptr, hInst, this);

    if (!hwnd_) return false;
    fit_to_desktop(x, y);

    BOOL dark = TRUE;
    DwmSetWindowAttribute(hwnd_, DWMWA_USE_IMMERSIVE_DARK_MODE, &dark, sizeof(dark));
    DWORD corner = DWMWCP_ROUND;
    DwmSetWindowAttribute(hwnd_, DWMWA_WINDOW_CORNER_PREFERENCE, &corner, sizeof(corner));

    init_tooltip();

    auto core = core_;
    HWND hwnd = hwnd_;
    core_->soloist.set_notify_callback([weak = std::weak_ptr<SharedCore>(core), hwnd](bool track_changed) {
        if (auto current = weak.lock(); current && current->ui_alive.load() && IsWindow(hwnd)) {
            PostMessageW(hwnd, WM_APP_STATE_UPDATED, track_changed ? 1 : 0, 0);
        }
    });

    core_->soloist.start(core_->cfg);
    refresh_timers();

    init_tray();
    register_hotkeys();

    if (start_in_tray) {
        hide_to_tray();
    } else {
        ShowWindow(hwnd_, nCmdShow);
        UpdateWindow(hwnd_);
        if (first_run) PostMessageW(hwnd_, WM_COMMAND, TM_SETTINGS, 0);
    }

    if (!start_in_tray && core_->cfg.remote_only_mode && core_->api.is_signed_in()) {
        do_poll_remote();
    }
    return true;
}

void MainWindow::trigger_search_from_enter() {
    if (!ed_search_) return;
    int len = GetWindowTextLengthW(ed_search_);
    std::wstring w(static_cast<size_t>(len + 1), L'\0');
    GetWindowTextW(ed_search_, w.data(), len + 1);
    w.resize(static_cast<size_t>(len));
    std::string q = trim(wide_to_utf8(w));
    if (q.empty()) { show_history(); return; }
    if (ed_filter_) SetWindowTextW(ed_filter_, L"");
    if (view_mode_ == ViewMode::Full) {
        full_section_ = FullSection::Search;
        can_go_back_to_search_ = false;
        list_scroll_ = 0;
        apply_window_size(false);
    }
    do_search(q);
}

void MainWindow::on_filter_changed() {
    if (!ed_filter_) return;
    int len = GetWindowTextLengthW(ed_filter_);
    std::wstring w(static_cast<size_t>(len + 1), L'\0');
    GetWindowTextW(ed_filter_, w.data(), len + 1);
    w.resize(static_cast<size_t>(len));
    {
        std::lock_guard<std::mutex> lk(core_->list_mtx);
        core_->full_filter_query = trim(wide_to_utf8(w));
    }
    list_scroll_ = 0;
    InvalidateRect(hwnd_, nullptr, FALSE);
}

void MainWindow::trigger_filter_escape() {
    if (ed_filter_) {
        SetWindowTextW(ed_filter_, L"");
    }
    {
        std::lock_guard<std::mutex> lk(core_->list_mtx);
        core_->full_filter_query.clear();
    }
    list_scroll_ = 0;
    InvalidateRect(hwnd_, nullptr, FALSE);
}

bool MainWindow::handle_window_keydown(WPARAM vk) {
    if (vk == VK_F8) { toggle_compact(); return true; }
    if (vk == VK_F9) { toggle_lyrics_overlay(); return true; }
    if (vk == VK_TAB) {
        bool shift = (GetKeyState(VK_SHIFT) & 0x8000) != 0;
        std::vector<int> ring;
        ring.reserve(hitboxes_.size());
        for (const auto& hb : hitboxes_) {
            if (hb.id == HIT_SEEK_BAR || hb.id == HIT_VOL_BAR ||
                hb.id == HIT_SCROLL_MAIN || hb.id == HIT_SCROLL_SIDEBAR) {
                continue;
            }
            bool dup = false;
            for (int r : ring) {
                if (r == hb.id) { dup = true; break; }
            }
            if (!dup) ring.push_back(hb.id);
        }
        if (ring.empty()) return false;
        keyboard_focus_visible_ = true;
        int cur = -1;
        for (size_t i = 0; i < ring.size(); ++i) {
            if (ring[i] == focused_btn_id_) { cur = static_cast<int>(i); break; }
        }
        if (cur < 0) focused_btn_id_ = shift ? ring.back() : ring.front();
        else {
            int next = shift ? (cur - 1 + static_cast<int>(ring.size())) % static_cast<int>(ring.size())
                             : (cur + 1) % static_cast<int>(ring.size());
            focused_btn_id_ = ring[static_cast<size_t>(next)];
        }
        InvalidateRect(hwnd_, nullptr, FALSE);
        return true;
    }

    if ((vk == VK_RETURN || vk == VK_SPACE) && keyboard_focus_visible_ && focused_btn_id_ != 0) {
        for (const auto& hb : hitboxes_) {
            if (hb.id == focused_btn_id_) {
                on_command_hit(hb.id, hb.payload, hb.aux);
                return true;
            }
        }
    }

    if (vk == VK_SPACE) {
        do_toggle_play();
        return true;
    }
    if (vk == VK_ESCAPE) {
        if (keyboard_focus_visible_) {
            keyboard_focus_visible_ = false;
            focused_btn_id_ = 0;
            InvalidateRect(hwnd_, nullptr, FALSE);
            return true;
        }
        if (view_mode_ == ViewMode::Mini && active_tab_ != DrawerTab::None) {
            toggle_tab(active_tab_);
            return true;
        }
        return true;
    }
    if (vk == VK_LEFT || vk == VK_RIGHT) {
        PlayerSnapshot snap = core_->soloist.snapshot();
        if (snap.duration_ms > 0) {
            int64_t cur = snap.interpolated_position_ms(GetTickCount64());
            int64_t next_pos = std::clamp<int64_t>(cur + (vk == VK_RIGHT ? 5000 : -5000), 0, snap.duration_ms);
            do_seek(next_pos);
        }
        return true;
    }
    if ((vk == 'F' || vk == 'f') && (GetKeyState(VK_CONTROL) & 0x8000)) {
        if (view_mode_ == ViewMode::Compact) toggle_compact();
        if (view_mode_ == ViewMode::Mini && active_tab_ != DrawerTab::Search) {
            toggle_tab(DrawerTab::Search);
        }
        if (ed_search_ && IsWindowVisible(ed_search_)) SetFocus(ed_search_);
        return true;
    }
    if ((vk == 'L' || vk == 'l') && !(GetKeyState(VK_CONTROL) & 0x8000)) {
        do_toggle_like();
        return true;
    }
    return false;
}

LRESULT CALLBACK MainWindow::WndProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam) {
    MainWindow* self = nullptr;
    if (msg == WM_NCCREATE) {
        auto* cs = reinterpret_cast<CREATESTRUCTW*>(lParam);
        self = reinterpret_cast<MainWindow*>(cs->lpCreateParams);
        SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(self));
        self->hwnd_ = hwnd;
    } else {
        self = reinterpret_cast<MainWindow*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
    }
    if (self) return self->handle_msg(msg, wParam, lParam);
    return DefWindowProcW(hwnd, msg, wParam, lParam);
}

void MainWindow::init_tray() {
    if (tray_added_ || !hwnd_) return;
    nid_.cbSize = sizeof(nid_);
    nid_.hWnd = hwnd_;
    nid_.uID = 1;
    nid_.uFlags = NIF_ICON | NIF_MESSAGE | NIF_TIP;
    nid_.uCallbackMessage = WM_APP_TRAY_MSG;
    nid_.hIcon = tray_icon_;
    wcscpy_s(nid_.szTip, L"SpotiLite");
    if (Shell_NotifyIconW(NIM_ADD, &nid_)) {
        tray_added_ = true;
    }
}

void MainWindow::remove_tray() {
    if (tray_added_) {
        Shell_NotifyIconW(NIM_DELETE, &nid_);
        tray_added_ = false;
    }
    if (tray_icon_) {
        DestroyIcon(tray_icon_);
        tray_icon_ = nullptr;
    }
}

void MainWindow::init_tooltip() {
    if (hwnd_tooltip_ || !hwnd_) return;
    hwnd_tooltip_ = CreateWindowExW(
        WS_EX_TOPMOST,
        TOOLTIPS_CLASSW,
        nullptr,
        WS_POPUP | TTS_NOPREFIX | TTS_ALWAYSTIP,
        CW_USEDEFAULT, CW_USEDEFAULT, CW_USEDEFAULT, CW_USEDEFAULT,
        hwnd_, nullptr, hinst_, nullptr);
    if (!hwnd_tooltip_) return;

    SendMessageW(hwnd_tooltip_, TTM_SETDELAYTIME, TTDT_INITIAL, 450);
    SendMessageW(hwnd_tooltip_, TTM_SETDELAYTIME, TTDT_AUTOPOP, 5000);
    SendMessageW(hwnd_tooltip_, TTM_SETMAXTIPWIDTH, 0, 280);

    tt_info_ = {};
    tt_info_.cbSize = sizeof(TOOLINFOW);
    tt_info_.uFlags = TTF_IDISHWND | TTF_SUBCLASS;
    tt_info_.hwnd = hwnd_;
    tt_info_.uId = reinterpret_cast<UINT_PTR>(hwnd_);
    tt_info_.hinst = hinst_;
    tt_info_.lpszText = const_cast<wchar_t*>(L"");
    SendMessageW(hwnd_tooltip_, TTM_ADDTOOLW, 0, reinterpret_cast<LPARAM>(&tt_info_));
}

std::wstring MainWindow::tooltip_text_for_hit(int hit_id) const {
    if (hit_id == 0) return {};
    switch (hit_id) {
        case HIT_HISTORY: return L"История поиска";
        case HIT_EDIT_QUEUE: return L"Собрать новый порядок воспроизведения";
        case HIT_COMPACT: return L"Компактный режим (F8)";
        case HIT_TOGGLE_MODE:
            if (view_mode_ == ViewMode::Compact) return L"Вернуться в мини-плеер";
            return view_mode_ == ViewMode::Full ? L"Свернуть в мини-плеер" : L"Развернуть в полный вид";
        case HIT_VISUALIZER:
            return core_->cfg.show_visualizer ? L"Скрыть волну по звуку" : L"Включить волну по звуку";
        case HIT_PIN:
            return core_->cfg.always_on_top ? L"Открепить окно" : L"Закрепить поверх всех окон";
        case HIT_SETTINGS:
            return L"Настройки";
        case HIT_MINIMIZE:
            return L"Свернуть в трей";
        case HIT_CLOSE:
            return core_->cfg.minimize_to_tray ? L"Скрыть в трей" : L"Закрыть";
        case HIT_LIKE:
            return L"Добавить или убрать из Любимых";
        case HIT_SHUFFLE:
            return L"Перемешивание треков";
        case HIT_PREV:
            return L"Предыдущий трек";
        case HIT_PLAY_PAUSE:
            return L"Воспроизвести или пауза";
        case HIT_NEXT:
            return L"Следующий трек";
        case HIT_REPEAT:
            return L"Режим повтора (выкл, плейлист, трек)";
        case HIT_VOL_MUTE:
            return L"Отключить или включить звук";
        case HIT_COVER_ART:
            return view_mode_ == ViewMode::Full ? L"Открыть текст песни" : L"Открыть большой вид с текстом";
        case HIT_TIME_MODE:
            return L"Переключить оставшееся / общее время";
        case HIT_FULL_REFRESH_PLAYLISTS:
            return L"Обновить список плейлистов";
        case HIT_UPDATE_SOLOIST:
            return L"Скачать актуальную сборку Soloist";
        default:
            break;
    }
    if (hit_id >= HIT_ROW_LIKE_BASE && hit_id < HIT_LYRIC_SEEK_BASE) return L"Добавить или убрать из Любимых";
    if (hit_id >= HIT_ROW_QUEUE_BASE && hit_id < HIT_ROW_DEVICE_BASE) return L"Добавить в очередь";
    if (hit_id >= HIT_LYRIC_SEEK_BASE) return L"Перемотать к этой строке";
    return {};
}

void MainWindow::update_tooltip_for_hover(int hit_id) {
    if (!hwnd_tooltip_) return;
    if (hit_id == last_tip_id_) return;
    last_tip_id_ = hit_id;

    tooltip_buffer_ = tooltip_text_for_hit(hit_id);
    auto& tip = tooltip_buffer_;
    if (tip.empty()) {
        SendMessageW(hwnd_tooltip_, TTM_POP, 0, 0);
        tt_info_.lpszText = const_cast<wchar_t*>(L"");
        SendMessageW(hwnd_tooltip_, TTM_UPDATETIPTEXTW, 0, reinterpret_cast<LPARAM>(&tt_info_));
        return;
    }
    tt_info_.lpszText = tip.data();
    SendMessageW(hwnd_tooltip_, TTM_UPDATETIPTEXTW, 0, reinterpret_cast<LPARAM>(&tt_info_));
}

void MainWindow::register_hotkeys() {
    if (!hwnd_) return;
    hotkey_conflicts_.clear();
    auto conflict = [&](const std::string& key) {
        if (!hotkey_conflicts_.empty()) hotkey_conflicts_ += ", ";
        hotkey_conflicts_ += key;
    };
    auto bind_spec = [&](int id, const std::string& spec) {
        UINT mods = 0, vk = 0;
        if (parse_hotkey_spec(spec, mods, vk)) {
            if (!RegisterHotKey(hwnd_, id, mods, vk)) conflict(spec);
        }
    };
    bind_spec(HK_PLAY_PAUSE, core_->cfg.hk_play_pause);
    bind_spec(HK_NEXT, core_->cfg.hk_next);
    bind_spec(HK_PREV, core_->cfg.hk_prev);
    bind_spec(HK_SEARCH, core_->cfg.hk_search);
    bind_spec(HK_TOGGLE_MODE, core_->cfg.hk_toggle_mode);
    bind_spec(HK_LIKE, core_->cfg.hk_like);

    if (core_->cfg.intercept_media_keys) {
        if (!RegisterHotKey(hwnd_, HK_MEDIA_PLAY_PAUSE, MOD_NOREPEAT, VK_MEDIA_PLAY_PAUSE)) conflict("Media PLAY_PAUSE");
        if (!RegisterHotKey(hwnd_, HK_MEDIA_NEXT, MOD_NOREPEAT, VK_MEDIA_NEXT_TRACK)) conflict("Media NEXT");
        if (!RegisterHotKey(hwnd_, HK_MEDIA_PREV, MOD_NOREPEAT, VK_MEDIA_PREV_TRACK)) conflict("Media PREV");
    }
    if (!hotkey_conflicts_.empty()) show_toast("Клавиши заняты — " + hotkey_conflicts_, 3, 5500);
}

void MainWindow::unregister_hotkeys() {
    if (!hwnd_) return;
    const int ids[] = {HK_PLAY_PAUSE, HK_NEXT, HK_PREV, HK_SEARCH, HK_TOGGLE_MODE, HK_LIKE,
                       HK_MEDIA_PLAY_PAUSE, HK_MEDIA_NEXT, HK_MEDIA_PREV};
    for (int id : ids) UnregisterHotKey(hwnd_, id);
}

void MainWindow::fit_to_desktop(int x, int y) {
    RECT desired{x, y, x + window_width(), y + window_height()};
    MONITORINFO mi{};
    mi.cbSize = sizeof(mi);
    if (!GetMonitorInfoW(MonitorFromRect(&desired, MONITOR_DEFAULTTONEAREST), &mi)) return;
    const POINT p = fit_origin({x, y}, window_width(), window_height(), mi.rcWork);
    resizing_ = true;
    SetWindowPos(hwnd_, nullptr, p.x, p.y, window_width(), window_height(), SWP_NOZORDER | SWP_NOACTIVATE);
    resizing_ = false;
}

void MainWindow::apply_window_size(bool preserve_pos) {
    if (!hwnd_) return;
    if (preserve_pos) {
        RECT rc{};
        GetWindowRect(hwnd_, &rc);
        // The drawer may grow upwards. Keep the collapsed position independent of that move.
        if (view_mode_ == ViewMode::Full) fit_to_desktop(rc.left, rc.top);
        else fit_to_desktop(mini_x_, mini_y_);
    }

    if (ed_search_) {
        if (view_mode_ == ViewMode::Full) {
            MoveWindow(ed_search_, S(256), S(12), S(304), S(20), FALSE);
            ShowWindow(ed_search_, SW_SHOW);
        } else {
            MoveWindow(ed_search_, S(20), S(224) + viz_offset(), S(292), S(20), FALSE);
            ShowWindow(ed_search_, active_tab_ == DrawerTab::Search ? SW_SHOW : SW_HIDE);
        }
    }

    if (ed_filter_) {
        bool show_filter = (view_mode_ == ViewMode::Full) &&
                           (full_section_ == FullSection::Liked ||
                            full_section_ == FullSection::Playlist ||
                            full_section_ == FullSection::Album ||
                            full_section_ == FullSection::Queue ||
                            full_section_ == FullSection::Search);
        if (show_filter) {
            int fx = (full_section_ == FullSection::Liked || full_section_ == FullSection::Queue || full_section_ == FullSection::Playlist || full_section_ == FullSection::Album) ? S(544) : S(676);
            MoveWindow(ed_filter_, fx, S(56), S(140), S(20), FALSE);
            ShowWindow(ed_filter_, SW_SHOW);
        } else {
            ShowWindow(ed_filter_, SW_HIDE);
        }
    }

    InvalidateRect(hwnd_, nullptr, FALSE);
}

void MainWindow::apply_topmost() {
    if (!hwnd_) return;
    SetWindowPos(hwnd_, core_->cfg.always_on_top ? HWND_TOPMOST : HWND_NOTOPMOST,
                 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
}

void MainWindow::update_memory() {
    if (!memory_timer_running_) return;
    sample_after_paint_ = false;
    const auto bytes = ui_private_working_set();
    const int displayed = bytes ? memory_tenths(*bytes) : -1;
    if (displayed == ui_ram_tenths_) return;
    ui_ram_tenths_ = displayed;
    const RECT header = memory_rect();
    InvalidateRect(hwnd_, &header, FALSE);
}

void MainWindow::trim_working_set() {
    if (!core_->cfg.auto_trim_ram) return;
    EmptyWorkingSet(GetCurrentProcess());
    sample_after_paint_ = memory_timer_running_;
}

void MainWindow::show_from_tray() {
    const bool was_hidden = hidden_to_tray_;
    hidden_to_tray_ = false;
    refresh_timers();
    if (was_hidden && !hotkey_conflicts_.empty()) show_toast("Клавиши заняты — " + hotkey_conflicts_,3,5500);
    if (was_hidden) PostMessageW(hwnd_, WM_APP_STATE_UPDATED, 1, 0);
    if (core_->cfg.remote_only_mode && core_->api.is_signed_in()) do_poll_remote();
    ShowWindow(hwnd_, SW_SHOW);
    SetForegroundWindow(hwnd_);
    InvalidateRect(hwnd_, nullptr, FALSE);
}

void MainWindow::hide_to_tray() {
    hidden_to_tray_ = true;
    refresh_timers();
    render_cache_.reset();
    release_thumb_cache();
    ShowWindow(hwnd_, SW_HIDE);
    trim_working_set();
}

void MainWindow::show_tray_menu() {
    POINT pt{};
    GetCursorPos(&pt);
    HMENU menu = CreatePopupMenu();
    PlayerSnapshot snap = core_->soloist.snapshot();
    AppendMenuW(menu, MF_STRING, TM_SHOW_HIDE, hidden_to_tray_ ? L"Показать SpotiLite" : L"Свернуть в трей");
    AppendMenuW(menu, MF_STRING, TM_TOGGLE_MODE, view_mode_ == ViewMode::Full ? L"Мини-плеер" : L"Большой режим");
    AppendMenuW(menu, MF_STRING | (view_mode_ == ViewMode::Compact ? MF_CHECKED : 0), TM_COMPACT, L"Компактный режим");
    AppendMenuW(menu, MF_STRING | (lyrics_overlay_.visible() ? MF_CHECKED : 0), TM_LYRICS, L"Текст поверх окон");
    append_sleep_menu(menu, sleep_);
    AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
    AppendMenuW(menu, MF_STRING, TM_PLAY_PAUSE,
                utf8_to_wide((hidden_to_tray_ && core_->cfg.remote_only_mode ? "Пуск / пауза  (" :
                             snap.playing ? "Пауза  (" : "Воспроизвести  (") +
                             (core_->cfg.hk_play_pause.empty() ? "-" : core_->cfg.hk_play_pause) + ")").c_str());
    AppendMenuW(menu, MF_STRING, TM_NEXT,
                utf8_to_wide("Следующий трек  (" + (core_->cfg.hk_next.empty() ? "-" : core_->cfg.hk_next) + ")").c_str());
    AppendMenuW(menu, MF_STRING, TM_PREV,
                utf8_to_wide("Предыдущий трек  (" + (core_->cfg.hk_prev.empty() ? "-" : core_->cfg.hk_prev) + ")").c_str());
    AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
    AppendMenuW(menu, MF_STRING | (core_->cfg.show_visualizer ? MF_CHECKED : 0), TM_VISUALIZER, L"Реактивная волна по звуку");
    AppendMenuW(menu, MF_STRING, TM_TRIM_RAM, L"Очистить кэш миниатюр");
    AppendMenuW(menu, MF_STRING, TM_SETTINGS, L"Настройки");
    AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
    AppendMenuW(menu, MF_STRING, TM_EXIT, L"Выход");

    SetForegroundWindow(hwnd_);
    TrackPopupMenu(menu, TPM_RIGHTBUTTON, pt.x, pt.y, 0, hwnd_, nullptr);
    DestroyMenu(menu);
}

void MainWindow::update_timers(bool playing) {
    const bool observe = playing && (!hidden_to_tray_ || lyrics_overlay_.visible());
    if (observe != observing_playback_) {
        observing_playback_ = observe;
        if (observe) SetTimer(hwnd_, TIMER_PROGRESS_ID, 1000, nullptr);
        else KillTimer(hwnd_, TIMER_PROGRESS_ID);
    }
    const bool animate = playing && core_->cfg.show_visualizer && !hidden_to_tray_ && view_mode_ != ViewMode::Compact;
    if (animate != viz_timer_running_) {
        if (!viz_.set_enabled(animate)) { show_toast("Визуализатор недоступен", 3); return; }
        viz_timer_running_ = animate;
        if (animate) SetTimer(hwnd_, TIMER_VIZ_ID, 40, nullptr);
        else { KillTimer(hwnd_, TIMER_VIZ_ID); viz_had_motion_ = false; }
    }
}

void MainWindow::refresh_timers() {
    const bool show_memory = !hidden_to_tray_ && view_mode_ != ViewMode::Compact;
    if (show_memory != memory_timer_running_) {
        if (show_memory) memory_timer_running_ = SetTimer(hwnd_, TIMER_MEMORY_ID, 2000, nullptr) != 0;
        else {
            KillTimer(hwnd_, TIMER_MEMORY_ID);
            memory_timer_running_ = false;
            ui_ram_tenths_ = -1;
        }
        // Include pages used to draw the first frame after startup or tray restore.
        sample_after_paint_ = memory_timer_running_;
    }
    const bool near_sleep = sleep_.deadline && GetTickCount64() + SleepTimer::prepare_ms >= sleep_.deadline;
    if (core_->cfg.remote_only_mode && core_->api.is_signed_in() && (!hidden_to_tray_ || lyrics_overlay_.visible() || near_sleep)) {
        SetTimer(hwnd_, TIMER_REMOTE_ID, 3000, nullptr);
    } else KillTimer(hwnd_, TIMER_REMOTE_ID);
    update_timers(core_->soloist.snapshot().playing);
}

void MainWindow::toggle_visualizer() {
    { std::lock_guard guard(config_mutex); core_->cfg.show_visualizer = !core_->cfg.show_visualizer; }
    save_config(core_->cfg);
    refresh_timers();
    apply_window_size(true);
    show_toast(core_->cfg.show_visualizer ? "Волна по звуку включена" : "Волна по звуку выключена", 0, 1800);
}

void MainWindow::show_toast(const std::string& msg, int kind, int duration_ms) {
    if (!hwnd_ || !core_->ui_alive.load()) return;
    if (GetCurrentThreadId() != GetWindowThreadProcessId(hwnd_, nullptr)) {
        auto* p = new ToastPayload{msg, kind, duration_ms};
        if (!PostMessageW(hwnd_, WM_APP_TOAST, 0, reinterpret_cast<LPARAM>(p))) delete p;
        return;
    }
    toast_.text = msg;
    toast_.kind = kind;
    toast_.until_tick = GetTickCount64() + static_cast<uint64_t>(std::max(1000, duration_ms));
    SetTimer(hwnd_, TIMER_TOAST_ID, static_cast<UINT>(std::max(1000, duration_ms) + 80), nullptr);
    InvalidateRect(hwnd_, nullptr, FALSE);
}

void MainWindow::toggle_compact() {
    const bool compact = view_mode_ != ViewMode::Compact;
    if (view_mode_ == ViewMode::Full) toggle_view_mode();
    active_tab_ = DrawerTab::None;
    view_mode_ = compact ? ViewMode::Compact : ViewMode::Mini;
    { std::lock_guard guard(config_mutex); core_->cfg.compact_mode = compact; }
    core_->release_drawer_memory();
    render_cache_.reset();
    hitboxes_.clear();
    focused_btn_id_ = hover_btn_id_ = 0;
    keyboard_focus_visible_ = false;
    SetFocus(hwnd_);
    apply_window_size();
    refresh_timers();
    save_config(core_->cfg);
}

void MainWindow::toggle_view_mode(bool open_lyrics) {
    hover_row_ = hover_sidebar_row_ = -1;
    hover_btn_id_ = focused_btn_id_ = 0;
    keyboard_focus_visible_ = false;
    list_scroll_ = sidebar_scroll_ = 0;
    render_cache_.reset();
    hitboxes_.clear();
    if (view_mode_ != ViewMode::Full) {
        core_->invalidate_drawer();
        const int old_width = window_width();
        const int old_height = view_mode_ == ViewMode::Compact ? S(64) : S(212);
        view_mode_ = ViewMode::Full;
        fit_to_desktop(mini_x_ - (window_width()-old_width)/2, mini_y_ - (window_height()-old_height)/2);
        do_full_load_playlists();
        if (open_lyrics) {
            full_section_ = FullSection::Lyrics;
            do_full_load_lyrics();
        } else if (active_tab_ == DrawerTab::Queue) {
            full_section_ = FullSection::Queue;
            do_load_queue();
        } else if (active_tab_ == DrawerTab::Devices) {
            full_section_ = FullSection::Devices;
            do_load_devices();
        } else if (active_tab_ == DrawerTab::Search && !last_search_query_.empty()) {
            full_section_ = FullSection::Search;
            do_search(last_search_query_);
        } else if (core_->cfg.remember_playlist && !core_->cfg.last_playlist_uri.empty() && core_->api.is_signed_in()) {
            do_full_open_playlist(core_->cfg.last_playlist_uri, core_->cfg.last_playlist_title);
        } else {
            full_section_ = FullSection::Liked;
            do_full_load_liked(false);
        }
        active_tab_ = DrawerTab::None;
        apply_window_size(false);
    } else {
        view_mode_ = core_->cfg.compact_mode ? ViewMode::Compact : ViewMode::Mini;
        active_tab_ = DrawerTab::None;
        can_go_back_to_search_ = false;
        if (ed_filter_) SetWindowTextW(ed_filter_, L"");
        core_->release_full_mode_memory();
        release_thumb_cache();
        apply_window_size();
        trim_working_set();
    }
    refresh_timers();
}

LRESULT MainWindow::handle_msg(UINT msg, WPARAM wParam, LPARAM lParam) {
    switch (msg) {
        case WM_CREATE: {
            br_edit_ = CreateSolidBrush(RGB(27, 30, 36));
            font_edit_ = CreateFontW(S(14), 0, 0, 0, FW_NORMAL, FALSE, FALSE, FALSE, DEFAULT_CHARSET,
                                     OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY, DEFAULT_PITCH, L"Segoe UI");
            ed_search_ = CreateWindowExW(
                0, L"EDIT", L"",
                WS_CHILD | WS_TABSTOP | ES_AUTOHSCROLL,
                S(20), S(224), S(292), S(20),
                hwnd_, reinterpret_cast<HMENU>(static_cast<intptr_t>(IDC_SEARCH_EDIT)), hinst_, nullptr);
            SendMessageW(ed_search_, WM_SETFONT, reinterpret_cast<WPARAM>(font_edit_), TRUE);
            SendMessageW(ed_search_, EM_SETCUEBANNER, TRUE, reinterpret_cast<LPARAM>(L"Найти трек, альбом или плейлист"));

            ed_filter_ = CreateWindowExW(
                0, L"EDIT", L"",
                WS_CHILD | WS_TABSTOP | ES_AUTOHSCROLL,
                S(544), S(56), S(140), S(20),
                hwnd_, reinterpret_cast<HMENU>(static_cast<intptr_t>(IDC_FILTER_EDIT)), hinst_, nullptr);
            SendMessageW(ed_filter_, WM_SETFONT, reinterpret_cast<WPARAM>(font_edit_), TRUE);
            SendMessageW(ed_filter_, EM_SETCUEBANNER, TRUE, reinterpret_cast<LPARAM>(L"Фильтр списка"));
            return 0;
        }

        case WM_CTLCOLOREDIT: {
            HDC hdc = reinterpret_cast<HDC>(wParam);
            SetTextColor(hdc, RGB(239, 242, 246));
            SetBkColor(hdc, RGB(27, 30, 36));
            return reinterpret_cast<LRESULT>(br_edit_);
        }

        case WM_NCHITTEST: {
            POINT pt{static_cast<short>(LOWORD(lParam)), static_cast<short>(HIWORD(lParam))};
            ScreenToClient(hwnd_, &pt);
            for (const auto& button : hitboxes_) {
                if (PtInRect(&button.rc, pt)) return HTCLIENT;
            }
            if (view_mode_ == ViewMode::Compact) {
                if (pt.x >= S(56) && pt.x < S(182) && pt.y < S(48)) return HTCAPTION;
            } else if (pt.y >= 0 && ((view_mode_ == ViewMode::Full && pt.y < S(44) && pt.x < S(240)) ||
                       (view_mode_ == ViewMode::Mini && pt.y < S(32) && pt.x < S(232)))) return HTCAPTION;
            return HTCLIENT;
        }

        case WM_ERASEBKGND:
            return 1;

        case WM_PAINT: {
            PAINTSTRUCT ps{};
            HDC hdc = BeginPaint(hwnd_, &ps);
            on_paint(hdc, &ps.rcPaint);
            EndPaint(hwnd_, &ps);
            if (sample_after_paint_) update_memory();
            return 0;
        }

        case WM_CONTEXTMENU: {
            if (reinterpret_cast<HWND>(wParam) != hwnd_) break;
            POINT pt{static_cast<short>(LOWORD(lParam)), static_cast<short>(HIWORD(lParam))};
            if (pt.x == -1 && pt.y == -1) GetCursorPos(&pt);
            show_context_menu(pt);
            return 0;
        }
        case WM_NCRBUTTONUP:
            show_context_menu({static_cast<short>(LOWORD(lParam)), static_cast<short>(HIWORD(lParam))});
            return 0;
        case WM_LBUTTONDOWN:
            keyboard_focus_visible_ = false;
            on_lbutton_down(static_cast<short>(LOWORD(lParam)), static_cast<short>(HIWORD(lParam)));
            return 0;

        case WM_LBUTTONUP:
            on_lbutton_up(static_cast<short>(LOWORD(lParam)), static_cast<short>(HIWORD(lParam)));
            return 0;

        case WM_MOUSEMOVE:
            on_mouse_move(static_cast<short>(LOWORD(lParam)), static_cast<short>(HIWORD(lParam)));
            return 0;

        case WM_MOUSEWHEEL: {
            POINT pt{static_cast<short>(LOWORD(lParam)), static_cast<short>(HIWORD(lParam))};
            ScreenToClient(hwnd_, &pt);
            on_mouse_wheel(pt.x, pt.y, GET_WHEEL_DELTA_WPARAM(wParam));
            return 0;
        }

        case WM_TIMER: {
            if (wParam == TIMER_PROGRESS_ID) {
                PlayerSnapshot snap = core_->soloist.snapshot();
                if (!hidden_to_tray_ && snap.playing) {
                    RECT progress = progress_rect();
                    InvalidateRect(hwnd_, IsRectEmpty(&progress) ? nullptr : &progress, FALSE);
                }
                if (lyrics_overlay_.visible()) update_overlay(snap);
            } else if (wParam == TIMER_MEMORY_ID) {
                update_memory();
            } else if (wParam == TIMER_REMOTE_ID) {
                if (core_->cfg.remote_only_mode && core_->api.is_signed_in()) do_poll_remote();
            } else if (wParam == TIMER_SLEEP_ID) {
                tick_sleep_timer();
            } else if (wParam == TIMER_WAVE_REFRESH_ID) {
                KillTimer(hwnd_, TIMER_WAVE_REFRESH_ID);
                if ((view_mode_ == ViewMode::Full && (full_section_ == FullSection::Queue ||
                    (full_section_ == FullSection::Recommendations && rec_sub_ == RecSub::Wave))) ||
                    (view_mode_ == ViewMode::Mini && active_tab_ == DrawerTab::Queue)) do_load_queue();
            } else if (wParam == TIMER_TOAST_ID) {
                KillTimer(hwnd_, TIMER_TOAST_ID);
                if (!toast_.text.empty() && GetTickCount64() >= toast_.until_tick) {
                    toast_.text.clear();
                    InvalidateRect(hwnd_, nullptr, FALSE);
                }
            } else if (wParam == TIMER_VIZ_ID) {
                if (!hidden_to_tray_ && core_->cfg.show_visualizer) {
                    std::array<float, kVizBands> bands{};
                    bool sig = viz_.read_bands(bands);
                    if (sig || viz_had_motion_) {
                        viz_had_motion_ = sig;
                        RECT strip = visualizer_rect();
                        if (!IsRectEmpty(&strip)) InvalidateRect(hwnd_, &strip, FALSE);
                    }
                }
            }
            return 0;
        }

        case WM_APP_STATE_UPDATED: {
            PlayerSnapshot snap = core_->soloist.snapshot();
            update_timers(snap.playing);
            if (lyrics_overlay_.visible()) update_overlay(snap);
            if (snap.cover_url != requested_cover_) {
                ++core_->cover_req_gen;
                requested_cover_ = snap.cover_url;
                cover_retry_tick_ = 0;
                if (snap.cover_url != cover_loaded_url_) {
                    cover_loaded_url_.clear();
                    cover_bmp_.reset();
                    pal::set_theme(core_->cfg.theme, nullptr);
                }
            }
            if (!hidden_to_tray_ && !snap.cover_url.empty() && snap.cover_url != cover_loaded_url_ && GetTickCount64() >= cover_retry_tick_)
                start_cover_fetch(snap.cover_url);
            if (snap.track_uri != enriching_uri_) enriching_uri_.clear();
            if ((!hidden_to_tray_ || lyrics_overlay_.visible()) && (wParam != 0 || snap.is_liked == -1) &&
                !snap.track_uri.empty() && core_->api.is_signed_in()) {
                bool need_meta = snap.artist_name.empty() || snap.cover_url.empty();
                if ((wParam != 0 || need_meta) && enriching_uri_ != snap.track_uri) {
                    start_track_enrichment(snap.track_uri, need_meta);
                }
            }

            if (!hidden_to_tray_ && view_mode_ == ViewMode::Full && full_section_ == FullSection::Lyrics) {
                bool changed;
                { std::lock_guard lock(core_->list_mtx); changed = snap.track_uri != core_->full_lyrics.track_uri; }
                if (changed) do_full_load_lyrics();
            }

            if (tray_added_ && !snap.track_name.empty()) {
                std::wstring tip = utf8_to_wide(snap.track_name + (snap.artist_name.empty() ? "" : (" - " + snap.artist_name)));
                if (tip.size() >= 127) tip.resize(126);
                if (tip != nid_.szTip) {
                    wcsncpy_s(nid_.szTip, tip.c_str(), _TRUNCATE);
                    Shell_NotifyIconW(NIM_MODIFY, &nid_);
                }
            }

            if (!hidden_to_tray_) InvalidateRect(hwnd_, nullptr, FALSE);
            return 0;
        }

        case WM_APP_COVER_READY: {
            std::vector<uint8_t> bytes;
            std::string url;
            {
                std::lock_guard<std::mutex> lk(core_->pending_cover_mtx);
                bytes = std::move(core_->pending_cover_bytes);
                url = core_->pending_cover_url;
            }
            if (url != requested_cover_ || url != core_->soloist.snapshot().cover_url) return 0;
            if (hidden_to_tray_) { cover_retry_tick_ = 0; return 0; }
            cover_retry_tick_ = GetTickCount64() + 30000;
            if (!bytes.empty()) {
                auto bmp = decode_and_shrink_cover(bytes, S(72));
                if (bmp) {
                    cover_bmp_ = std::move(bmp);
                    cover_loaded_url_ = url;
                    pal::set_theme(core_->cfg.theme, cover_bmp_.get());
                    if (!hidden_to_tray_) InvalidateRect(hwnd_, nullptr, FALSE);
                }
            }
            return 0;
        }

        case WM_APP_THUMB_READY: {
            std::vector<PendingThumb> batch;
            {
                std::lock_guard<std::mutex> lk(pending_thumbs_mtx_);
                batch.swap(pending_thumbs_);
            }
            if (view_mode_ == ViewMode::Full) {
                uint64_t gen = thumb_generation_.load();
                bool added = false;
                for (auto& pt : batch) {
                    if (pt.gen != gen) continue;
                    std::erase(thumb_requested_urls_, pt.url);
                    bool exists = false;
                    for (const auto& rt : row_thumbs_) {
                        if (rt.url == pt.url) { exists = true; break; }
                    }
                    if (exists) continue;
                    auto bmp = decode_and_shrink_cover(pt.bytes, S(32));
                    if (!bmp) {
                        if (failed_thumbs_.size() >= 24) failed_thumbs_.erase(failed_thumbs_.begin());
                        failed_thumbs_.emplace_back(pt.url, GetTickCount64() + 20000);
                        continue;
                    }
                    if (row_thumbs_.size() >= 24) {
                        auto oldest = std::min_element(row_thumbs_.begin(), row_thumbs_.end(),
                                                       [](const RowThumb& a, const RowThumb& b) { return a.last_used < b.last_used; });
                        if (oldest != row_thumbs_.end()) row_thumbs_.erase(oldest);
                    }
                    row_thumbs_.push_back(RowThumb{pt.url, std::move(bmp), ++thumb_use_seq_});
                    added = true;
                }
                if (added && !hidden_to_tray_) InvalidateRect(hwnd_, nullptr, FALSE);
            }
            return 0;
        }

        case WM_APP_OVERLAY_UPDATED:
            refresh_timers();
            if (lyrics_overlay_.visible()) update_overlay(core_->soloist.snapshot());
            return 0;
        case WM_APP_SHOW_PLAYER:
            show_from_tray();
            return 0;
        case WM_APP_REFRESH_QUEUE:
            SetTimer(hwnd_, TIMER_WAVE_REFRESH_ID, 700, nullptr);
            return 0;
        case WM_APP_DEVICES_UPDATED:
            if ((view_mode_ == ViewMode::Full && full_section_ == FullSection::Devices) || (view_mode_ == ViewMode::Mini && active_tab_ == DrawerTab::Devices)) do_load_devices();
            return 0;
        case WM_APP_LIST_READY: {
            apply_window_size(false);
            return 0;
        }

        case WM_APP_TOAST: {
            auto* p = reinterpret_cast<ToastPayload*>(lParam);
            if (p) {
                show_toast(p->text, p->kind, p->ms);
                delete p;
            }
            return 0;
        }

        case WM_APP_SOLOIST_DONE: {
            auto* p = reinterpret_cast<SoloistUpdatePayload*>(lParam);
            updating_soloist_.store(false);
            if (p) {
                if (p->ok) {
                    show_toast("Soloist обновлён и перезапущен", 1, 3200);
                } else {
                    show_toast(p->err.empty() ? "Ошибка обновления Soloist" : p->err, 2, 4200);
                }
                delete p;
            }
            InvalidateRect(hwnd_, nullptr, FALSE);
            return 0;
        }

        case WM_APP_TRAY_MSG: {
            if (lParam == WM_LBUTTONUP) {
                if (hidden_to_tray_ || !IsWindowVisible(hwnd_)) show_from_tray();
                else hide_to_tray();
            } else if (lParam == WM_RBUTTONUP) {
                show_tray_menu();
            }
            return 0;
        }

        case WM_HOTKEY: {
            if (wParam == HK_PLAY_PAUSE || wParam == HK_MEDIA_PLAY_PAUSE) do_toggle_play();
            else if (wParam == HK_NEXT || wParam == HK_MEDIA_NEXT) do_next();
            else if (wParam == HK_PREV || wParam == HK_MEDIA_PREV) do_prev();
            else if (wParam == HK_LIKE) do_toggle_like();
            else if (wParam == HK_TOGGLE_MODE) {
                show_from_tray();
                toggle_view_mode();
            } else if (wParam == HK_SEARCH) {
                show_from_tray();
                if (view_mode_ == ViewMode::Compact) toggle_compact();
                if (view_mode_ == ViewMode::Mini && active_tab_ != DrawerTab::Search) {
                    toggle_tab(DrawerTab::Search);
                }
                if (ed_search_) SetFocus(ed_search_);
            }
            return 0;
        }

        case WM_APPCOMMAND: {
            int cmd = GET_APPCOMMAND_LPARAM(lParam);
            if (cmd == APPCOMMAND_MEDIA_PLAY_PAUSE) { do_toggle_play(); return TRUE; }
            if (cmd == APPCOMMAND_MEDIA_NEXTTRACK) { do_next(); return TRUE; }
            if (cmd == APPCOMMAND_MEDIA_PREVIOUSTRACK) { do_prev(); return TRUE; }
            break;
        }

        case WM_COMMAND: {
            int id = LOWORD(wParam);
            int code = HIWORD(wParam);
            if (id == IDC_FILTER_EDIT && code == EN_CHANGE) {
                on_filter_changed();
                return 0;
            }
            if (id == TM_SHOW_HIDE) {
                if (hidden_to_tray_) show_from_tray();
                else hide_to_tray();
            } else if (id == TM_TOGGLE_MODE) {
                show_from_tray();
                toggle_view_mode();
            } else if (id == TM_COMPACT) {
                show_from_tray(); toggle_compact();
            } else if (id == TM_LYRICS) toggle_lyrics_overlay();
            else if (id >= TM_SLEEP_OFF && id <= TM_SLEEP_60) set_sleep_timer((id - TM_SLEEP_OFF) * 15);
            else if (id == TM_PLAY_PAUSE) do_toggle_play();
            else if (id == TM_NEXT) do_next();
            else if (id == TM_PREV) do_prev();
            else if (id == TM_TRIM_RAM) {
                render_cache_.reset();
                release_thumb_cache();
                EmptyWorkingSet(GetCurrentProcess());
                sample_after_paint_ = memory_timer_running_;
                show_toast("Кэш миниатюр очищен", 1, 2000);
            } else if (id == TM_VISUALIZER) {
                toggle_visualizer();
            } else if (id == TM_SETTINGS) {
                show_from_tray();
                on_command_hit(HIT_SETTINGS, {}, {});
            } else if (id == TM_EXIT) {
                DestroyWindow(hwnd_);
            }
            return 0;
        }

        case WM_DISPLAYCHANGE:
            apply_window_size();
            return 0;
        case WM_MOVE: {
            RECT rc{};
            if (GetWindowRect(hwnd_, &rc) && !IsIconic(hwnd_) && IsWindowVisible(hwnd_)) {
                if (!resizing_ && view_mode_ != ViewMode::Full) {
                    std::lock_guard guard(config_mutex);
                    mini_x_ = rc.left;
                    mini_y_ = rc.top;
                    core_->cfg.window_x = rc.left;
                    core_->cfg.window_y = rc.top;
                }
            }
            return 0;
        }

        case WM_CLOSE:
            if (core_->cfg.minimize_to_tray) {
                hide_to_tray();
                return 0;
            }
            DestroyWindow(hwnd_);
            return 0;

        case WM_DESTROY:
            core_->ui_alive.store(false);
            core_->shutting_down.store(true);
            KillTimer(hwnd_, TIMER_PROGRESS_ID);
            KillTimer(hwnd_, TIMER_MEMORY_ID);
            KillTimer(hwnd_, TIMER_REMOTE_ID);
            KillTimer(hwnd_, TIMER_TOAST_ID);
            KillTimer(hwnd_, TIMER_VIZ_ID);
            KillTimer(hwnd_, TIMER_SLEEP_ID);
            KillTimer(hwnd_, TIMER_WAVE_REFRESH_ID);
            if (settings_dlg_) settings_dlg_->cancel_pending();
            lyrics_overlay_.close();
            queue_editor_.close();
            viz_.set_enabled(false);
            core_->soloist.set_notify_callback({});
            stop_http_requests();
            core_->jobs.shutdown();
            // Discard outstanding heap-owned messages after the last producer has stopped.
            {
                MSG msg{};
                while (PeekMessageW(&msg, hwnd_, WM_APP_TOAST, WM_APP_TOAST, PM_REMOVE)) delete reinterpret_cast<ToastPayload*>(msg.lParam);
                while (PeekMessageW(&msg, hwnd_, WM_APP_SOLOIST_DONE, WM_APP_SOLOIST_DONE, PM_REMOVE)) delete reinterpret_cast<SoloistUpdatePayload*>(msg.lParam);
            }
            save_config(core_->cfg);
            core_->soloist.stop();
            remove_tray();
            PostQuitMessage(0);
            return 0;
    }
    return DefWindowProcW(hwnd_, msg, wParam, lParam);
}

void MainWindow::on_lbutton_down(int x, int y) {
    POINT pt{x, y};
    for (auto it = hitboxes_.rbegin(); it != hitboxes_.rend(); ++it) {
        if (PtInRect(&it->rc, pt)) {
            if (it->id == HIT_SEEK_BAR) {
                PlayerSnapshot snap = core_->soloist.snapshot();
                if (snap.duration_ms > 0) {
                    dragging_seek_ = true;
                    SetCapture(hwnd_);
                    float frac = static_cast<float>(x - it->rc.left) / static_cast<float>(std::max<LONG>(1, it->rc.right - it->rc.left));
                    frac = std::clamp(frac, 0.0f, 1.0f);
                    drag_seek_ms_ = static_cast<int64_t>(frac * static_cast<float>(snap.duration_ms));
                    InvalidateRect(hwnd_, nullptr, FALSE);
                }
                return;
            }
            if (it->id == HIT_VOL_BAR) {
                dragging_vol_ = true;
                SetCapture(hwnd_);
                float frac = static_cast<float>(x - it->rc.left) / static_cast<float>(std::max<LONG>(1, it->rc.right - it->rc.left));
                drag_vol_ = static_cast<int>(std::round(std::clamp(frac, 0.0f, 1.0f) * 100.0f));
                do_volume(drag_vol_);
                last_vol_send_tick_ = GetTickCount64();
                InvalidateRect(hwnd_, nullptr, FALSE);
                return;
            }
            if (it->id == HIT_SCROLL_MAIN && list_max_scroll_ > 0) {
                dragging_main_scroll_ = true;
                SetCapture(hwnd_);
                int track_h = std::max<LONG>(1, it->rc.bottom - it->rc.top);
                float frac = static_cast<float>(y - it->rc.top) / static_cast<float>(track_h);
                list_scroll_ = std::clamp(static_cast<int>(frac * static_cast<float>(list_max_scroll_)), 0, list_max_scroll_);
                scroll_drag_anchor_y_ = y;
                scroll_drag_start_ = list_scroll_;
                InvalidateRect(hwnd_, nullptr, FALSE);
                return;
            }
            if (it->id == HIT_SCROLL_SIDEBAR && sb_max_scroll_ > 0) {
                dragging_sb_scroll_ = true;
                SetCapture(hwnd_);
                int track_h = std::max<LONG>(1, it->rc.bottom - it->rc.top);
                float frac = static_cast<float>(y - it->rc.top) / static_cast<float>(track_h);
                sidebar_scroll_ = std::clamp(static_cast<int>(frac * static_cast<float>(sb_max_scroll_)), 0, sb_max_scroll_);
                scroll_drag_anchor_y_ = y;
                scroll_drag_start_ = sidebar_scroll_;
                InvalidateRect(hwnd_, nullptr, FALSE);
                return;
            }
            on_command_hit(it->id, it->payload, it->aux);
            return;
        }
    }
}

void MainWindow::on_lbutton_up(int x, int y) {
    if (dragging_seek_) {
        dragging_seek_ = false;
        ReleaseCapture();
        for (const auto& hb : hitboxes_) {
            if (hb.id == HIT_SEEK_BAR) {
                PlayerSnapshot snap = core_->soloist.snapshot();
                float frac = static_cast<float>(x - hb.rc.left) / static_cast<float>(std::max<LONG>(1, hb.rc.right - hb.rc.left));
                frac = std::clamp(frac, 0.0f, 1.0f);
                drag_seek_ms_ = static_cast<int64_t>(frac * static_cast<float>(snap.duration_ms));
                do_seek(drag_seek_ms_);
                break;
            }
        }
        InvalidateRect(hwnd_, nullptr, FALSE);
    }
    if (dragging_vol_) {
        dragging_vol_ = false;
        ReleaseCapture();
        for (const auto& hb : hitboxes_) {
            if (hb.id == HIT_VOL_BAR) {
                float frac = static_cast<float>(x - hb.rc.left) / static_cast<float>(std::max<LONG>(1, hb.rc.right - hb.rc.left));
                drag_vol_ = static_cast<int>(std::round(std::clamp(frac, 0.0f, 1.0f) * 100.0f));
                do_volume(drag_vol_);
                break;
            }
        }
        InvalidateRect(hwnd_, nullptr, FALSE);
    }
    if (dragging_main_scroll_ || dragging_sb_scroll_) {
        dragging_main_scroll_ = false;
        dragging_sb_scroll_ = false;
        ReleaseCapture();
        InvalidateRect(hwnd_, nullptr, FALSE);
    }
    (void)y;
}

void MainWindow::on_mouse_move(int x, int y) {
    if (dragging_seek_) {
        for (const auto& hb : hitboxes_) {
            if (hb.id == HIT_SEEK_BAR) {
                PlayerSnapshot snap = core_->soloist.snapshot();
                float frac = static_cast<float>(x - hb.rc.left) / static_cast<float>(std::max<LONG>(1, hb.rc.right - hb.rc.left));
                frac = std::clamp(frac, 0.0f, 1.0f);
                drag_seek_ms_ = static_cast<int64_t>(frac * static_cast<float>(snap.duration_ms));
                InvalidateRect(hwnd_, nullptr, FALSE);
                return;
            }
        }
    }
    if (dragging_vol_) {
        for (const auto& hb : hitboxes_) {
            if (hb.id == HIT_VOL_BAR) {
                float frac = static_cast<float>(x - hb.rc.left) / static_cast<float>(std::max<LONG>(1, hb.rc.right - hb.rc.left));
                drag_vol_ = static_cast<int>(std::round(std::clamp(frac, 0.0f, 1.0f) * 100.0f));
                uint64_t now = GetTickCount64();
                if (now - last_vol_send_tick_ > 80) {
                    last_vol_send_tick_ = now;
                    do_volume(drag_vol_);
                }
                InvalidateRect(hwnd_, nullptr, FALSE);
                return;
            }
        }
    }
    if (dragging_main_scroll_ && list_max_scroll_ > 0) {
        int track_h = std::max<LONG>(1, rc_main_scroll_.bottom - rc_main_scroll_.top);
        float frac = static_cast<float>(y - rc_main_scroll_.top) / static_cast<float>(track_h);
        list_scroll_ = std::clamp(static_cast<int>(frac * static_cast<float>(list_max_scroll_)), 0, list_max_scroll_);
        InvalidateRect(hwnd_, nullptr, FALSE);
        return;
    }
    if (dragging_sb_scroll_ && sb_max_scroll_ > 0) {
        int track_h = std::max<LONG>(1, rc_sb_scroll_.bottom - rc_sb_scroll_.top);
        float frac = static_cast<float>(y - rc_sb_scroll_.top) / static_cast<float>(track_h);
        sidebar_scroll_ = std::clamp(static_cast<int>(frac * static_cast<float>(sb_max_scroll_)), 0, sb_max_scroll_);
        InvalidateRect(hwnd_, nullptr, FALSE);
        return;
    }

    int new_hover_id = 0;
    int new_hover_row = -1;
    int new_hover_sb = -1;
    POINT pt{x, y};
    for (auto it = hitboxes_.rbegin(); it != hitboxes_.rend(); ++it) {
        if (PtInRect(&it->rc, pt)) {
            if (it->id >= HIT_LYRIC_SEEK_BASE) {
                new_hover_row = it->id - HIT_LYRIC_SEEK_BASE;
                new_hover_id = it->id;
            } else if (it->id >= HIT_ROW_LIKE_BASE && it->id < HIT_LYRIC_SEEK_BASE) {
                new_hover_row = it->id - HIT_ROW_LIKE_BASE;
                new_hover_id = it->id;
            } else if (it->id >= HIT_ROW_OPEN_BASE && it->id < HIT_ROW_LIKE_BASE) {
                new_hover_row = it->id - HIT_ROW_OPEN_BASE;
            } else if (it->id >= HIT_SIDEBAR_PL_BASE && it->id < HIT_ROW_OPEN_BASE) {
                new_hover_sb = it->id - HIT_SIDEBAR_PL_BASE;
            } else if (it->id >= HIT_ROW_DEVICE_BASE && it->id < HIT_SIDEBAR_PL_BASE) {
                new_hover_row = it->id - HIT_ROW_DEVICE_BASE;
            } else if (it->id >= HIT_ROW_QUEUE_BASE && it->id < HIT_ROW_DEVICE_BASE) {
                new_hover_row = it->id - HIT_ROW_QUEUE_BASE;
                new_hover_id = it->id;
            } else if (it->id >= HIT_ROW_PLAY_BASE && it->id < HIT_ROW_QUEUE_BASE) {
                new_hover_row = it->id - HIT_ROW_PLAY_BASE;
            } else {
                new_hover_id = it->id;
            }
            break;
        }
    }
    update_tooltip_for_hover(new_hover_id);
    if (new_hover_id != hover_btn_id_ || new_hover_row != hover_row_ || new_hover_sb != hover_sidebar_row_) {
        hover_btn_id_ = new_hover_id;
        hover_row_ = new_hover_row;
        hover_sidebar_row_ = new_hover_sb;
        InvalidateRect(hwnd_, nullptr, FALSE);
    }
}

void MainWindow::on_mouse_wheel(int x, int y, int delta) {
    if (view_mode_ == ViewMode::Full) {
        int content_bottom = S(536) - viz_offset();
        if (x < S(236) && y >= S(284) && y < content_bottom) {
            sidebar_scroll_ = std::clamp(sidebar_scroll_ + (delta > 0 ? -S(32) : S(32)), 0, sb_max_scroll_);
            InvalidateRect(hwnd_, nullptr, FALSE);
            return;
        }
        int list_top = (full_section_ == FullSection::Recommendations) ? S(124) : (full_section_ == FullSection::Lyrics ? S(112) : S(92));
        if (x >= S(236) && y >= list_top && y < content_bottom) {
            list_scroll_ = std::clamp(list_scroll_ + (delta > 0 ? -S(44) : S(44)), 0, list_max_scroll_);
            InvalidateRect(hwnd_, nullptr, FALSE);
            return;
        }
    } else if (active_tab_ != DrawerTab::None && y >= S(252) + viz_offset()) {
        list_scroll_ = std::clamp(list_scroll_ + (delta > 0 ? -S(40) : S(40)), 0, list_max_scroll_);
        InvalidateRect(hwnd_, nullptr, FALSE);
        return;
    }

    PlayerSnapshot snap = core_->soloist.snapshot();
    int nv = std::clamp(snap.volume + (delta > 0 ? 5 : -5), 0, 100);
    do_volume(nv);
}

void MainWindow::on_command_hit(int id, const std::string& payload, const std::string& aux) {
    if ((id >= HIT_FULL_NAV_SEARCH && id <= HIT_FULL_NAV_LYRICS) || id == HIT_FULL_BACK_SEARCH) {
        core_->invalidate_main();
        if (ed_filter_) SetWindowTextW(ed_filter_, L"");
    }
    if (id == HIT_COMPACT) toggle_compact();
    else if (id == HIT_HISTORY) show_history();
    else if (id == HIT_MORE_PLAYLISTS) do_full_load_playlists(true);
    else if (id == HIT_EDIT_QUEUE) show_queue_editor();
    else if (id == HIT_TOGGLE_MODE) {
        if (view_mode_ == ViewMode::Compact) toggle_compact();
        else toggle_view_mode();
    } else if (id == HIT_VISUALIZER) {
        toggle_visualizer();
    } else if (id == HIT_PIN) {
        { std::lock_guard lock(config_mutex); core_->cfg.always_on_top = !core_->cfg.always_on_top; }
        save_config(core_->cfg);
        apply_topmost();
        show_toast(core_->cfg.always_on_top ? "Окно закреплено сверху" : "Закрепление снято", 0, 1800);
        InvalidateRect(hwnd_, nullptr, FALSE);
    } else if (id == HIT_TIME_MODE) {
        { std::lock_guard lock(config_mutex); core_->cfg.show_remaining_time = !core_->cfg.show_remaining_time; }
        save_config(core_->cfg);
        InvalidateRect(hwnd_, nullptr, FALSE);
    } else if (id == HIT_COVER_ART) {
        if (view_mode_ != ViewMode::Full) { toggle_view_mode(true); return; }
        full_section_ = FullSection::Lyrics;
        list_scroll_ = 0;
        apply_window_size(false);
        do_full_load_lyrics();
    } else if (id == HIT_SETTINGS || id == HIT_OPEN_SETUP_HINT) {
        if (!settings_dlg_) {
            auto core = core_;
            HWND hwnd = hwnd_;
            settings_dlg_ = std::make_unique<SettingsDialog>(core_, [this, core, hwnd](const AppConfig&, bool restart_soloist) {
                if (!core->ui_alive.load() || !IsWindow(hwnd)) return;
                pal::set_theme(core->cfg.theme, cover_bmp_.get());
                apply_topmost();
                refresh_timers();
                apply_window_size(true);
                unregister_hotkeys();
                register_hotkeys();
                if (restart_soloist) {
                    AppConfig copy;
                    { std::lock_guard guard(config_mutex); copy = core->cfg; }
                    ++core->remote_state_generation;
                    core->soloist.restart(copy);
                    PostMessageW(hwnd, WM_APP_STATE_UPDATED, 1, 0);
                }
                if (core->cfg.remote_only_mode && core->api.is_signed_in()) {
                    do_poll_remote();
                }
                if (hotkey_conflicts_.empty()) show_toast("Настройки сохранены", 1, 2200);
                InvalidateRect(hwnd, nullptr, FALSE);
            });
        }
        settings_dlg_->show(hwnd_);
    } else if (id == HIT_MINIMIZE) {
        hide_to_tray();
    } else if (id == HIT_CLOSE) {
        if (core_->cfg.minimize_to_tray) hide_to_tray();
        else DestroyWindow(hwnd_);
    } else if (id == HIT_LIKE) {
        do_toggle_like();
    } else if (id == HIT_SHUFFLE) {
        do_shuffle();
    } else if (id == HIT_PREV) {
        do_prev();
    } else if (id == HIT_PLAY_PAUSE) {
        do_toggle_play();
    } else if (id == HIT_NEXT) {
        do_next();
    } else if (id == HIT_REPEAT) {
        do_repeat();
    } else if (id == HIT_VOL_MUTE) {
        PlayerSnapshot snap = core_->soloist.snapshot();
        do_volume(snap.volume > 0 ? 0 : 50);
    } else if (id == HIT_TAB_SEARCH) {
        toggle_tab(DrawerTab::Search);
    } else if (id == HIT_TAB_QUEUE) {
        toggle_tab(DrawerTab::Queue);
    } else if (id == HIT_TAB_LIBRARY) {
        toggle_tab(DrawerTab::Library);
    } else if (id == HIT_TAB_DEVICES) {
        toggle_tab(DrawerTab::Devices);
    } else if (id == HIT_SEARCH_GO) {
        trigger_search_from_enter();
    } else if (id == HIT_LIB_SAVED) {
        lib_sub_ = LibrarySub::SavedTracks;
        list_scroll_ = 0;
        do_load_library(lib_sub_);
    } else if (id == HIT_LIB_PLAYLISTS) {
        lib_sub_ = LibrarySub::Playlists;
        list_scroll_ = 0;
        do_load_library(lib_sub_);
    } else if (id == HIT_PLAY_ALL_LIKED) {
        do_play_all_liked();
    } else if (id == HIT_REFRESH_LIST) {
        if (active_tab_ == DrawerTab::Queue) do_load_queue();
        else if (active_tab_ == DrawerTab::Library) do_load_library(lib_sub_);
        else if (active_tab_ == DrawerTab::Devices) do_load_devices();
    } else if (id == HIT_ACTIVATE_PC) {
        do_activate_this_pc();
    } else if (id == HIT_RESTART_SOLOIST) {
        if (core_->soloist_update_active.load()) return;
        AppConfig copy;
        { std::lock_guard guard(config_mutex); copy = core_->cfg; }
        ++core_->remote_state_generation;
        core_->soloist.restart(copy);
        show_toast("Перезапуск Soloist...", 0, 2200);
    } else if (id == HIT_UPDATE_SOLOIST) {
        do_update_soloist_inline();
    } else if (id == HIT_FULL_NAV_SEARCH) {
        full_section_ = FullSection::Search;
        can_go_back_to_search_ = false;
        list_scroll_ = 0;
        {
            std::lock_guard<std::mutex> lk(core_->list_mtx);
            core_->full_header_title = last_search_query_.empty() ? "Поиск треков, альбомов и плейлистов" : ("Поиск: " + last_search_query_);
            core_->full_context_uri.clear();
            core_->full_has_more = false;
        }
        apply_window_size(false);
        if (ed_search_) SetFocus(ed_search_);
    } else if (id == HIT_FULL_NAV_REC) {
        full_section_ = FullSection::Recommendations;
        can_go_back_to_search_ = false;
        list_scroll_ = 0;
        apply_window_size(false);
        do_full_load_recommendations();
    } else if (id == HIT_REC_WAVE) {
        rec_sub_ = RecSub::Wave;
        list_scroll_ = 0;
        do_full_load_recommendations();
    } else if (id == HIT_REC_TASTE) {
        rec_sub_ = RecSub::TasteMix;
        list_scroll_ = 0;
        do_full_load_recommendations();
    } else if (id == HIT_REC_TOP) {
        rec_sub_ = RecSub::TopAndRecent;
        list_scroll_ = 0;
        do_full_load_recommendations();
    } else if (id == HIT_REC_START_WAVE) {
        PlayerSnapshot snap = core_->soloist.snapshot();
        if (!snap.track_uri.empty()) {
            do_play_uri(snap.track_uri);
            show_toast("Запущена волна от текущего трека", 1, 2400);
            SetTimer(hwnd_, TIMER_WAVE_REFRESH_ID, 700, nullptr);
        }
    } else if (id == HIT_FULL_NAV_LIKED) {
        full_section_ = FullSection::Liked;
        can_go_back_to_search_ = false;
        list_scroll_ = 0;
        apply_window_size(false);
        do_full_load_liked(false);
    } else if (id == HIT_FULL_NAV_QUEUE) {
        full_section_ = FullSection::Queue;
        can_go_back_to_search_ = false;
        list_scroll_ = 0;
        {
            std::lock_guard<std::mutex> lk(core_->list_mtx);
            core_->full_header_title.clear();
            core_->full_context_uri.clear();
            core_->full_has_more = false;
        }
        apply_window_size(false);
        do_load_queue();
    } else if (id == HIT_FULL_NAV_DEVICES) {
        full_section_ = FullSection::Devices;
        can_go_back_to_search_ = false;
        list_scroll_ = 0;
        {
            std::lock_guard<std::mutex> lk(core_->list_mtx);
            core_->full_header_title.clear();
            core_->full_context_uri.clear();
            core_->full_has_more = false;
        }
        apply_window_size(false);
        do_load_devices();
    } else if (id == HIT_FULL_NAV_LYRICS || id == HIT_LYRICS_REFRESH) {
        full_section_ = FullSection::Lyrics;
        can_go_back_to_search_ = false;
        list_scroll_ = 0;
        apply_window_size(false);
        do_full_load_lyrics();
    } else if (id == HIT_FULL_REFRESH_PLAYLISTS) {
        do_full_load_playlists();
    } else if (id == HIT_FULL_PLAY_CONTEXT) {
        std::string uri;
        {
            std::lock_guard<std::mutex> lk(core_->list_mtx);
            uri = core_->full_context_uri;
        }
        if (!uri.empty()) do_play_uri(uri);
    } else if (id == HIT_FULL_BACK_SEARCH) {
        full_section_ = FullSection::Search;
        can_go_back_to_search_ = false;
        list_scroll_ = 0;
        {
            std::lock_guard<std::mutex> lk(core_->list_mtx);
            core_->full_header_title = last_search_query_.empty() ? "Поиск" : ("Поиск: " + last_search_query_);
            core_->full_context_uri.clear();
            core_->full_has_more = false;
        }
        apply_window_size(false);
    } else if (id == HIT_FULL_REFRESH_MAIN) {
        if (full_section_ == FullSection::Liked) do_full_load_liked(false);
        else if (full_section_ == FullSection::Recommendations) {
            if (rec_sub_ == RecSub::TasteMix) ++rec_salt_;
            do_full_load_recommendations();
        } else if (full_section_ == FullSection::Queue) do_load_queue();
        else if (full_section_ == FullSection::Devices) do_load_devices();
        else if (full_section_ == FullSection::Search && !last_search_query_.empty()) do_search(last_search_query_);
        else if (full_section_ == FullSection::Playlist) {
            std::string uri, title;
            {
                std::lock_guard<std::mutex> lk(core_->list_mtx);
                uri = core_->full_context_uri;
                title = core_->full_header_title;
            }
            if (!uri.empty()) do_full_open_playlist(uri, title, false, can_go_back_to_search_);
        } else if (full_section_ == FullSection::Album) {
            std::string uri, title;
            {
                std::lock_guard<std::mutex> lk(core_->list_mtx);
                uri = core_->full_context_uri;
                title = core_->full_header_title;
            }
            if (!uri.empty()) do_full_open_album(uri, title, active_album_cover_, false, can_go_back_to_search_);
        }
    } else if (id == HIT_FULL_LOAD_MORE) {
        if (full_section_ == FullSection::Liked) do_full_load_liked(true);
        else if (full_section_ == FullSection::Playlist) {
            std::string uri, title;
            {
                std::lock_guard<std::mutex> lk(core_->list_mtx);
                uri = core_->full_context_uri;
                title = core_->full_header_title;
            }
            if (!uri.empty()) do_full_open_playlist(uri, title, true, can_go_back_to_search_);
        } else if (full_section_ == FullSection::Album) {
            std::string uri, title;
            {
                std::lock_guard<std::mutex> lk(core_->list_mtx);
                uri = core_->full_context_uri;
                title = core_->full_header_title;
            }
            if (!uri.empty()) do_full_open_album(uri, title, active_album_cover_, true, can_go_back_to_search_);
        }
    } else if (id >= HIT_LYRIC_SEEK_BASE) {
        int64_t ms = std::strtoll(payload.c_str(), nullptr, 10);
        if (ms >= 0) do_seek(ms);
    } else if (id >= HIT_ROW_LIKE_BASE && id < HIT_LYRIC_SEEK_BASE) {
        if (!payload.empty()) do_toggle_row_like(payload);
    } else if (id >= HIT_SIDEBAR_PL_BASE && id < HIT_ROW_OPEN_BASE) {
        if (!payload.empty()) {
            list_scroll_ = 0;
            if (ed_filter_) SetWindowTextW(ed_filter_, L"");
            do_full_open_playlist(payload, aux, false, false);
        }
    } else if (id >= HIT_ROW_OPEN_BASE && id < HIT_ROW_LIKE_BASE) {
        if (!payload.empty()) {
            list_scroll_ = 0;
            if (ed_filter_) SetWindowTextW(ed_filter_, L"");
            auto nl = aux.find('\n');
            std::string title = (nl == std::string::npos) ? aux : aux.substr(0, nl);
            std::string cover = (nl == std::string::npos) ? "" : aux.substr(nl + 1);
            if (is_album_uri(payload)) {
                do_full_open_album(payload, title, cover, false, true);
            } else {
                do_full_open_playlist(payload, title, false, true);
            }
        }
    } else if (id >= HIT_ROW_PLAY_BASE && id < HIT_ROW_QUEUE_BASE) {
        if (!payload.empty()) do_play_row(id - HIT_ROW_PLAY_BASE, payload);
    } else if (id >= HIT_ROW_QUEUE_BASE && id < HIT_ROW_DEVICE_BASE) {
        if (!payload.empty()) do_queue_uri(payload);
    } else if (id >= HIT_ROW_DEVICE_BASE && id < HIT_SIDEBAR_PL_BASE) {
        if (!payload.empty()) {
            show_toast("Переключение устройства...", 0, 2000);
            auto core = core_;
            HWND hwnd = hwnd_;
            if (!core->jobs.post_control([core, hwnd, payload]() {
                std::string err;
                bool ok = core->api.transfer_playback(payload, true, err);
                std::this_thread::sleep_for(std::chrono::milliseconds(400));
                if (!core->ui_alive.load()) return;
                if (core->ui_alive.load() && IsWindow(hwnd)) {
                    PostMessageW(hwnd, WM_APP_DEVICES_UPDATED, 0, 0);
                    auto* tp = new ToastPayload{ok ? "Устройство переключено" : (err.empty() ? "Ошибка переключения" : err), ok ? 1 : 2, 2400};
                    if (!PostMessageW(hwnd, WM_APP_TOAST, 0, reinterpret_cast<LPARAM>(tp))) delete tp;
                }
            })) show_toast("Повторите переключение устройства", 3);
        }
    }
}

void MainWindow::toggle_tab(DrawerTab tab) {
    list_scroll_ = 0;
    hover_row_ = -1;
    if (active_tab_ == tab) {
        active_tab_ = DrawerTab::None;
        apply_window_size();
        core_->release_drawer_memory();
        trim_working_set();
        return;
    }
    core_->invalidate_drawer();
    active_tab_ = tab;
    apply_window_size();
    if (tab == DrawerTab::Search) {
        if (ed_search_) SetFocus(ed_search_);
    } else if (tab == DrawerTab::Queue) {
        do_load_queue();
    } else if (tab == DrawerTab::Library) {
        bool empty = false;
        {
            std::lock_guard<std::mutex> lk(core_->list_mtx);
            empty = core_->lib_items.empty();
        }
        if (empty) do_load_library(lib_sub_);
    } else if (tab == DrawerTab::Devices) {
        do_load_devices();
    }
}


} // namespace sl
