#include "main_window.hpp"
#include "http_client.hpp"
#include "utf8.hpp"
#include <dwmapi.h>
#include <psapi.h>
#include <algorithm>
#include <cmath>
#include <thread>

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

namespace {
constexpr UINT WM_APP_STATE_UPDATED = WM_APP + 1;
constexpr UINT WM_APP_COVER_READY   = WM_APP + 2;
constexpr UINT WM_APP_LIST_READY    = WM_APP + 3;
constexpr UINT WM_APP_TRAY_MSG      = WM_APP + 4;

constexpr UINT_PTR TIMER_PROGRESS_ID = 101;
constexpr UINT_PTR TIMER_TRIM_ID     = 102;
constexpr UINT_PTR TIMER_REMOTE_ID   = 103;

constexpr int HK_PLAY_PAUSE  = 1;
constexpr int HK_NEXT        = 2;
constexpr int HK_PREV        = 3;
constexpr int HK_SEARCH      = 4;
constexpr int HK_TOGGLE_MODE = 5;

constexpr int IDC_SEARCH_EDIT = 3001;

enum HitId {
    HIT_PIN = 1,
    HIT_SETTINGS,
    HIT_MINIMIZE,
    HIT_CLOSE,
    HIT_TOGGLE_MODE,
    HIT_LIKE,
    HIT_SEEK_BAR,
    HIT_SHUFFLE,
    HIT_PREV,
    HIT_PLAY_PAUSE,
    HIT_NEXT,
    HIT_REPEAT,
    HIT_VOL_MUTE,
    HIT_VOL_BAR,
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
    HIT_OPEN_SETUP_HINT,

    // Full mode navigation & actions
    HIT_FULL_NAV_SEARCH,
    HIT_FULL_NAV_REC,
    HIT_FULL_NAV_LIKED,
    HIT_FULL_NAV_QUEUE,
    HIT_FULL_NAV_DEVICES,
    HIT_FULL_REFRESH_PLAYLISTS,
    HIT_FULL_PLAY_CONTEXT,
    HIT_FULL_REFRESH_MAIN,
    HIT_FULL_BACK_SEARCH,
    HIT_FULL_LOAD_MORE,
    HIT_REC_WAVE,
    HIT_REC_TASTE,
    HIT_REC_TOP,
    HIT_REC_START_WAVE,

    HIT_ROW_PLAY_BASE        = 1000,
    HIT_ROW_QUEUE_BASE       = 2000,
    HIT_ROW_DEVICE_BASE      = 3000,
    HIT_SIDEBAR_PL_BASE      = 4000,
    HIT_ROW_OPEN_BASE        = 5000
};

enum TrayMenuId {
    TM_SHOW_HIDE = 6001,
    TM_TOGGLE_MODE,
    TM_PLAY_PAUSE,
    TM_NEXT,
    TM_PREV,
    TM_TRIM_RAM,
    TM_SETTINGS,
    TM_EXIT
};

Gdiplus::Color rgb(BYTE r, BYTE g, BYTE b, BYTE a = 255) {
    return Gdiplus::Color(a, r, g, b);
}

void add_rounded_rect(Gdiplus::GraphicsPath& path, float x, float y, float w, float h, float r) {
    float d = r * 2.0f;
    if (d > w) d = w;
    if (d > h) d = h;
    path.AddArc(x, y, d, d, 180.0f, 90.0f);
    path.AddArc(x + w - d, y, d, d, 270.0f, 90.0f);
    path.AddArc(x + w - d, y + h - d, d, d, 0.0f, 90.0f);
    path.AddArc(x, y + h - d, d, d, 90.0f, 90.0f);
    path.CloseFigure();
}

void fill_rounded_rect(Gdiplus::Graphics& g, Gdiplus::Brush& br, float x, float y, float w, float h, float r) {
    Gdiplus::GraphicsPath path;
    add_rounded_rect(path, x, y, w, h, r);
    g.FillPath(&br, &path);
}

void draw_rounded_rect(Gdiplus::Graphics& g, Gdiplus::Pen& pen, float x, float y, float w, float h, float r) {
    Gdiplus::GraphicsPath path;
    add_rounded_rect(path, x, y, w, h, r);
    g.DrawPath(&pen, &path);
}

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
    stm->Release();
    if (!src || src->GetLastStatus() != Gdiplus::Ok || src->GetWidth() == 0) {
        return nullptr;
    }

    auto small = std::make_unique<Gdiplus::Bitmap>(target_px, target_px, PixelFormat32bppPARGB);
    Gdiplus::Graphics g(small.get());
    g.SetInterpolationMode(Gdiplus::InterpolationModeHighQualityBicubic);
    g.SetSmoothingMode(Gdiplus::SmoothingModeAntiAlias);
    g.DrawImage(src.get(), 0, 0, target_px, target_px);
    return small;
}

HICON create_tray_hicon() {
    Gdiplus::Bitmap bmp(32, 32, PixelFormat32bppPARGB);
    Gdiplus::Graphics g(&bmp);
    g.SetSmoothingMode(Gdiplus::SmoothingModeAntiAlias);
    g.Clear(Gdiplus::Color(0, 0, 0, 0));

    Gdiplus::SolidBrush bg(rgb(30, 215, 96));
    g.FillEllipse(&bg, 1.0f, 1.0f, 30.0f, 30.0f);

    Gdiplus::SolidBrush glyph(rgb(13, 15, 18));
    Gdiplus::PointF tri[3] = {{12.0f, 9.0f}, {24.0f, 16.0f}, {12.0f, 23.0f}};
    g.FillPolygon(&glyph, tri, 3);

    HICON icon = nullptr;
    bmp.GetHICON(&icon);
    return icon;
}

bool is_album_uri(const std::string& uri) {
    return uri.rfind("spotify:album:", 0) == 0;
}
} // namespace

MainWindow::MainWindow() : core_(std::make_shared<SharedCore>()) {}

MainWindow::~MainWindow() {
    core_->ui_alive.store(false);
    core_->shutting_down.store(true);
    unregister_hotkeys();
    remove_tray();
    core_->soloist.stop();
    if (br_edit_) DeleteObject(br_edit_);
    if (font_edit_) DeleteObject(font_edit_);
}

bool MainWindow::create(HINSTANCE hInst, int nCmdShow) {
    hinst_ = hInst;
    load_config(core_->cfg);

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
    if (x < 0 || y < 0) {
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

    BOOL dark = TRUE;
    DwmSetWindowAttribute(hwnd_, DWMWA_USE_IMMERSIVE_DARK_MODE, &dark, sizeof(dark));
    DWORD corner = DWMWCP_ROUND;
    DwmSetWindowAttribute(hwnd_, DWMWA_WINDOW_CORNER_PREFERENCE, &corner, sizeof(corner));

    auto core = core_;
    HWND hwnd = hwnd_;
    core_->soloist.set_notify_callback([core, hwnd](bool track_changed) {
        if (core->ui_alive.load() && IsWindow(hwnd)) {
            PostMessageW(hwnd, WM_APP_STATE_UPDATED, track_changed ? 1 : 0, 0);
        }
    });

    core_->soloist.start(core_->cfg);

    init_tray();
    register_hotkeys();

    SetTimer(hwnd_, TIMER_PROGRESS_ID, 1000, nullptr);
    SetTimer(hwnd_, TIMER_TRIM_ID, 3000, nullptr);
    SetTimer(hwnd_, TIMER_REMOTE_ID, 3000, nullptr);

    ShowWindow(hwnd_, nCmdShow);
    UpdateWindow(hwnd_);

    if (core_->cfg.remote_only_mode && core_->api.is_signed_in()) {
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
    std::string q = wide_to_utf8(w);
    if (view_mode_ == ViewMode::Full) {
        full_section_ = FullSection::Search;
        can_go_back_to_search_ = false;
        list_scroll_ = 0;
    }
    do_search(q);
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

void MainWindow::register_hotkeys() {
    if (!hwnd_) return;
    RegisterHotKey(hwnd_, HK_PLAY_PAUSE, MOD_CONTROL | MOD_ALT | MOD_NOREPEAT, VK_SPACE);
    RegisterHotKey(hwnd_, HK_NEXT, MOD_CONTROL | MOD_ALT | MOD_NOREPEAT, VK_RIGHT);
    RegisterHotKey(hwnd_, HK_PREV, MOD_CONTROL | MOD_ALT | MOD_NOREPEAT, VK_LEFT);
    RegisterHotKey(hwnd_, HK_SEARCH, MOD_CONTROL | MOD_ALT | MOD_NOREPEAT, 'F');
    RegisterHotKey(hwnd_, HK_TOGGLE_MODE, MOD_CONTROL | MOD_ALT | MOD_NOREPEAT, 'M');
}

void MainWindow::unregister_hotkeys() {
    if (!hwnd_) return;
    UnregisterHotKey(hwnd_, HK_PLAY_PAUSE);
    UnregisterHotKey(hwnd_, HK_NEXT);
    UnregisterHotKey(hwnd_, HK_PREV);
    UnregisterHotKey(hwnd_, HK_SEARCH);
    UnregisterHotKey(hwnd_, HK_TOGGLE_MODE);
}

void MainWindow::apply_window_size(bool preserve_pos) {
    if (!hwnd_) return;
    int w = window_width();
    int h = window_height();

    if (preserve_pos) {
        SetWindowPos(hwnd_, nullptr, 0, 0, w, h, SWP_NOMOVE | SWP_NOZORDER | SWP_NOACTIVATE);
    }

    if (ed_search_) {
        if (view_mode_ == ViewMode::Full) {
            MoveWindow(ed_search_, S(254), S(11), S(298), S(20), FALSE);
            ShowWindow(ed_search_, SW_SHOW);
        } else {
            MoveWindow(ed_search_, S(22), S(220), S(328), S(20), FALSE);
            ShowWindow(ed_search_, active_tab_ == DrawerTab::Search ? SW_SHOW : SW_HIDE);
        }
    }
    InvalidateRect(hwnd_, nullptr, FALSE);
}

void MainWindow::apply_topmost() {
    if (!hwnd_) return;
    SetWindowPos(hwnd_, core_->cfg.always_on_top ? HWND_TOPMOST : HWND_NOTOPMOST,
                 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
}

void MainWindow::trim_working_set() {
    if (!core_->cfg.auto_trim_ram) return;
    EmptyWorkingSet(GetCurrentProcess());
}

void MainWindow::show_from_tray() {
    hidden_to_tray_ = false;
    ShowWindow(hwnd_, SW_SHOW);
    SetForegroundWindow(hwnd_);
    InvalidateRect(hwnd_, nullptr, FALSE);
}

void MainWindow::hide_to_tray() {
    hidden_to_tray_ = true;
    ShowWindow(hwnd_, SW_HIDE);
    trim_working_set();
}

void MainWindow::show_tray_menu() {
    POINT pt{};
    GetCursorPos(&pt);
    HMENU menu = CreatePopupMenu();
    PlayerSnapshot snap = core_->soloist.snapshot();
    AppendMenuW(menu, MF_STRING, TM_SHOW_HIDE, hidden_to_tray_ ? L"Показать SpotiLite" : L"Свернуть в трей");
    AppendMenuW(menu, MF_STRING, TM_TOGGLE_MODE,
                view_mode_ == ViewMode::Full ? L"Переключить в мини-плеер  (Ctrl+Alt+M)" : L"Открыть большой режим  (Ctrl+Alt+M)");
    AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
    AppendMenuW(menu, MF_STRING, TM_PLAY_PAUSE, snap.playing ? L"Пауза  (Ctrl+Alt+Space)" : L"Воспроизвести  (Ctrl+Alt+Space)");
    AppendMenuW(menu, MF_STRING, TM_NEXT, L"Следующий трек  (Ctrl+Alt+Right)");
    AppendMenuW(menu, MF_STRING, TM_PREV, L"Предыдущий трек  (Ctrl+Alt+Left)");
    AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
    AppendMenuW(menu, MF_STRING, TM_TRIM_RAM, L"Сбросить кэш RAM");
    AppendMenuW(menu, MF_STRING, TM_SETTINGS, L"Настройки");
    AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
    AppendMenuW(menu, MF_STRING, TM_EXIT, L"Выход");

    SetForegroundWindow(hwnd_);
    TrackPopupMenu(menu, TPM_RIGHTBUTTON, pt.x, pt.y, 0, hwnd_, nullptr);
    DestroyMenu(menu);
}

void MainWindow::toggle_view_mode() {
    hover_row_ = -1;
    hover_sidebar_row_ = -1;
    hover_btn_id_ = 0;
    list_scroll_ = 0;
    sidebar_scroll_ = 0;

    if (view_mode_ == ViewMode::Mini) {
        RECT cur{};
        if (GetWindowRect(hwnd_, &cur)) {
            mini_x_ = cur.left;
            mini_y_ = cur.top;
        }
        view_mode_ = ViewMode::Full;

        int fw = window_width();
        int fh = window_height();
        HMONITOR mon = MonitorFromWindow(hwnd_, MONITOR_DEFAULTTONEAREST);
        MONITORINFO mi{};
        mi.cbSize = sizeof(mi);
        GetMonitorInfoW(mon, &mi);
        RECT wa = mi.rcWork;

        int nx = (mini_x_ >= 0) ? mini_x_ - (fw - S(436)) / 2 : (wa.left + (wa.right - wa.left - fw) / 2);
        int ny = (mini_y_ >= 0) ? mini_y_ - (fh - S(208)) / 2 : (wa.top + (wa.bottom - wa.top - fh) / 2);
        if (nx + fw > wa.right) nx = wa.right - fw - S(12);
        if (ny + fh > wa.bottom) ny = wa.bottom - fh - S(12);
        if (nx < wa.left) nx = wa.left + S(12);
        if (ny < wa.top) ny = wa.top + S(12);

        SetWindowPos(hwnd_, nullptr, nx, ny, fw, fh, SWP_NOZORDER | SWP_NOACTIVATE);
        apply_window_size(false);

        do_full_load_playlists();
        if (active_tab_ == DrawerTab::Queue) {
            full_section_ = FullSection::Queue;
            do_load_queue();
        } else if (active_tab_ == DrawerTab::Devices) {
            full_section_ = FullSection::Devices;
            do_load_devices();
        } else if (active_tab_ == DrawerTab::Search && !last_search_query_.empty()) {
            full_section_ = FullSection::Search;
            do_search(last_search_query_);
        } else {
            full_section_ = FullSection::Liked;
            do_full_load_liked(false);
        }
    } else {
        view_mode_ = ViewMode::Mini;
        active_tab_ = DrawerTab::None;
        can_go_back_to_search_ = false;
        core_->release_full_mode_memory();

        int mw = window_width();
        int mh = window_height();
        if (mini_x_ >= 0 && mini_y_ >= 0) {
            SetWindowPos(hwnd_, nullptr, mini_x_, mini_y_, mw, mh, SWP_NOZORDER | SWP_NOACTIVATE);
            apply_window_size(false);
        } else {
            apply_window_size(true);
        }
        trim_working_set();
    }
}

LRESULT MainWindow::handle_msg(UINT msg, WPARAM wParam, LPARAM lParam) {
    switch (msg) {
        case WM_CREATE: {
            br_edit_ = CreateSolidBrush(RGB(25, 30, 39));
            font_edit_ = CreateFontW(S(14), 0, 0, 0, FW_NORMAL, FALSE, FALSE, FALSE, DEFAULT_CHARSET,
                                     OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY, DEFAULT_PITCH, L"Segoe UI");
            ed_search_ = CreateWindowExW(
                0, L"EDIT", L"",
                WS_CHILD | WS_TABSTOP | ES_AUTOHSCROLL,
                S(22), S(220), S(328), S(20),
                hwnd_, reinterpret_cast<HMENU>(static_cast<intptr_t>(IDC_SEARCH_EDIT)), hinst_, nullptr);
            SendMessageW(ed_search_, WM_SETFONT, reinterpret_cast<WPARAM>(font_edit_), TRUE);
            SendMessageW(ed_search_, EM_SETCUEBANNER, TRUE, reinterpret_cast<LPARAM>(L"Найти трек, альбом или плейлист..."));
            return 0;
        }

        case WM_CTLCOLOREDIT: {
            HDC hdc = reinterpret_cast<HDC>(wParam);
            SetTextColor(hdc, RGB(235, 240, 247));
            SetBkColor(hdc, RGB(25, 30, 39));
            return reinterpret_cast<LRESULT>(br_edit_);
        }

        case WM_NCHITTEST: {
            POINT pt{static_cast<short>(LOWORD(lParam)), static_cast<short>(HIWORD(lParam))};
            ScreenToClient(hwnd_, &pt);
            if (view_mode_ == ViewMode::Full) {
                if (pt.y >= 0 && pt.y < S(42) && (pt.x < S(240) || (pt.x > S(634) && pt.x < S(682)))) {
                    return HTCAPTION;
                }
            } else {
                if (pt.y >= 0 && pt.y < S(28) && pt.x < S(292)) {
                    return HTCAPTION;
                }
            }
            return HTCLIENT;
        }

        case WM_ERASEBKGND:
            return 1;

        case WM_PAINT: {
            PAINTSTRUCT ps{};
            HDC hdc = BeginPaint(hwnd_, &ps);
            on_paint(hdc);
            EndPaint(hwnd_, &ps);
            return 0;
        }

        case WM_LBUTTONDOWN: {
            on_lbutton_down(static_cast<short>(LOWORD(lParam)), static_cast<short>(HIWORD(lParam)));
            return 0;
        }

        case WM_LBUTTONUP: {
            on_lbutton_up(static_cast<short>(LOWORD(lParam)), static_cast<short>(HIWORD(lParam)));
            return 0;
        }

        case WM_MOUSEMOVE: {
            on_mouse_move(static_cast<short>(LOWORD(lParam)), static_cast<short>(HIWORD(lParam)));
            return 0;
        }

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
                    InvalidateRect(hwnd_, nullptr, FALSE);
                }
            } else if (wParam == TIMER_TRIM_ID) {
                PROCESS_MEMORY_COUNTERS pmc{};
                if (GetProcessMemoryInfo(GetCurrentProcess(), &pmc, sizeof(pmc))) {
                    ui_ram_mb_ = static_cast<double>(pmc.WorkingSetSize) / (1024.0 * 1024.0);
                }
                if (!hidden_to_tray_) {
                    InvalidateRect(hwnd_, nullptr, FALSE);
                }
                uint64_t now = GetTickCount64();
                if (now - last_ram_check_tick_ > 30000) {
                    last_ram_check_tick_ = now;
                    trim_working_set();
                }
            } else if (wParam == TIMER_REMOTE_ID) {
                if (core_->cfg.remote_only_mode && core_->api.is_signed_in() && !hidden_to_tray_) {
                    do_poll_remote();
                }
            }
            return 0;
        }

        case WM_APP_STATE_UPDATED: {
            PlayerSnapshot snap = core_->soloist.snapshot();
            if (!snap.cover_url.empty() && snap.cover_url != cover_loaded_url_) {
                start_cover_fetch(snap.cover_url);
            } else if (snap.cover_url.empty() && !cover_loaded_url_.empty()) {
                cover_loaded_url_.clear();
                cover_bmp_.reset();
            }

            if ((wParam != 0 || snap.is_liked == -1) && !snap.track_uri.empty() && core_->api.is_signed_in()) {
                bool need_meta = snap.artist_name.empty() || snap.cover_url.empty();
                if (wParam != 0 || need_meta) {
                    start_track_enrichment(snap.track_uri, need_meta);
                }
            }

            if (tray_added_ && !snap.track_name.empty()) {
                std::wstring tip = utf8_to_wide(snap.track_name + (snap.artist_name.empty() ? "" : (" — " + snap.artist_name)));
                if (tip.size() >= 127) tip.resize(126);
                wcsncpy_s(nid_.szTip, tip.c_str(), _TRUNCATE);
                Shell_NotifyIconW(NIM_MODIFY, &nid_);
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
            if (!bytes.empty()) {
                auto bmp = decode_and_shrink_cover(bytes, S(72));
                if (bmp) {
                    cover_bmp_ = std::move(bmp);
                    cover_loaded_url_ = url;
                    if (!hidden_to_tray_) InvalidateRect(hwnd_, nullptr, FALSE);
                }
            }
            trim_working_set();
            return 0;
        }

        case WM_APP_LIST_READY: {
            if (!hidden_to_tray_) InvalidateRect(hwnd_, nullptr, FALSE);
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
            if (wParam == HK_PLAY_PAUSE) do_toggle_play();
            else if (wParam == HK_NEXT) do_next();
            else if (wParam == HK_PREV) do_prev();
            else if (wParam == HK_TOGGLE_MODE) {
                show_from_tray();
                toggle_view_mode();
            } else if (wParam == HK_SEARCH) {
                show_from_tray();
                if (view_mode_ == ViewMode::Mini && active_tab_ != DrawerTab::Search) {
                    toggle_tab(DrawerTab::Search);
                }
                SetFocus(ed_search_);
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
            if (id == TM_SHOW_HIDE) {
                if (hidden_to_tray_) show_from_tray();
                else hide_to_tray();
            } else if (id == TM_TOGGLE_MODE) {
                show_from_tray();
                toggle_view_mode();
            } else if (id == TM_PLAY_PAUSE) do_toggle_play();
            else if (id == TM_NEXT) do_next();
            else if (id == TM_PREV) do_prev();
            else if (id == TM_TRIM_RAM) EmptyWorkingSet(GetCurrentProcess());
            else if (id == TM_SETTINGS) {
                show_from_tray();
                on_command_hit(HIT_SETTINGS, {}, {});
            } else if (id == TM_EXIT) {
                DestroyWindow(hwnd_);
            }
            return 0;
        }

        case WM_MOVE: {
            RECT rc{};
            if (GetWindowRect(hwnd_, &rc) && !IsIconic(hwnd_) && IsWindowVisible(hwnd_)) {
                if (view_mode_ == ViewMode::Mini) {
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
            save_config(core_->cfg);
            KillTimer(hwnd_, TIMER_PROGRESS_ID);
            KillTimer(hwnd_, TIMER_TRIM_ID);
            KillTimer(hwnd_, TIMER_REMOTE_ID);
            core_->soloist.stop();
            remove_tray();
            PostQuitMessage(0);
            return 0;
    }
    return DefWindowProcW(hwnd_, msg, wParam, lParam);
}

void MainWindow::paint_cover_box(Gdiplus::Graphics& g, float x, float y, float size) {
    Gdiplus::Pen pen_border(rgb(38, 43, 52), 1.0f);
    Gdiplus::GraphicsPath clip;
    add_rounded_rect(clip, x, y, size, size, static_cast<float>(S(8)));
    g.SetClip(&clip);
    if (cover_bmp_) {
        g.DrawImage(cover_bmp_.get(), x, y, size, size);
    } else {
        Gdiplus::SolidBrush br_cov(rgb(24, 28, 36));
        g.FillRectangle(&br_cov, x, y, size, size);
        Gdiplus::FontFamily ff(L"Segoe UI");
        Gdiplus::Font f_note(&ff, size * 0.38f, Gdiplus::FontStyleBold, Gdiplus::UnitPixel);
        Gdiplus::SolidBrush br_green(rgb(30, 215, 96));
        Gdiplus::StringFormat sf;
        sf.SetAlignment(Gdiplus::StringAlignmentCenter);
        sf.SetLineAlignment(Gdiplus::StringAlignmentCenter);
        g.DrawString(L"♪", -1, &f_note, Gdiplus::RectF(x, y, size, size), &sf, &br_green);
    }
    g.ResetClip();
    g.DrawPath(&pen_border, &clip);
}

void MainWindow::paint_seek_bar(Gdiplus::Graphics& g, float x, float y, float w, float time_w,
                                const PlayerSnapshot& snap, uint64_t now_tick) {
    Gdiplus::FontFamily ff(L"Segoe UI");
    Gdiplus::Font f_small(&ff, static_cast<float>(S(11)), Gdiplus::FontStyleRegular, Gdiplus::UnitPixel);
    Gdiplus::SolidBrush br_muted(rgb(142, 152, 168));
    Gdiplus::SolidBrush br_text(rgb(238, 243, 249));
    Gdiplus::SolidBrush br_green(rgb(30, 215, 96));
    Gdiplus::SolidBrush br_track(rgb(42, 48, 59));

    Gdiplus::StringFormat sf_left;
    sf_left.SetAlignment(Gdiplus::StringAlignmentNear);
    sf_left.SetLineAlignment(Gdiplus::StringAlignmentCenter);
    Gdiplus::StringFormat sf_center;
    sf_center.SetAlignment(Gdiplus::StringAlignmentCenter);
    sf_center.SetLineAlignment(Gdiplus::StringAlignmentCenter);

    int64_t dur = snap.duration_ms;
    int64_t pos = dragging_seek_ ? drag_seek_ms_ : snap.interpolated_position_ms(now_tick);
    std::wstring pos_w = utf8_to_wide(format_ms(pos));
    std::wstring dur_w = utf8_to_wide(format_ms(dur));

    g.DrawString(pos_w.c_str(), -1, &f_small, Gdiplus::RectF(x, y - S(6), time_w, static_cast<float>(S(16))), &sf_left, &br_muted);
    g.DrawString(dur_w.c_str(), -1, &f_small, Gdiplus::RectF(x + w - time_w, y - S(6), time_w, static_cast<float>(S(16))), &sf_center, &br_muted);

    float sb_x = x + time_w + S(4);
    float sb_w = w - (time_w + S(4)) * 2.0f;
    float sb_h = static_cast<float>(S(4));
    fill_rounded_rect(g, br_track, sb_x, y, sb_w, sb_h, sb_h * 0.5f);

    float frac = (dur > 0) ? static_cast<float>(pos) / static_cast<float>(dur) : 0.0f;
    frac = std::clamp(frac, 0.0f, 1.0f);
    if (frac > 0.0f) {
        fill_rounded_rect(g, br_green, sb_x, y, sb_w * frac, sb_h, sb_h * 0.5f);
    }
    if (hover_btn_id_ == HIT_SEEK_BAR || dragging_seek_) {
        float kx = sb_x + sb_w * frac;
        float kr = static_cast<float>(S(5));
        g.FillEllipse(&br_text, kx - kr, y + sb_h * 0.5f - kr, kr * 2.0f, kr * 2.0f);
    }
    HitBox hb;
    hb.id = HIT_SEEK_BAR;
    hb.rc = {static_cast<LONG>(sb_x - S(2)), static_cast<LONG>(y - S(7)), static_cast<LONG>(sb_x + sb_w + S(2)), static_cast<LONG>(y + S(11))};
    hitboxes_.push_back(std::move(hb));
}

void MainWindow::paint_transport_buttons(Gdiplus::Graphics& g, float cx, float cy, const PlayerSnapshot& snap) {
    Gdiplus::SolidBrush br_hover(rgb(33, 39, 50));
    Gdiplus::SolidBrush br_green(rgb(30, 215, 96));
    Gdiplus::FontFamily ff(L"Segoe UI");
    Gdiplus::Font f_small(&ff, static_cast<float>(S(11)), Gdiplus::FontStyleRegular, Gdiplus::UnitPixel);
    Gdiplus::StringFormat sf_center;
    sf_center.SetAlignment(Gdiplus::StringAlignmentCenter);
    sf_center.SetLineAlignment(Gdiplus::StringAlignmentCenter);

    auto add_btn = [&](int id, float bx, float by, float sz) {
        float fx = bx - sz * 0.5f;
        float fy = by - sz * 0.5f;
        if (hover_btn_id_ == id) fill_rounded_rect(g, br_hover, fx, fy, sz, sz, static_cast<float>(S(6)));
        HitBox hb;
        hb.id = id;
        hb.rc = {static_cast<LONG>(fx), static_cast<LONG>(fy), static_cast<LONG>(fx + sz), static_cast<LONG>(fy + sz)};
        hitboxes_.push_back(std::move(hb));
    };

    float s_x = cx - S(82);
    float p_x = cx - S(42);
    float n_x = cx + S(42);
    float r_x = cx + S(82);

    // Shuffle
    add_btn(HIT_SHUFFLE, s_x, cy, static_cast<float>(S(28)));
    {
        Gdiplus::Pen p(snap.shuffle ? rgb(30, 215, 96) : rgb(155, 165, 180), static_cast<float>(S(1.7f)));
        p.SetLineCap(Gdiplus::LineCapRound, Gdiplus::LineCapRound, Gdiplus::DashCapFlat);
        g.DrawLine(&p, s_x - S(8), cy - S(5), s_x + S(8), cy + S(5));
        g.DrawLine(&p, s_x - S(8), cy + S(5), s_x + S(8), cy - S(5));
    }

    // Prev
    add_btn(HIT_PREV, p_x, cy, static_cast<float>(S(28)));
    {
        Gdiplus::SolidBrush br(hover_btn_id_ == HIT_PREV ? rgb(245, 248, 252) : rgb(200, 208, 220));
        g.FillRectangle(&br, p_x - S(7), cy - S(6), static_cast<float>(S(2.5f)), static_cast<float>(S(12)));
        Gdiplus::PointF tri[3] = {
            {p_x + S(6), cy - S(6)},
            {p_x - S(4), cy},
            {p_x + S(6), cy + S(6)}
        };
        g.FillPolygon(&br, tri, 3);
    }

    // Play / Pause circle
    {
        float ps = static_cast<float>(S(34));
        float px = cx - ps * 0.5f;
        float py = cy - ps * 0.5f;
        Gdiplus::SolidBrush br_pp(hover_btn_id_ == HIT_PLAY_PAUSE ? rgb(46, 232, 114) : rgb(30, 215, 96));
        g.FillEllipse(&br_pp, px, py, ps, ps);
        Gdiplus::SolidBrush br_dark(rgb(13, 15, 18));
        if (snap.playing) {
            g.FillRectangle(&br_dark, cx - S(5), cy - S(7), static_cast<float>(S(3.5f)), static_cast<float>(S(14)));
            g.FillRectangle(&br_dark, cx + S(1.5f), cy - S(7), static_cast<float>(S(3.5f)), static_cast<float>(S(14)));
        } else {
            Gdiplus::PointF tri[3] = {
                {cx - S(4), cy - S(7)},
                {cx + S(8), cy},
                {cx - S(4), cy + S(7)}
            };
            g.FillPolygon(&br_dark, tri, 3);
        }
        HitBox hb;
        hb.id = HIT_PLAY_PAUSE;
        hb.rc = {static_cast<LONG>(px), static_cast<LONG>(py), static_cast<LONG>(px + ps), static_cast<LONG>(py + ps)};
        hitboxes_.push_back(std::move(hb));
    }

    // Next
    add_btn(HIT_NEXT, n_x, cy, static_cast<float>(S(28)));
    {
        Gdiplus::SolidBrush br(hover_btn_id_ == HIT_NEXT ? rgb(245, 248, 252) : rgb(200, 208, 220));
        Gdiplus::PointF tri[3] = {
            {n_x - S(6), cy - S(6)},
            {n_x + S(4), cy},
            {n_x - S(6), cy + S(6)}
        };
        g.FillPolygon(&br, tri, 3);
        g.FillRectangle(&br, n_x + S(5), cy - S(6), static_cast<float>(S(2.5f)), static_cast<float>(S(12)));
    }

    // Repeat
    add_btn(HIT_REPEAT, r_x, cy, static_cast<float>(S(28)));
    {
        bool rep_on = (snap.repeat_mode != "off");
        Gdiplus::Pen p(rep_on ? rgb(30, 215, 96) : rgb(155, 165, 180), static_cast<float>(S(1.6f)));
        draw_rounded_rect(g, p, r_x - S(8), cy - S(5), static_cast<float>(S(15)), static_cast<float>(S(10)), static_cast<float>(S(3)));
        if (snap.repeat_mode == "track") {
            g.DrawString(L"1", -1, &f_small, Gdiplus::RectF(r_x - S(6), cy - S(7), static_cast<float>(S(12)), static_cast<float>(S(14))), &sf_center, &br_green);
        }
    }
}

void MainWindow::paint_volume_control(Gdiplus::Graphics& g, float mute_x, float bar_x, float bar_w, float cy, const PlayerSnapshot& snap) {
    Gdiplus::FontFamily ff(L"Segoe UI");
    Gdiplus::Font f_sub(&ff, static_cast<float>(S(12)), Gdiplus::FontStyleRegular, Gdiplus::UnitPixel);
    Gdiplus::Font f_small(&ff, static_cast<float>(S(11)), Gdiplus::FontStyleRegular, Gdiplus::UnitPixel);
    Gdiplus::SolidBrush br_hover(rgb(33, 39, 50));
    Gdiplus::SolidBrush br_muted(rgb(142, 152, 168));
    Gdiplus::SolidBrush br_text(rgb(238, 243, 249));
    Gdiplus::SolidBrush br_green(rgb(30, 215, 96));
    Gdiplus::SolidBrush br_track(rgb(42, 48, 59));
    Gdiplus::StringFormat sf_center;
    sf_center.SetAlignment(Gdiplus::StringAlignmentCenter);
    sf_center.SetLineAlignment(Gdiplus::StringAlignmentCenter);

    int vol = dragging_vol_ ? drag_vol_ : snap.volume;
    float ms = static_cast<float>(S(24));
    if (hover_btn_id_ == HIT_VOL_MUTE) fill_rounded_rect(g, br_hover, mute_x, cy - ms * 0.5f, ms, ms, static_cast<float>(S(6)));
    Gdiplus::SolidBrush br_v(vol == 0 ? rgb(140, 150, 165) : rgb(210, 218, 228));
    g.DrawString(vol == 0 ? L"🔇" : L"🔊", -1, &f_sub, Gdiplus::RectF(mute_x, cy - ms * 0.5f, ms, ms), &sf_center, &br_v);
    HitBox hb_m;
    hb_m.id = HIT_VOL_MUTE;
    hb_m.rc = {static_cast<LONG>(mute_x), static_cast<LONG>(cy - ms * 0.5f), static_cast<LONG>(mute_x + ms), static_cast<LONG>(cy + ms * 0.5f)};
    hitboxes_.push_back(std::move(hb_m));

    float vh = static_cast<float>(S(4));
    float vy = cy - vh * 0.5f;
    fill_rounded_rect(g, br_track, bar_x, vy, bar_w, vh, vh * 0.5f);
    float vfrac = std::clamp(vol / 100.0f, 0.0f, 1.0f);
    if (vfrac > 0.0f) {
        fill_rounded_rect(g, br_green, bar_x, vy, bar_w * vfrac, vh, vh * 0.5f);
    }
    if (hover_btn_id_ == HIT_VOL_BAR || dragging_vol_) {
        float kx = bar_x + bar_w * vfrac;
        float kr = static_cast<float>(S(4.5f));
        g.FillEllipse(&br_text, kx - kr, cy - kr, kr * 2.0f, kr * 2.0f);
    }
    HitBox hb_v;
    hb_v.id = HIT_VOL_BAR;
    hb_v.rc = {static_cast<LONG>(bar_x - S(2)), static_cast<LONG>(cy - S(10)), static_cast<LONG>(bar_x + bar_w + S(2)), static_cast<LONG>(cy + S(10))};
    hitboxes_.push_back(std::move(hb_v));

    std::wstring vol_w = std::to_wstring(vol) + L"%";
    g.DrawString(vol_w.c_str(), -1, &f_small,
                 Gdiplus::RectF(bar_x + bar_w + S(4), cy - S(9), static_cast<float>(S(34)), static_cast<float>(S(18))),
                 &sf_center, &br_muted);
}

void MainWindow::on_paint(HDC hdc) {
    RECT rc{};
    GetClientRect(hwnd_, &rc);
    int w = rc.right - rc.left;
    int h = rc.bottom - rc.top;
    if (w <= 0 || h <= 0) return;

    HDC mem = CreateCompatibleDC(hdc);
    HBITMAP bmp = CreateCompatibleBitmap(hdc, w, h);
    HGDIOBJ old_bmp = SelectObject(mem, bmp);

    {
        Gdiplus::Graphics g(mem);
        g.SetSmoothingMode(Gdiplus::SmoothingModeAntiAlias);
        g.SetTextRenderingHint(Gdiplus::TextRenderingHintClearTypeGridFit);

        hitboxes_.clear();
        PlayerSnapshot snap = core_->soloist.snapshot();
        uint64_t now_tick = GetTickCount64();

        if (view_mode_ == ViewMode::Full) {
            paint_full_mode(g, w, h, snap, now_tick);
        } else {
            paint_mini_mode(g, w, h, snap, now_tick);
        }
    }

    BitBlt(hdc, 0, 0, w, h, mem, 0, 0, SRCCOPY);
    SelectObject(mem, old_bmp);
    DeleteObject(bmp);
    DeleteDC(mem);
}

void MainWindow::paint_mini_mode(Gdiplus::Graphics& g, int w, int h, const PlayerSnapshot& snap, uint64_t now_tick) {
    auto add_hit = [&](int id, float x, float y, float bw, float bh, const std::string& payload = {}) {
        HitBox hb;
        hb.id = id;
        hb.rc = {static_cast<LONG>(x), static_cast<LONG>(y), static_cast<LONG>(x + bw), static_cast<LONG>(y + bh)};
        hb.payload = payload;
        hitboxes_.push_back(std::move(hb));
    };

    Gdiplus::SolidBrush br_bg(rgb(13, 15, 18));
    g.FillRectangle(&br_bg, 0, 0, w, h);
    Gdiplus::Pen pen_border(rgb(38, 43, 52), 1.0f);
    g.DrawRectangle(&pen_border, 0.5f, 0.5f, static_cast<float>(w) - 1.5f, static_cast<float>(h) - 1.5f);

    Gdiplus::FontFamily ff(L"Segoe UI");
    Gdiplus::Font f_header(&ff, static_cast<float>(S(11)), Gdiplus::FontStyleBold, Gdiplus::UnitPixel);
    Gdiplus::Font f_title(&ff, static_cast<float>(S(15)), Gdiplus::FontStyleBold, Gdiplus::UnitPixel);
    Gdiplus::Font f_sub(&ff, static_cast<float>(S(12)), Gdiplus::FontStyleRegular, Gdiplus::UnitPixel);
    Gdiplus::Font f_small(&ff, static_cast<float>(S(11)), Gdiplus::FontStyleRegular, Gdiplus::UnitPixel);
    Gdiplus::Font f_tab(&ff, static_cast<float>(S(12)), Gdiplus::FontStyleBold, Gdiplus::UnitPixel);

    Gdiplus::SolidBrush br_text(rgb(238, 243, 249));
    Gdiplus::SolidBrush br_muted(rgb(142, 152, 168));
    Gdiplus::SolidBrush br_green(rgb(30, 215, 96));
    Gdiplus::SolidBrush br_surface(rgb(22, 26, 33));
    Gdiplus::SolidBrush br_hover(rgb(33, 39, 50));

    Gdiplus::StringFormat sf_left;
    sf_left.SetAlignment(Gdiplus::StringAlignmentNear);
    sf_left.SetLineAlignment(Gdiplus::StringAlignmentCenter);
    sf_left.SetTrimming(Gdiplus::StringTrimmingEllipsisCharacter);
    sf_left.SetFormatFlags(Gdiplus::StringFormatFlagsNoWrap);

    Gdiplus::StringFormat sf_center;
    sf_center.SetAlignment(Gdiplus::StringAlignmentCenter);
    sf_center.SetLineAlignment(Gdiplus::StringAlignmentCenter);
    sf_center.SetFormatFlags(Gdiplus::StringFormatFlagsNoWrap);

    // Header Bar (0..28)
    bool online = core_->cfg.remote_only_mode ? core_->api.is_signed_in() : snap.ws_connected;
    Gdiplus::SolidBrush br_dot(online ? (snap.authenticated ? rgb(30, 215, 96) : rgb(245, 180, 50)) : rgb(110, 118, 130));
    g.FillEllipse(&br_dot, static_cast<float>(S(14)), static_cast<float>(S(10)), static_cast<float>(S(8)), static_cast<float>(S(8)));

    char ram_buf[64];
    std::snprintf(ram_buf, sizeof(ram_buf), "SpotiLite   •   UI %.1f МБ", ui_ram_mb_);
    std::wstring hdr_w = utf8_to_wide(ram_buf);
    g.DrawString(hdr_w.c_str(), -1, &f_header,
                 Gdiplus::RectF(static_cast<float>(S(28)), static_cast<float>(S(4)), static_cast<float>(S(240)), static_cast<float>(S(20))),
                 &sf_left, &br_muted);

    auto draw_hdr_btn = [&](int id, int x, const wchar_t* glyph, bool active, bool danger = false) {
        float fx = static_cast<float>(S(x));
        float fy = static_cast<float>(S(4));
        float fw = static_cast<float>(S(24));
        float fh = static_cast<float>(S(20));
        if (hover_btn_id_ == id) {
            Gdiplus::SolidBrush bh(danger ? rgb(190, 55, 65) : rgb(34, 40, 51));
            fill_rounded_rect(g, bh, fx, fy, fw, fh, static_cast<float>(S(4)));
        }
        Gdiplus::SolidBrush bt(active ? rgb(30, 215, 96) : (hover_btn_id_ == id && danger ? rgb(255, 255, 255) : rgb(170, 178, 192)));
        g.DrawString(glyph, -1, &f_sub, Gdiplus::RectF(fx, fy, fw, fh), &sf_center, &bt);
        add_hit(id, fx, fy, fw, fh);
    };
    draw_hdr_btn(HIT_TOGGLE_MODE, 298, L"⤢", false);
    draw_hdr_btn(HIT_PIN, 326, core_->cfg.always_on_top ? L"★" : L"☆", core_->cfg.always_on_top);
    draw_hdr_btn(HIT_SETTINGS, 352, L"⚙", false);
    draw_hdr_btn(HIT_MINIMIZE, 378, L"—", false);
    draw_hdr_btn(HIT_CLOSE, 404, L"✕", false, true);

    paint_cover_box(g, static_cast<float>(S(14)), static_cast<float>(S(34)), static_cast<float>(S(72)));

    bool has_track = !snap.track_name.empty();
    bool needs_setup = !core_->cfg.remote_only_mode && trim(core_->cfg.soloist_api_key).empty();
    if (has_track) {
        std::wstring title_w = utf8_to_wide(snap.track_name);
        g.DrawString(title_w.c_str(), -1, &f_title,
                     Gdiplus::RectF(static_cast<float>(S(98)), static_cast<float>(S(38)), static_cast<float>(S(288)), static_cast<float>(S(22))),
                     &sf_left, &br_text);

        std::string sub = snap.artist_name;
        if (!snap.album_name.empty()) {
            if (!sub.empty()) sub += " • ";
            sub += snap.album_name;
        }
        if (sub.empty()) sub = snap.status_text;
        std::wstring sub_w = utf8_to_wide(sub);
        g.DrawString(sub_w.c_str(), -1, &f_sub,
                     Gdiplus::RectF(static_cast<float>(S(98)), static_cast<float>(S(62)), static_cast<float>(S(288)), static_cast<float>(S(18))),
                     &sf_left, &br_muted);

        std::wstring st_w = utf8_to_wide(snap.status_text);
        g.DrawString(st_w.c_str(), -1, &f_small,
                     Gdiplus::RectF(static_cast<float>(S(98)), static_cast<float>(S(84)), static_cast<float>(S(288)), static_cast<float>(S(16))),
                     &sf_left, &br_muted);

        float hx = static_cast<float>(S(392));
        float hy = static_cast<float>(S(44));
        float hs = static_cast<float>(S(28));
        if (hover_btn_id_ == HIT_LIKE) fill_rounded_rect(g, br_hover, hx, hy, hs, hs, static_cast<float>(S(6)));
        Gdiplus::SolidBrush br_heart(snap.is_liked == 1 ? rgb(30, 215, 96) : rgb(140, 150, 165));
        g.DrawString(snap.is_liked == 1 ? L"♥" : L"♡", -1, &f_title, Gdiplus::RectF(hx, hy, hs, hs), &sf_center, &br_heart);
        add_hit(HIT_LIKE, hx, hy, hs, hs);
    } else {
        std::wstring title_w = needs_setup ? L"Настройте SpotiLite" : L"Нет активного трека";
        g.DrawString(title_w.c_str(), -1, &f_title,
                     Gdiplus::RectF(static_cast<float>(S(98)), static_cast<float>(S(40)), static_cast<float>(S(318)), static_cast<float>(S(22))),
                     &sf_left, &br_text);

        std::wstring hint_w = needs_setup
            ? L"Нажмите сюда или ⚙, чтобы скачать Soloist и указать API Key"
            : utf8_to_wide(snap.status_text);
        g.DrawString(hint_w.c_str(), -1, &f_small,
                     Gdiplus::RectF(static_cast<float>(S(98)), static_cast<float>(S(66)), static_cast<float>(S(320)), static_cast<float>(S(34))),
                     &sf_left, needs_setup ? &br_green : &br_muted);
        if (needs_setup) {
            add_hit(HIT_OPEN_SETUP_HINT, static_cast<float>(S(98)), static_cast<float>(S(38)), static_cast<float>(S(320)), static_cast<float>(S(64)));
        }
    }

    paint_seek_bar(g, static_cast<float>(S(14)), static_cast<float>(S(119)), static_cast<float>(S(408)), static_cast<float>(S(36)), snap, now_tick);
    paint_transport_buttons(g, static_cast<float>(S(114)), static_cast<float>(S(154)), snap);
    paint_volume_control(g, static_cast<float>(S(264)), static_cast<float>(S(294)), static_cast<float>(S(92)), static_cast<float>(S(154)), snap);

    // Bottom Drawer Tabs
    auto draw_tab = [&](int id, DrawerTab t, int x, int tw, const wchar_t* label) {
        float fx = static_cast<float>(S(x));
        float fy = static_cast<float>(S(176));
        float fw = static_cast<float>(S(tw));
        float fh = static_cast<float>(S(24));
        bool active = (active_tab_ == t);
        Gdiplus::SolidBrush br_t(active ? rgb(30, 215, 96, 38) : (hover_btn_id_ == id ? rgb(30, 35, 44) : rgb(20, 24, 31)));
        fill_rounded_rect(g, br_t, fx, fy, fw, fh, static_cast<float>(S(6)));
        if (active) {
            Gdiplus::Pen pg(rgb(30, 215, 96, 160), 1.0f);
            draw_rounded_rect(g, pg, fx, fy, fw, fh, static_cast<float>(S(6)));
        }
        Gdiplus::SolidBrush br_lbl(active ? rgb(30, 215, 96) : rgb(190, 200, 214));
        g.DrawString(label, -1, &f_tab, Gdiplus::RectF(fx, fy, fw, fh), &sf_center, &br_lbl);
        add_hit(id, fx, fy, fw, fh);
    };

    draw_tab(HIT_TAB_SEARCH, DrawerTab::Search, 14, 96, L"Поиск");
    draw_tab(HIT_TAB_QUEUE, DrawerTab::Queue, 118, 96, L"Очередь");
    draw_tab(HIT_TAB_LIBRARY, DrawerTab::Library, 222, 98, L"Плейлисты");
    draw_tab(HIT_TAB_DEVICES, DrawerTab::Devices, 328, 94, L"Устройства");

    if (active_tab_ == DrawerTab::None) return;

    Gdiplus::Pen pen_sep(rgb(34, 39, 49), 1.0f);
    g.DrawLine(&pen_sep, static_cast<float>(S(14)), static_cast<float>(S(207)), static_cast<float>(S(422)), static_cast<float>(S(207)));

    auto draw_pill = [&](int id, int x, int y, int bw, int bh, const wchar_t* lbl, bool accent = false) {
        float fx = static_cast<float>(S(x));
        float fy = static_cast<float>(S(y));
        float fw = static_cast<float>(S(bw));
        float fh = static_cast<float>(S(bh));
        Gdiplus::SolidBrush br(accent ? rgb(30, 215, 96) : (hover_btn_id_ == id ? rgb(40, 47, 60) : rgb(25, 30, 39)));
        fill_rounded_rect(g, br, fx, fy, fw, fh, static_cast<float>(S(6)));
        Gdiplus::SolidBrush txt(accent ? rgb(13, 15, 18) : rgb(225, 232, 240));
        g.DrawString(lbl, -1, &f_tab, Gdiplus::RectF(fx, fy, fw, fh), &sf_center, &txt);
        add_hit(id, fx, fy, fw, fh);
    };

    if (active_tab_ == DrawerTab::Search) {
        fill_rounded_rect(g, br_surface, static_cast<float>(S(14)), static_cast<float>(S(215)), static_cast<float>(S(342)), static_cast<float>(S(28)), static_cast<float>(S(6)));
        draw_rounded_rect(g, pen_border, static_cast<float>(S(14)), static_cast<float>(S(215)), static_cast<float>(S(342)), static_cast<float>(S(28)), static_cast<float>(S(6)));
        draw_pill(HIT_SEARCH_GO, 362, 215, 60, 28, L"Найти", true);
    } else if (active_tab_ == DrawerTab::Queue) {
        std::wstring hdr = L"Очередь воспроизведения (" + std::to_wstring(snap.queue.size()) + L")";
        g.DrawString(hdr.c_str(), -1, &f_tab,
                     Gdiplus::RectF(static_cast<float>(S(14)), static_cast<float>(S(216)), static_cast<float>(S(300)), static_cast<float>(S(24))),
                     &sf_left, &br_text);
        draw_pill(HIT_REFRESH_LIST, 338, 215, 84, 26, L"Обновить", false);
    } else if (active_tab_ == DrawerTab::Library) {
        draw_pill(HIT_LIB_SAVED, 14, 215, 86, 26, L"Любимые", lib_sub_ == LibrarySub::SavedTracks);
        if (lib_sub_ == LibrarySub::SavedTracks) {
            draw_pill(HIT_PLAY_ALL_LIKED, 106, 215, 62, 26, L"▶ Все", true);
        }
        draw_pill(HIT_LIB_PLAYLISTS, lib_sub_ == LibrarySub::SavedTracks ? 174 : 106, 215, 104, 26, L"Плейлисты", lib_sub_ == LibrarySub::Playlists);
        draw_pill(HIT_REFRESH_LIST, 338, 215, 84, 26, L"Обновить", false);
    } else if (active_tab_ == DrawerTab::Devices) {
        draw_pill(HIT_ACTIVATE_PC, 14, 215, 186, 26, L"Активировать этот ПК", true);
        draw_pill(HIT_RESTART_SOLOIST, 208, 215, 122, 26, L"Перезапуск Soloist", false);
        draw_pill(HIT_REFRESH_LIST, 338, 215, 84, 26, L"Обновить", false);
    }

    float list_x = static_cast<float>(S(14));
    float list_y = static_cast<float>(S(250));
    float list_w = static_cast<float>(S(408));
    float list_h = static_cast<float>(S(224));
    int row_h = S(44);

    Gdiplus::RectF clip_rc(list_x, list_y, list_w, list_h);
    g.SetClip(clip_rc);

    std::vector<TrackItem> rows;
    std::vector<DeviceItem> devs;
    std::string status_msg;
    bool loading = false;
    {
        std::lock_guard<std::mutex> lk(core_->list_mtx);
        loading = core_->drawer_loading;
        status_msg = core_->drawer_status;
        if (active_tab_ == DrawerTab::Search) rows = core_->search_items;
        else if (active_tab_ == DrawerTab::Library) rows = core_->lib_items;
        else if (active_tab_ == DrawerTab::Queue) rows = snap.queue;
        else if (active_tab_ == DrawerTab::Devices) devs = core_->device_items;
    }

    if (active_tab_ == DrawerTab::Devices) {
        if (devs.empty()) {
            std::wstring msg_w = loading ? L"Загрузка устройств..." : utf8_to_wide(status_msg.empty() ? "Нет списка устройств (войдите через Spotify в Настройках)" : status_msg);
            g.DrawString(msg_w.c_str(), -1, &f_sub, clip_rc, &sf_center, &br_muted);
        } else {
            for (int i = 0; i < static_cast<int>(devs.size()); ++i) {
                float ry = list_y + static_cast<float>(i * row_h - list_scroll_);
                if (ry + row_h < list_y || ry > list_y + list_h) continue;
                if (hover_row_ == i || devs[i].is_active) {
                    Gdiplus::SolidBrush br_r(devs[i].is_active ? rgb(30, 215, 96, 30) : rgb(30, 36, 46));
                    fill_rounded_rect(g, br_r, list_x, ry + 2, list_w, static_cast<float>(row_h - 4), static_cast<float>(S(6)));
                }
                std::wstring dname = utf8_to_wide(devs[i].name + (devs[i].is_active ? "  (Активно)" : ""));
                std::wstring dtype = utf8_to_wide(devs[i].type + " • громкость " + std::to_string(devs[i].volume_percent) + "%");
                g.DrawString(dname.c_str(), -1, &f_tab, Gdiplus::RectF(list_x + S(10), ry + S(4), list_w - S(20), static_cast<float>(S(18))), &sf_left, devs[i].is_active ? &br_green : &br_text);
                g.DrawString(dtype.c_str(), -1, &f_small, Gdiplus::RectF(list_x + S(10), ry + S(23), list_w - S(20), static_cast<float>(S(16))), &sf_left, &br_muted);
                add_hit(HIT_ROW_DEVICE_BASE + i, list_x, ry, list_w, static_cast<float>(row_h), devs[i].id);
            }
        }
    } else {
        if (rows.empty()) {
            std::wstring msg_w = loading ? L"Загрузка..." : utf8_to_wide(status_msg.empty()
                ? (active_tab_ == DrawerTab::Queue ? "Очередь пуста" : "Ничего не найдено")
                : status_msg);
            g.DrawString(msg_w.c_str(), -1, &f_sub, clip_rc, &sf_center, &br_muted);
        } else {
            for (int i = 0; i < static_cast<int>(rows.size()); ++i) {
                float ry = list_y + static_cast<float>(i * row_h - list_scroll_);
                if (ry + row_h < list_y || ry > list_y + list_h) continue;
                if (hover_row_ == i) {
                    fill_rounded_rect(g, br_hover, list_x, ry + 2, list_w, static_cast<float>(row_h - 4), static_cast<float>(S(6)));
                }
                const auto& item = rows[i];
                bool can_queue = !item.is_playlist && !item.uri.empty() && (active_tab_ != DrawerTab::Queue);
                float text_w = can_queue ? (list_w - S(82)) : (list_w - S(52));

                std::wstring t_w = utf8_to_wide(item.title.empty() ? item.uri : item.title);
                std::wstring s_w = utf8_to_wide(item.subtitle);
                g.DrawString(t_w.c_str(), -1, &f_tab, Gdiplus::RectF(list_x + S(8), ry + S(4), text_w, static_cast<float>(S(18))), &sf_left, &br_text);
                g.DrawString(s_w.c_str(), -1, &f_small, Gdiplus::RectF(list_x + S(8), ry + S(23), text_w, static_cast<float>(S(16))), &sf_left, &br_muted);

                if (item.duration_ms > 0) {
                    std::wstring d_w = utf8_to_wide(format_ms(item.duration_ms));
                    float dx = list_x + list_w - (can_queue ? S(74) : S(44));
                    g.DrawString(d_w.c_str(), -1, &f_small, Gdiplus::RectF(dx, ry + S(12), static_cast<float>(S(38)), static_cast<float>(S(18))), &sf_center, &br_muted);
                }
                if (can_queue) {
                    float qx = list_x + list_w - S(30);
                    float qy = ry + S(10);
                    float qs = static_cast<float>(S(24));
                    fill_rounded_rect(g, br_surface, qx, qy, qs, qs, static_cast<float>(S(5)));
                    g.DrawString(L"+", -1, &f_tab, Gdiplus::RectF(qx, qy, qs, qs), &sf_center, &br_green);
                    add_hit(HIT_ROW_QUEUE_BASE + i, qx, qy, qs, qs, item.uri);
                }
                add_hit(HIT_ROW_PLAY_BASE + i, list_x, ry, can_queue ? (list_w - S(34)) : list_w, static_cast<float>(row_h), item.uri);
            }
        }
    }
    g.ResetClip();
}

void MainWindow::paint_full_mode(Gdiplus::Graphics& g, int w, int h, const PlayerSnapshot& snap, uint64_t now_tick) {
    auto add_hit = [&](int id, float x, float y, float bw, float bh, const std::string& payload = {}, const std::string& aux = {}) {
        HitBox hb;
        hb.id = id;
        hb.rc = {static_cast<LONG>(x), static_cast<LONG>(y), static_cast<LONG>(x + bw), static_cast<LONG>(y + bh)};
        hb.payload = payload;
        hb.aux = aux;
        hitboxes_.push_back(std::move(hb));
    };

    Gdiplus::SolidBrush br_bg(rgb(13, 15, 18));
    Gdiplus::SolidBrush br_sidebar(rgb(10, 12, 15));
    Gdiplus::SolidBrush br_footer(rgb(17, 20, 27));
    Gdiplus::SolidBrush br_surface(rgb(22, 26, 33));
    Gdiplus::SolidBrush br_hover(rgb(32, 38, 49));
    Gdiplus::SolidBrush br_text(rgb(238, 243, 249));
    Gdiplus::SolidBrush br_muted(rgb(142, 152, 168));
    Gdiplus::SolidBrush br_green(rgb(30, 215, 96));
    Gdiplus::Pen pen_border(rgb(36, 41, 50), 1.0f);

    g.FillRectangle(&br_bg, 0, 0, w, h);
    g.FillRectangle(&br_sidebar, 0, S(42), S(236), h - S(42) - S(82));
    g.FillRectangle(&br_footer, 0, h - S(82), w, S(82));

    g.DrawLine(&pen_border, 0.0f, static_cast<float>(S(42)), static_cast<float>(w), static_cast<float>(S(42)));
    g.DrawLine(&pen_border, static_cast<float>(S(236)), static_cast<float>(S(42)), static_cast<float>(S(236)), static_cast<float>(h - S(82)));
    g.DrawLine(&pen_border, 0.0f, static_cast<float>(h - S(82)), static_cast<float>(w), static_cast<float>(h - S(82)));
    g.DrawRectangle(&pen_border, 0.5f, 0.5f, static_cast<float>(w) - 1.5f, static_cast<float>(h) - 1.5f);

    Gdiplus::FontFamily ff(L"Segoe UI");
    Gdiplus::Font f_header(&ff, static_cast<float>(S(12)), Gdiplus::FontStyleBold, Gdiplus::UnitPixel);
    Gdiplus::Font f_h1(&ff, static_cast<float>(S(18)), Gdiplus::FontStyleBold, Gdiplus::UnitPixel);
    Gdiplus::Font f_title(&ff, static_cast<float>(S(14)), Gdiplus::FontStyleBold, Gdiplus::UnitPixel);
    Gdiplus::Font f_sub(&ff, static_cast<float>(S(12)), Gdiplus::FontStyleRegular, Gdiplus::UnitPixel);
    Gdiplus::Font f_small(&ff, static_cast<float>(S(11)), Gdiplus::FontStyleRegular, Gdiplus::UnitPixel);
    Gdiplus::Font f_tab(&ff, static_cast<float>(S(12)), Gdiplus::FontStyleBold, Gdiplus::UnitPixel);

    Gdiplus::StringFormat sf_left;
    sf_left.SetAlignment(Gdiplus::StringAlignmentNear);
    sf_left.SetLineAlignment(Gdiplus::StringAlignmentCenter);
    sf_left.SetTrimming(Gdiplus::StringTrimmingEllipsisCharacter);
    sf_left.SetFormatFlags(Gdiplus::StringFormatFlagsNoWrap);

    Gdiplus::StringFormat sf_center;
    sf_center.SetAlignment(Gdiplus::StringAlignmentCenter);
    sf_center.SetLineAlignment(Gdiplus::StringAlignmentCenter);
    sf_center.SetFormatFlags(Gdiplus::StringFormatFlagsNoWrap);

    // --- Top Header (0..42) ---
    bool online = core_->cfg.remote_only_mode ? core_->api.is_signed_in() : snap.ws_connected;
    Gdiplus::SolidBrush br_dot(online ? (snap.authenticated ? rgb(30, 215, 96) : rgb(245, 180, 50)) : rgb(110, 118, 130));
    g.FillEllipse(&br_dot, static_cast<float>(S(16)), static_cast<float>(S(16)), static_cast<float>(S(9)), static_cast<float>(S(9)));

    char ram_buf[64];
    std::snprintf(ram_buf, sizeof(ram_buf), "SpotiLite  •  UI %.1f МБ", ui_ram_mb_);
    g.DrawString(utf8_to_wide(ram_buf).c_str(), -1, &f_header,
                 Gdiplus::RectF(static_cast<float>(S(32)), static_cast<float>(S(10)), static_cast<float>(S(200)), static_cast<float>(S(22))),
                 &sf_left, &br_text);

    // Search input frame + Go button
    fill_rounded_rect(g, br_surface, static_cast<float>(S(246)), static_cast<float>(S(7)), static_cast<float>(S(314)), static_cast<float>(S(28)), static_cast<float>(S(6)));
    draw_rounded_rect(g, pen_border, static_cast<float>(S(246)), static_cast<float>(S(7)), static_cast<float>(S(314)), static_cast<float>(S(28)), static_cast<float>(S(6)));
    {
        float gx = static_cast<float>(S(566));
        float gy = static_cast<float>(S(7));
        float gw = static_cast<float>(S(62));
        float gh = static_cast<float>(S(28));
        Gdiplus::SolidBrush bg(hover_btn_id_ == HIT_SEARCH_GO ? rgb(46, 232, 114) : rgb(30, 215, 96));
        fill_rounded_rect(g, bg, gx, gy, gw, gh, static_cast<float>(S(6)));
        Gdiplus::SolidBrush bd(rgb(13, 15, 18));
        g.DrawString(L"Найти", -1, &f_tab, Gdiplus::RectF(gx, gy, gw, gh), &sf_center, &bd);
        add_hit(HIT_SEARCH_GO, gx, gy, gw, gh);
    }

    // Mini mode switcher pill in top bar
    {
        float mx = static_cast<float>(S(686));
        float my = static_cast<float>(S(8));
        float mw = static_cast<float>(S(106));
        float mh = static_cast<float>(S(26));
        Gdiplus::SolidBrush bm(hover_btn_id_ == HIT_TOGGLE_MODE ? rgb(30, 215, 96, 55) : rgb(30, 215, 96, 30));
        fill_rounded_rect(g, bm, mx, my, mw, mh, static_cast<float>(S(6)));
        Gdiplus::Pen pm(rgb(30, 215, 96, 150), 1.0f);
        draw_rounded_rect(g, pm, mx, my, mw, mh, static_cast<float>(S(6)));
        g.DrawString(L"⤡ Мини-плеер", -1, &f_tab, Gdiplus::RectF(mx, my, mw, mh), &sf_center, &br_green);
        add_hit(HIT_TOGGLE_MODE, mx, my, mw, mh);
    }

    auto draw_hdr_btn = [&](int id, int x, const wchar_t* glyph, bool active, bool danger = false) {
        float fx = static_cast<float>(S(x));
        float fy = static_cast<float>(S(9));
        float fw = static_cast<float>(S(26));
        float fh = static_cast<float>(S(24));
        if (hover_btn_id_ == id) {
            Gdiplus::SolidBrush bh(danger ? rgb(190, 55, 65) : rgb(34, 40, 51));
            fill_rounded_rect(g, bh, fx, fy, fw, fh, static_cast<float>(S(4)));
        }
        Gdiplus::SolidBrush bt(active ? rgb(30, 215, 96) : (hover_btn_id_ == id && danger ? rgb(255, 255, 255) : rgb(170, 178, 192)));
        g.DrawString(glyph, -1, &f_sub, Gdiplus::RectF(fx, fy, fw, fh), &sf_center, &bt);
        add_hit(id, fx, fy, fw, fh);
    };
    draw_hdr_btn(HIT_PIN, 800, core_->cfg.always_on_top ? L"★" : L"☆", core_->cfg.always_on_top);
    draw_hdr_btn(HIT_SETTINGS, 828, L"⚙", false);
    draw_hdr_btn(HIT_MINIMIZE, 856, L"—", false);
    draw_hdr_btn(HIT_CLOSE, 884, L"✕", false, true);

    // --- Left Sidebar (0..236, y = 42..538) ---
    auto draw_nav = [&](int id, int y, const wchar_t* label, bool active) {
        float fx = static_cast<float>(S(10));
        float fy = static_cast<float>(S(y));
        float fw = static_cast<float>(S(216));
        float fh = static_cast<float>(S(30));
        if (active || hover_btn_id_ == id) {
            Gdiplus::SolidBrush bn(active ? rgb(30, 215, 96, 32) : rgb(26, 31, 40));
            fill_rounded_rect(g, bn, fx, fy, fw, fh, static_cast<float>(S(6)));
        }
        if (active) {
            g.FillRectangle(&br_green, fx, fy + S(6), static_cast<float>(S(3)), fh - S(12));
        }
        Gdiplus::SolidBrush bl(active ? rgb(30, 215, 96) : rgb(210, 218, 228));
        g.DrawString(label, -1, &f_tab, Gdiplus::RectF(fx + S(12), fy, fw - S(18), fh), &sf_left, &bl);
        add_hit(id, fx, fy, fw, fh);
    };

    draw_nav(HIT_FULL_NAV_SEARCH,  52,  L"Поиск",          full_section_ == FullSection::Search);
    draw_nav(HIT_FULL_NAV_REC,     86,  L"Рекомендации",   full_section_ == FullSection::Recommendations);
    draw_nav(HIT_FULL_NAV_LIKED,   120, L"Любимые треки",  full_section_ == FullSection::Liked);
    draw_nav(HIT_FULL_NAV_QUEUE,   154, L"Очередь",        full_section_ == FullSection::Queue);
    draw_nav(HIT_FULL_NAV_DEVICES, 188, L"Устройства",     full_section_ == FullSection::Devices);

    g.DrawLine(&pen_border, static_cast<float>(S(12)), static_cast<float>(S(226)), static_cast<float>(S(224)), static_cast<float>(S(226)));
    g.DrawString(L"МОИ ПЛЕЙЛИСТЫ", -1, &f_small,
                 Gdiplus::RectF(static_cast<float>(S(14)), static_cast<float>(S(232)), static_cast<float>(S(180)), static_cast<float>(S(18))),
                 &sf_left, &br_muted);
    {
        float rx = static_cast<float>(S(200));
        float ry = static_cast<float>(S(231));
        float rs = static_cast<float>(S(22));
        if (hover_btn_id_ == HIT_FULL_REFRESH_PLAYLISTS) fill_rounded_rect(g, br_hover, rx, ry, rs, rs, static_cast<float>(S(4)));
        g.DrawString(L"↻", -1, &f_sub, Gdiplus::RectF(rx, ry, rs, rs), &sf_center, &br_muted);
        add_hit(HIT_FULL_REFRESH_PLAYLISTS, rx, ry, rs, rs);
    }

    // Fetch snapshots under lock once
    std::vector<TrackItem> playlists;
    std::vector<TrackItem> main_rows;
    std::vector<DeviceItem> devs;
    std::string header_title;
    std::string context_uri;
    std::string status_msg;
    bool main_loading = false;
    bool pl_loading = false;
    bool has_more = false;

    {
        std::lock_guard<std::mutex> lk(core_->list_mtx);
        playlists = core_->full_playlists;
        pl_loading = core_->full_playlists_loading;
        main_loading = core_->full_loading;
        has_more = core_->full_has_more;
        context_uri = core_->full_context_uri;
        status_msg = core_->full_status;
        header_title = core_->full_header_title;
        if (full_section_ == FullSection::Search) main_rows = core_->search_items;
        else if (full_section_ == FullSection::Queue) main_rows = snap.queue;
        else if (full_section_ == FullSection::Devices) devs = core_->device_items;
        else if (full_section_ == FullSection::Recommendations && rec_sub_ == RecSub::Wave) {
            for (const auto& q : snap.queue) {
                if (q.source == "autoplay") main_rows.push_back(q);
            }
        }
        else main_rows = core_->full_main_items;
    }

    // Sidebar playlists list
    {
        float sb_x = static_cast<float>(S(8));
        float sb_y = static_cast<float>(S(256));
        float sb_w = static_cast<float>(S(220));
        float sb_h = static_cast<float>(S(276));
        int p_row_h = S(34);
        g.SetClip(Gdiplus::RectF(sb_x, sb_y, sb_w, sb_h));
        if (playlists.empty()) {
            std::wstring pmsg = pl_loading ? L"Загрузка..." : (core_->api.is_signed_in() ? L"Плейлисты не найдены" : L"Войдите в Spotify (⚙)");
            g.DrawString(pmsg.c_str(), -1, &f_small, Gdiplus::RectF(sb_x + S(8), sb_y + S(8), sb_w - S(16), static_cast<float>(S(28))), &sf_left, &br_muted);
        } else {
            for (int i = 0; i < static_cast<int>(playlists.size()); ++i) {
                float ry = sb_y + static_cast<float>(i * p_row_h - sidebar_scroll_);
                if (ry + p_row_h < sb_y || ry > sb_y + sb_h) continue;
                bool sel = (full_section_ == FullSection::Playlist && playlists[i].uri == context_uri);
                if (sel || hover_sidebar_row_ == i) {
                    Gdiplus::SolidBrush brp(sel ? rgb(30, 215, 96, 30) : rgb(26, 31, 40));
                    fill_rounded_rect(g, brp, sb_x + S(2), ry + 2, sb_w - S(4), static_cast<float>(p_row_h - 4), static_cast<float>(S(5)));
                }
                std::wstring pname = utf8_to_wide(playlists[i].title);
                g.DrawString(pname.c_str(), -1, &f_sub,
                             Gdiplus::RectF(sb_x + S(10), ry + S(2), sb_w - S(18), static_cast<float>(p_row_h - 4)),
                             &sf_left, sel ? &br_green : &br_text);
                add_hit(HIT_SIDEBAR_PL_BASE + i, sb_x, ry, sb_w, static_cast<float>(p_row_h), playlists[i].uri, playlists[i].title);
            }
        }
        g.ResetClip();
    }

    // --- Main Content Area (x = 248..906, y = 48..532) ---
    auto draw_pill = [&](int id, float fx, float fy, float fw, float fh, const wchar_t* lbl, bool accent = false) {
        Gdiplus::SolidBrush br(accent ? (hover_btn_id_ == id ? rgb(46, 232, 114) : rgb(30, 215, 96))
                                      : (hover_btn_id_ == id ? rgb(40, 47, 60) : rgb(25, 30, 39)));
        fill_rounded_rect(g, br, fx, fy, fw, fh, static_cast<float>(S(6)));
        Gdiplus::SolidBrush txt(accent ? rgb(13, 15, 18) : rgb(225, 232, 240));
        g.DrawString(lbl, -1, &f_tab, Gdiplus::RectF(fx, fy, fw, fh), &sf_center, &txt);
        add_hit(id, fx, fy, fw, fh);
    };

    float title_x = static_cast<float>(S(252));
    if (can_go_back_to_search_ && (full_section_ == FullSection::Playlist || full_section_ == FullSection::Album)) {
        draw_pill(HIT_FULL_BACK_SEARCH, title_x, static_cast<float>(S(54)), static_cast<float>(S(78)), static_cast<float>(S(26)), L"← Назад", false);
        title_x += S(88);
    }

    if (header_title.empty()) {
        if (full_section_ == FullSection::Search) header_title = "Поиск треков, альбомов и плейлистов";
        else if (full_section_ == FullSection::Recommendations) header_title = "Рекомендации";
        else if (full_section_ == FullSection::Liked) header_title = "Любимые треки";
        else if (full_section_ == FullSection::Queue) header_title = "Очередь воспроизведения (" + std::to_string(main_rows.size()) + ")";
        else if (full_section_ == FullSection::Devices) header_title = "Устройства Spotify Connect";
    }
    g.DrawString(utf8_to_wide(header_title).c_str(), -1, &f_h1,
                 Gdiplus::RectF(title_x, static_cast<float>(S(52)), static_cast<float>(S(410)), static_cast<float>(S(30))),
                 &sf_left, &br_text);

    if (full_section_ == FullSection::Devices) {
        draw_pill(HIT_ACTIVATE_PC, static_cast<float>(S(524)), static_cast<float>(S(54)), static_cast<float>(S(168)), static_cast<float>(S(26)), L"Активировать этот ПК", true);
        draw_pill(HIT_RESTART_SOLOIST, static_cast<float>(S(700)), static_cast<float>(S(54)), static_cast<float>(S(120)), static_cast<float>(S(26)), L"Рестарт Soloist", false);
        draw_pill(HIT_FULL_REFRESH_MAIN, static_cast<float>(S(826)), static_cast<float>(S(54)), static_cast<float>(S(78)), static_cast<float>(S(26)), L"Обновить", false);
    } else if (full_section_ == FullSection::Recommendations) {
        if (rec_sub_ == RecSub::Wave && !snap.track_uri.empty()) {
            draw_pill(HIT_REC_START_WAVE, static_cast<float>(S(658)), static_cast<float>(S(54)), static_cast<float>(S(162)), static_cast<float>(S(26)), L"▶ Волна от трека", true);
        }
        draw_pill(HIT_FULL_REFRESH_MAIN, static_cast<float>(S(826)), static_cast<float>(S(54)), static_cast<float>(S(78)), static_cast<float>(S(26)),
                  rec_sub_ == RecSub::TasteMix ? L"🎲 Микс" : L"Обновить", rec_sub_ == RecSub::TasteMix);

        draw_pill(HIT_REC_WAVE,  static_cast<float>(S(252)), static_cast<float>(S(86)), static_cast<float>(S(134)), static_cast<float>(S(26)), L"Волна (Autoplay)", rec_sub_ == RecSub::Wave);
        draw_pill(HIT_REC_TASTE, static_cast<float>(S(394)), static_cast<float>(S(86)), static_cast<float>(S(138)), static_cast<float>(S(26)), L"По вашим вкусам", rec_sub_ == RecSub::TasteMix);
        draw_pill(HIT_REC_TOP,   static_cast<float>(S(540)), static_cast<float>(S(86)), static_cast<float>(S(134)), static_cast<float>(S(26)), L"Топ и недавнее", rec_sub_ == RecSub::TopAndRecent);
        if (!status_msg.empty() && !main_rows.empty()) {
            g.DrawString(utf8_to_wide(status_msg).c_str(), -1, &f_small,
                         Gdiplus::RectF(static_cast<float>(S(682)), static_cast<float>(S(89)), static_cast<float>(S(222)), static_cast<float>(S(20))),
                         &sf_left, &br_muted);
        }
    } else {
        if (full_section_ == FullSection::Liked) {
            draw_pill(HIT_PLAY_ALL_LIKED, static_cast<float>(S(686)), static_cast<float>(S(54)), static_cast<float>(S(134)), static_cast<float>(S(26)), L"▶ Играть всё", true);
        } else if (!context_uri.empty() && (full_section_ == FullSection::Playlist || full_section_ == FullSection::Album)) {
            draw_pill(HIT_FULL_PLAY_CONTEXT, static_cast<float>(S(686)), static_cast<float>(S(54)), static_cast<float>(S(134)), static_cast<float>(S(26)), L"▶ Играть всё", true);
        }
        draw_pill(HIT_FULL_REFRESH_MAIN, static_cast<float>(S(826)), static_cast<float>(S(54)), static_cast<float>(S(78)), static_cast<float>(S(26)), L"Обновить", false);
    }

    // List Viewport
    float lx = static_cast<float>(S(248));
    float ly = static_cast<float>(full_section_ == FullSection::Recommendations ? S(122) : S(92));
    float lw = static_cast<float>(S(658));
    float lh = static_cast<float>(full_section_ == FullSection::Recommendations ? S(410) : S(440));
    int row_h = S(44);

    g.SetClip(Gdiplus::RectF(lx, ly, lw, lh));

    if (full_section_ == FullSection::Devices) {
        if (devs.empty()) {
            std::wstring m = main_loading ? L"Загрузка устройств..." : utf8_to_wide(status_msg.empty() ? "Нет устройств (войдите через Spotify в Настройках)" : status_msg);
            g.DrawString(m.c_str(), -1, &f_sub, Gdiplus::RectF(lx, ly, lw, lh), &sf_center, &br_muted);
        } else {
            for (int i = 0; i < static_cast<int>(devs.size()); ++i) {
                float ry = ly + static_cast<float>(i * row_h - list_scroll_);
                if (ry + row_h < ly || ry > ly + lh) continue;
                if (hover_row_ == i || devs[i].is_active) {
                    Gdiplus::SolidBrush br_d(devs[i].is_active ? rgb(30, 215, 96, 30) : rgb(30, 36, 46));
                    fill_rounded_rect(g, br_d, lx, ry + 2, lw, static_cast<float>(row_h - 4), static_cast<float>(S(6)));
                }
                std::wstring dn = utf8_to_wide(devs[i].name + (devs[i].is_active ? "  •  Активно" : ""));
                std::wstring dt = utf8_to_wide(devs[i].type + "  •  громкость " + std::to_string(devs[i].volume_percent) + "%");
                g.DrawString(dn.c_str(), -1, &f_title, Gdiplus::RectF(lx + S(12), ry + S(4), lw - S(24), static_cast<float>(S(18))), &sf_left, devs[i].is_active ? &br_green : &br_text);
                g.DrawString(dt.c_str(), -1, &f_small, Gdiplus::RectF(lx + S(12), ry + S(23), lw - S(24), static_cast<float>(S(16))), &sf_left, &br_muted);
                add_hit(HIT_ROW_DEVICE_BASE + i, lx, ry, lw, static_cast<float>(row_h), devs[i].id);
            }
        }
    } else {
        if (main_rows.empty()) {
            std::string empty_hint = "Список пуст";
            if (full_section_ == FullSection::Search) empty_hint = "Введите запрос сверху и нажмите Enter";
            else if (full_section_ == FullSection::Queue) empty_hint = "Очередь пуста";
            else if (full_section_ == FullSection::Recommendations && rec_sub_ == RecSub::Wave) {
                empty_hint = snap.track_uri.empty()
                    ? "Включите любой трек или откройте вкладку «По вашим вкусам»"
                    : "Сейчас играет плейлист. Нажмите «▶ Волна от трека» или откройте «По вашим вкусам»";
            }
            std::wstring m = main_loading ? L"Подбираем рекомендации..." : utf8_to_wide(status_msg.empty() ? empty_hint : status_msg);
            g.DrawString(m.c_str(), -1, &f_sub, Gdiplus::RectF(lx, ly, lw, lh), &sf_center, &br_muted);
        } else {
            for (int i = 0; i < static_cast<int>(main_rows.size()); ++i) {
                float ry = ly + static_cast<float>(i * row_h - list_scroll_);
                if (ry + row_h < ly || ry > ly + lh) continue;
                if (hover_row_ == i) {
                    fill_rounded_rect(g, br_hover, lx, ry + 2, lw, static_cast<float>(row_h - 4), static_cast<float>(S(6)));
                }
                const auto& item = main_rows[i];

                // Row index
                std::wstring num_w = std::to_wstring(i + 1);
                g.DrawString(num_w.c_str(), -1, &f_small, Gdiplus::RectF(lx + S(4), ry + S(12), static_cast<float>(S(28)), static_cast<float>(S(18))), &sf_center, &br_muted);

                // Title + Artist
                std::wstring t_w = utf8_to_wide(item.title.empty() ? item.uri : item.title);
                std::wstring s_w = utf8_to_wide(item.subtitle);
                g.DrawString(t_w.c_str(), -1, &f_title, Gdiplus::RectF(lx + S(36), ry + S(4), static_cast<float>(S(340)), static_cast<float>(S(18))), &sf_left, &br_text);
                g.DrawString(s_w.c_str(), -1, &f_small, Gdiplus::RectF(lx + S(36), ry + S(23), static_cast<float>(S(340)), static_cast<float>(S(16))), &sf_left, &br_muted);

                // Album / Badge
                if (!item.album.empty()) {
                    g.DrawString(utf8_to_wide(item.album).c_str(), -1, &f_small,
                                 Gdiplus::RectF(lx + S(384), ry + S(12), static_cast<float>(S(172)), static_cast<float>(S(18))),
                                 &sf_left, &br_muted);
                } else if (item.is_playlist) {
                    std::wstring badge = is_album_uri(item.uri) ? L"Открыть альбом →" : L"Открыть плейлист →";
                    g.DrawString(badge.c_str(), -1, &f_small,
                                 Gdiplus::RectF(lx + S(384), ry + S(12), static_cast<float>(S(172)), static_cast<float>(S(18))),
                                 &sf_left, &br_green);
                }

                // Duration
                if (item.duration_ms > 0) {
                    g.DrawString(utf8_to_wide(format_ms(item.duration_ms)).c_str(), -1, &f_small,
                                 Gdiplus::RectF(lx + S(564), ry + S(12), static_cast<float>(S(42)), static_cast<float>(S(18))),
                                 &sf_center, &br_muted);
                }

                if (item.is_playlist) {
                    float px = lx + lw - S(36);
                    float py = ry + S(9);
                    float ps = static_cast<float>(S(26));
                    fill_rounded_rect(g, br_surface, px, py, ps, ps, static_cast<float>(S(5)));
                    g.DrawString(L"▶", -1, &f_small, Gdiplus::RectF(px, py, ps, ps), &sf_center, &br_green);
                    add_hit(HIT_ROW_PLAY_BASE + i, px, py, ps, ps, item.uri);
                    add_hit(HIT_ROW_OPEN_BASE + i, lx, ry, lw - S(40), static_cast<float>(row_h), item.uri, item.title + "\n" + item.cover_url);
                } else {
                    bool can_queue = !item.uri.empty() && (full_section_ != FullSection::Queue);
                    if (can_queue) {
                        float qx = lx + lw - S(36);
                        float qy = ry + S(9);
                        float qs = static_cast<float>(S(26));
                        fill_rounded_rect(g, br_surface, qx, qy, qs, qs, static_cast<float>(S(5)));
                        g.DrawString(L"+", -1, &f_tab, Gdiplus::RectF(qx, qy, qs, qs), &sf_center, &br_green);
                        add_hit(HIT_ROW_QUEUE_BASE + i, qx, qy, qs, qs, item.uri);
                    }
                    add_hit(HIT_ROW_PLAY_BASE + i, lx, ry, can_queue ? (lw - S(40)) : lw, static_cast<float>(row_h), item.uri);
                }
            }

            if (has_more && (full_section_ == FullSection::Liked || full_section_ == FullSection::Playlist || full_section_ == FullSection::Album)) {
                float ry = ly + static_cast<float>(static_cast<int>(main_rows.size()) * row_h - list_scroll_);
                if (ry + row_h >= ly && ry <= ly + lh) {
                    draw_pill(HIT_FULL_LOAD_MORE, lx + lw * 0.5f - S(95), ry + S(7), static_cast<float>(S(190)), static_cast<float>(S(30)),
                              main_loading ? L"Загрузка..." : L"Загрузить ещё (+50)", false);
                }
            }
        }
    }
    g.ResetClip();

    // --- Bottom Player Bar (y = h - 82 .. h) ---
    float fy = static_cast<float>(h - S(82));
    paint_cover_box(g, static_cast<float>(S(14)), fy + S(13), static_cast<float>(S(56)));

    if (!snap.track_name.empty()) {
        g.DrawString(utf8_to_wide(snap.track_name).c_str(), -1, &f_title,
                     Gdiplus::RectF(static_cast<float>(S(80)), fy + S(17), static_cast<float>(S(175)), static_cast<float>(S(20))),
                     &sf_left, &br_text);
        std::string sub = snap.artist_name.empty() ? snap.status_text : snap.artist_name;
        g.DrawString(utf8_to_wide(sub).c_str(), -1, &f_small,
                     Gdiplus::RectF(static_cast<float>(S(80)), fy + S(39), static_cast<float>(S(175)), static_cast<float>(S(18))),
                     &sf_left, &br_muted);

        float hx = static_cast<float>(S(260));
        float hy = fy + S(27);
        float hs = static_cast<float>(S(28));
        if (hover_btn_id_ == HIT_LIKE) fill_rounded_rect(g, br_hover, hx, hy, hs, hs, static_cast<float>(S(6)));
        Gdiplus::SolidBrush br_heart(snap.is_liked == 1 ? rgb(30, 215, 96) : rgb(140, 150, 165));
        g.DrawString(snap.is_liked == 1 ? L"♥" : L"♡", -1, &f_h1, Gdiplus::RectF(hx, hy, hs, hs), &sf_center, &br_heart);
        add_hit(HIT_LIKE, hx, hy, hs, hs);
    } else {
        g.DrawString(L"Нет активного трека", -1, &f_title,
                     Gdiplus::RectF(static_cast<float>(S(80)), fy + S(20), static_cast<float>(S(195)), static_cast<float>(S(20))),
                     &sf_left, &br_muted);
        g.DrawString(utf8_to_wide(snap.status_text).c_str(), -1, &f_small,
                     Gdiplus::RectF(static_cast<float>(S(80)), fy + S(41), static_cast<float>(S(195)), static_cast<float>(S(18))),
                     &sf_left, &br_muted);
    }

    paint_transport_buttons(g, static_cast<float>(S(470)), fy + S(26), snap);
    paint_seek_bar(g, static_cast<float>(S(304)), fy + S(58), static_cast<float>(S(332)), static_cast<float>(S(36)), snap, now_tick);
    paint_volume_control(g, static_cast<float>(S(664)), static_cast<float>(S(692)), static_cast<float>(S(98)), fy + S(41), snap);

    draw_pill(HIT_TOGGLE_MODE, static_cast<float>(S(836)), fy + S(27), static_cast<float>(S(70)), static_cast<float>(S(28)), L"⤡ Мини", false);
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
                    float frac = static_cast<float>(x - it->rc.left) / static_cast<float>(it->rc.right - it->rc.left);
                    frac = std::clamp(frac, 0.0f, 1.0f);
                    drag_seek_ms_ = static_cast<int64_t>(frac * static_cast<float>(snap.duration_ms));
                    InvalidateRect(hwnd_, nullptr, FALSE);
                }
                return;
            }
            if (it->id == HIT_VOL_BAR) {
                dragging_vol_ = true;
                SetCapture(hwnd_);
                float frac = static_cast<float>(x - it->rc.left) / static_cast<float>(it->rc.right - it->rc.left);
                drag_vol_ = static_cast<int>(std::round(std::clamp(frac, 0.0f, 1.0f) * 100.0f));
                do_volume(drag_vol_);
                last_vol_send_tick_ = GetTickCount64();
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
                float frac = static_cast<float>(x - hb.rc.left) / static_cast<float>(hb.rc.right - hb.rc.left);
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
                float frac = static_cast<float>(x - hb.rc.left) / static_cast<float>(hb.rc.right - hb.rc.left);
                drag_vol_ = static_cast<int>(std::round(std::clamp(frac, 0.0f, 1.0f) * 100.0f));
                do_volume(drag_vol_);
                break;
            }
        }
        InvalidateRect(hwnd_, nullptr, FALSE);
    }
    (void)y;
}

void MainWindow::on_mouse_move(int x, int y) {
    if (dragging_seek_) {
        for (const auto& hb : hitboxes_) {
            if (hb.id == HIT_SEEK_BAR) {
                PlayerSnapshot snap = core_->soloist.snapshot();
                float frac = static_cast<float>(x - hb.rc.left) / static_cast<float>(hb.rc.right - hb.rc.left);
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
                float frac = static_cast<float>(x - hb.rc.left) / static_cast<float>(hb.rc.right - hb.rc.left);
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

    int new_hover_id = 0;
    int new_hover_row = -1;
    int new_hover_sb = -1;
    POINT pt{x, y};
    for (auto it = hitboxes_.rbegin(); it != hitboxes_.rend(); ++it) {
        if (PtInRect(&it->rc, pt)) {
            if (it->id >= HIT_ROW_PLAY_BASE && it->id < HIT_ROW_QUEUE_BASE) {
                new_hover_row = it->id - HIT_ROW_PLAY_BASE;
            } else if (it->id >= HIT_ROW_QUEUE_BASE && it->id < HIT_ROW_DEVICE_BASE) {
                new_hover_row = it->id - HIT_ROW_QUEUE_BASE;
                new_hover_id = it->id;
            } else if (it->id >= HIT_ROW_DEVICE_BASE && it->id < HIT_SIDEBAR_PL_BASE) {
                new_hover_row = it->id - HIT_ROW_DEVICE_BASE;
            } else if (it->id >= HIT_SIDEBAR_PL_BASE && it->id < HIT_ROW_OPEN_BASE) {
                new_hover_sb = it->id - HIT_SIDEBAR_PL_BASE;
            } else if (it->id >= HIT_ROW_OPEN_BASE) {
                new_hover_row = it->id - HIT_ROW_OPEN_BASE;
            } else {
                new_hover_id = it->id;
            }
            break;
        }
    }
    if (new_hover_id != hover_btn_id_ || new_hover_row != hover_row_ || new_hover_sb != hover_sidebar_row_) {
        hover_btn_id_ = new_hover_id;
        hover_row_ = new_hover_row;
        hover_sidebar_row_ = new_hover_sb;
        InvalidateRect(hwnd_, nullptr, FALSE);
    }
}

void MainWindow::on_mouse_wheel(int x, int y, int delta) {
    if (view_mode_ == ViewMode::Full) {
        if (x < S(236) && y >= S(254) && y < S(536)) {
            int count = 0;
            {
                std::lock_guard<std::mutex> lk(core_->list_mtx);
                count = static_cast<int>(core_->full_playlists.size());
            }
            int max_sb = std::max(0, count * S(34) - S(276));
            sidebar_scroll_ = std::clamp(sidebar_scroll_ + (delta > 0 ? -S(34) : S(34)), 0, max_sb);
            InvalidateRect(hwnd_, nullptr, FALSE);
            return;
        }
        int list_top = (full_section_ == FullSection::Recommendations) ? S(120) : S(90);
        int view_h = (full_section_ == FullSection::Recommendations) ? S(410) : S(440);
        if (x >= S(236) && y >= list_top && y < S(536)) {
            int count = 0;
            bool has_more = false;
            {
                std::lock_guard<std::mutex> lk(core_->list_mtx);
                has_more = core_->full_has_more;
                if (full_section_ == FullSection::Search) count = static_cast<int>(core_->search_items.size());
                else if (full_section_ == FullSection::Devices) count = static_cast<int>(core_->device_items.size());
                else if (full_section_ == FullSection::Queue) count = static_cast<int>(core_->soloist.snapshot().queue.size());
                else if (full_section_ == FullSection::Recommendations && rec_sub_ == RecSub::Wave) {
                    for (const auto& q : core_->soloist.snapshot().queue) {
                        if (q.source == "autoplay") ++count;
                    }
                } else count = static_cast<int>(core_->full_main_items.size()) + (has_more ? 1 : 0);
            }
            int max_sc = std::max(0, count * S(44) - view_h);
            list_scroll_ = std::clamp(list_scroll_ + (delta > 0 ? -S(44) : S(44)), 0, max_sc);
            InvalidateRect(hwnd_, nullptr, FALSE);
            return;
        }
    } else if (active_tab_ != DrawerTab::None && y >= S(245)) {
        int count = 0;
        {
            std::lock_guard<std::mutex> lk(core_->list_mtx);
            if (active_tab_ == DrawerTab::Search) count = static_cast<int>(core_->search_items.size());
            else if (active_tab_ == DrawerTab::Library) count = static_cast<int>(core_->lib_items.size());
            else if (active_tab_ == DrawerTab::Devices) count = static_cast<int>(core_->device_items.size());
            else if (active_tab_ == DrawerTab::Queue) count = static_cast<int>(core_->soloist.snapshot().queue.size());
        }
        int max_scroll = std::max(0, count * S(44) - S(224));
        list_scroll_ = std::clamp(list_scroll_ + (delta > 0 ? -S(36) : S(36)), 0, max_scroll);
        InvalidateRect(hwnd_, nullptr, FALSE);
        return;
    }

    PlayerSnapshot snap = core_->soloist.snapshot();
    int nv = std::clamp(snap.volume + (delta > 0 ? 5 : -5), 0, 100);
    do_volume(nv);
}

void MainWindow::on_command_hit(int id, const std::string& payload, const std::string& aux) {
    if (id == HIT_TOGGLE_MODE) {
        toggle_view_mode();
    } else if (id == HIT_PIN) {
        core_->cfg.always_on_top = !core_->cfg.always_on_top;
        save_config(core_->cfg);
        apply_topmost();
        InvalidateRect(hwnd_, nullptr, FALSE);
    } else if (id == HIT_SETTINGS || id == HIT_OPEN_SETUP_HINT) {
        if (!settings_dlg_) {
            auto core = core_;
            HWND hwnd = hwnd_;
            settings_dlg_ = std::make_unique<SettingsDialog>(core_, [this, core, hwnd](const AppConfig&, bool restart_soloist) {
                if (!core->ui_alive.load() || !IsWindow(hwnd)) return;
                apply_topmost();
                if (restart_soloist) {
                    core->soloist.restart(core->cfg);
                }
                if (core->cfg.remote_only_mode && core->api.is_signed_in()) {
                    do_poll_remote();
                }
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
        core_->soloist.restart(core_->cfg);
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
        SetFocus(ed_search_);
        InvalidateRect(hwnd_, nullptr, FALSE);
    } else if (id == HIT_FULL_NAV_REC) {
        full_section_ = FullSection::Recommendations;
        can_go_back_to_search_ = false;
        list_scroll_ = 0;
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
            auto core = core_;
            HWND hwnd = hwnd_;
            std::thread([core, hwnd]() {
                std::this_thread::sleep_for(std::chrono::milliseconds(700));
                if (!core->ui_alive.load()) return;
                core->soloist.cmd_refresh_queue();
                if (IsWindow(hwnd)) PostMessageW(hwnd, WM_APP_LIST_READY, 0, 0);
            }).detach();
        }
    } else if (id == HIT_FULL_NAV_LIKED) {
        full_section_ = FullSection::Liked;
        can_go_back_to_search_ = false;
        list_scroll_ = 0;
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
        do_load_devices();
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
        InvalidateRect(hwnd_, nullptr, FALSE);
    } else if (id == HIT_FULL_REFRESH_MAIN) {
        if (full_section_ == FullSection::Liked) do_full_load_liked(false);
        else if (full_section_ == FullSection::Recommendations) {
            if (rec_sub_ == RecSub::TasteMix) ++rec_salt_;
            do_full_load_recommendations();
        }
        else if (full_section_ == FullSection::Queue) do_load_queue();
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
    } else if (id >= HIT_SIDEBAR_PL_BASE && id < HIT_ROW_OPEN_BASE) {
        if (!payload.empty()) {
            list_scroll_ = 0;
            do_full_open_playlist(payload, aux, false, false);
        }
    } else if (id >= HIT_ROW_OPEN_BASE) {
        if (!payload.empty()) {
            list_scroll_ = 0;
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
            auto core = core_;
            HWND hwnd = hwnd_;
            std::thread([core, hwnd, payload]() {
                std::string err;
                core->api.transfer_playback(payload, true, err);
                std::this_thread::sleep_for(std::chrono::milliseconds(400));
                if (!core->ui_alive.load()) return;
                auto devs = core->api.get_devices(err);
                {
                    std::lock_guard<std::mutex> lk(core->list_mtx);
                    core->device_items = std::move(devs);
                    core->drawer_status = err;
                    core->full_status = err;
                }
                if (core->ui_alive.load() && IsWindow(hwnd)) PostMessageW(hwnd, WM_APP_LIST_READY, 0, 0);
            }).detach();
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
    active_tab_ = tab;
    apply_window_size();
    if (tab == DrawerTab::Search) {
        SetFocus(ed_search_);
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

void MainWindow::start_cover_fetch(const std::string& url) {
    uint64_t gen = ++core_->cover_req_gen;
    HWND hwnd = hwnd_;
    auto core = core_;
    std::thread([core, url, gen, hwnd]() {
        std::vector<uint8_t> bytes;
        std::string err;
        if (http_download_bytes(url, bytes, err, 10000) &&
            gen == core->cover_req_gen.load() &&
            core->ui_alive.load()) {
            {
                std::lock_guard<std::mutex> lk(core->pending_cover_mtx);
                core->pending_cover_bytes = std::move(bytes);
                core->pending_cover_url = url;
            }
            if (core->ui_alive.load() && IsWindow(hwnd)) {
                PostMessageW(hwnd, WM_APP_COVER_READY, 0, 0);
            }
        }
    }).detach();
}

void MainWindow::start_track_enrichment(const std::string& uri, bool need_meta) {
    auto core = core_;
    std::thread([core, uri, need_meta]() {
        if (core->shutting_down.load()) return;
        if (need_meta) {
            std::string artist, album, cover;
            if (core->api.fetch_current_track_meta(uri, artist, album, cover)) {
                core->soloist.set_enrichment(uri, artist, album, cover);
            }
        }
        if (core->shutting_down.load()) return;
        bool saved = core->api.check_saved_track(uri);
        core->soloist.set_liked_state(uri, saved ? 1 : 0);
    }).detach();
}

void MainWindow::do_search(const std::string& query) {
    std::string q = trim(query);
    if (q.empty()) return;
    last_search_query_ = q;
    {
        std::lock_guard<std::mutex> lk(core_->list_mtx);
        core_->drawer_loading = true;
        core_->full_loading = true;
        core_->drawer_status.clear();
        core_->full_status.clear();
        core_->full_header_title = "Поиск: " + q;
        core_->full_context_uri.clear();
        core_->full_has_more = false;
        list_scroll_ = 0;
    }
    InvalidateRect(hwnd_, nullptr, FALSE);

    auto core = core_;
    HWND hwnd = hwnd_;
    std::thread([core, hwnd, q]() {
        SearchResults sr = core->api.search(q);
        if (!core->ui_alive.load()) return;
        {
            std::lock_guard<std::mutex> lk(core->list_mtx);
            core->drawer_loading = false;
            core->full_loading = false;
            core->search_items.clear();
            if (!sr.error.empty()) {
                core->drawer_status = sr.error;
                core->full_status = sr.error;
            } else {
                for (auto& t : sr.tracks) core->search_items.push_back(std::move(t));
                for (auto& a : sr.albums) core->search_items.push_back(std::move(a));
                for (auto& p : sr.playlists) core->search_items.push_back(std::move(p));
                if (core->search_items.empty()) {
                    core->drawer_status = "Ничего не найдено";
                    core->full_status = "Ничего не найдено";
                }
            }
        }
        if (core->ui_alive.load() && IsWindow(hwnd)) PostMessageW(hwnd, WM_APP_LIST_READY, 0, 0);
    }).detach();
}

void MainWindow::do_load_queue() {
    bool ws = !core_->cfg.remote_only_mode && core_->soloist.is_ws_connected();
    if (ws) {
        core_->soloist.cmd_refresh_queue();
    }
    if (core_->api.is_signed_in() && (!ws || !core_->soloist.snapshot().is_active_device)) {
        auto core = core_;
        HWND hwnd = hwnd_;
        std::thread([core, hwnd]() {
            std::string err;
            auto q = core->api.get_queue(err);
            if (!core->ui_alive.load()) return;
            if (!q.empty()) {
                core->soloist.patch_queue(std::move(q));
            } else {
                std::lock_guard<std::mutex> lk(core->list_mtx);
                core->drawer_status = err;
                core->full_status = err;
            }
            if (core->ui_alive.load() && IsWindow(hwnd)) PostMessageW(hwnd, WM_APP_LIST_READY, 0, 0);
        }).detach();
    }
}

void MainWindow::do_load_library(LibrarySub sub) {
    {
        std::lock_guard<std::mutex> lk(core_->list_mtx);
        core_->drawer_loading = true;
        core_->drawer_status.clear();
    }
    InvalidateRect(hwnd_, nullptr, FALSE);

    auto core = core_;
    HWND hwnd = hwnd_;
    std::thread([core, hwnd, sub]() {
        std::string err;
        auto items = (sub == LibrarySub::SavedTracks)
                         ? core->api.get_saved_tracks(0, 30, err)
                         : core->api.get_playlists(0, 25, err);
        if (!core->ui_alive.load()) return;
        {
            std::lock_guard<std::mutex> lk(core->list_mtx);
            core->drawer_loading = false;
            core->lib_items = std::move(items);
            core->drawer_status = err.empty() ? (core->lib_items.empty() ? "Список пуст" : "") : err;
        }
        if (core->ui_alive.load() && IsWindow(hwnd)) PostMessageW(hwnd, WM_APP_LIST_READY, 0, 0);
    }).detach();
}

void MainWindow::do_load_devices() {
    {
        std::lock_guard<std::mutex> lk(core_->list_mtx);
        core_->drawer_loading = true;
        core_->full_loading = true;
        core_->drawer_status.clear();
        core_->full_status.clear();
    }
    InvalidateRect(hwnd_, nullptr, FALSE);

    auto core = core_;
    HWND hwnd = hwnd_;
    std::thread([core, hwnd]() {
        std::string err;
        auto devs = core->api.get_devices(err);
        if (!core->ui_alive.load()) return;
        {
            std::lock_guard<std::mutex> lk(core->list_mtx);
            core->drawer_loading = false;
            core->full_loading = false;
            core->device_items = std::move(devs);
            core->drawer_status = err;
            core->full_status = err;
        }
        if (core->ui_alive.load() && IsWindow(hwnd)) PostMessageW(hwnd, WM_APP_LIST_READY, 0, 0);
    }).detach();
}

void MainWindow::do_full_load_playlists() {
    {
        std::lock_guard<std::mutex> lk(core_->list_mtx);
        core_->full_playlists_loading = true;
    }
    InvalidateRect(hwnd_, nullptr, FALSE);

    uint64_t gen = core_->full_req_gen.load();
    auto core = core_;
    HWND hwnd = hwnd_;
    std::thread([core, hwnd, gen]() {
        std::string err;
        auto pls = core->api.get_playlists(0, 50, err);
        if (!core->ui_alive.load() || gen != core->full_req_gen.load()) return;
        {
            std::lock_guard<std::mutex> lk(core->list_mtx);
            core->full_playlists_loading = false;
            core->full_playlists = std::move(pls);
        }
        if (core->ui_alive.load() && IsWindow(hwnd)) PostMessageW(hwnd, WM_APP_LIST_READY, 0, 0);
    }).detach();
}

void MainWindow::do_full_load_liked(bool append) {
    int offset = 0;
    {
        std::lock_guard<std::mutex> lk(core_->list_mtx);
        if (!append) {
            core_->full_main_items.clear();
            core_->full_next_offset = 0;
            core_->full_has_more = false;
        } else {
            offset = core_->full_next_offset;
        }
        core_->full_loading = true;
        core_->full_header_title = "Любимые треки";
        core_->full_context_uri.clear();
        core_->full_status.clear();
    }
    InvalidateRect(hwnd_, nullptr, FALSE);

    uint64_t gen = core_->full_req_gen.load();
    auto core = core_;
    HWND hwnd = hwnd_;
    std::thread([core, hwnd, gen, offset, append]() {
        std::string err;
        bool more = false;
        auto items = core->api.get_saved_tracks(offset, 50, err, &more);
        if (!core->ui_alive.load() || gen != core->full_req_gen.load()) return;
        {
            std::lock_guard<std::mutex> lk(core->list_mtx);
            core->full_loading = false;
            if (err.empty()) {
                if (!append) core->full_main_items = std::move(items);
                else {
                    for (auto& it : items) core->full_main_items.push_back(std::move(it));
                }
                core->full_next_offset = offset + 50;
                core->full_has_more = more;
            } else {
                core->full_status = err;
            }
        }
        if (core->ui_alive.load() && IsWindow(hwnd)) PostMessageW(hwnd, WM_APP_LIST_READY, 0, 0);
    }).detach();
}

void MainWindow::do_full_load_recommendations() {
    {
        std::lock_guard<std::mutex> lk(core_->list_mtx);
        core_->full_main_items.clear();
        core_->full_has_more = false;
        core_->full_next_offset = 0;
        core_->full_context_uri.clear();
        core_->full_header_title = "Рекомендации";
        core_->full_status.clear();
        core_->full_loading = (rec_sub_ != RecSub::Wave);
    }
    InvalidateRect(hwnd_, nullptr, FALSE);

    if (rec_sub_ == RecSub::Wave) {
        if (!core_->cfg.remote_only_mode && core_->soloist.is_ws_connected()) {
            core_->soloist.cmd_refresh_queue();
        }
        return;
    }

    uint64_t gen = core_->full_req_gen.load();
    RecSub sub = rec_sub_;
    uint32_t salt = rec_salt_;
    std::string cur_artist = core_->soloist.snapshot().artist_name;
    auto core = core_;
    HWND hwnd = hwnd_;

    std::thread([core, hwnd, gen, sub, salt, cur_artist]() {
        std::vector<TrackItem> out;
        std::string status;
        std::string err;

        if (sub == RecSub::TasteMix) {
            out = core->api.build_taste_recommendations(cur_artist, salt, status, err);
            if (!err.empty()) status = err;
        } else {
            std::string e1, e2;
            auto top = core->api.get_top_tracks(25, e1);
            auto rec = core->api.get_recently_played(20, e2);
            for (auto& t : top) out.push_back(std::move(t));
            for (auto& r : rec) {
                bool dup = false;
                for (const auto& ex : out) {
                    if (ex.uri == r.uri) { dup = true; break; }
                }
                if (!dup) out.push_back(std::move(r));
            }
            if (out.empty()) {
                if (e1 == "SCOPE_MISSING" || e2 == "SCOPE_MISSING") {
                    status = "Нажмите «Выйти» и снова «Войти через Spotify» в Настройках (⚙) для Топа/Истории";
                } else {
                    status = !e1.empty() ? e1 : (!e2.empty() ? e2 : "Пока нет истории прослушиваний");
                }
            } else {
                status = "Ваш топ и недавние треки";
            }
        }

        if (!core->ui_alive.load() || gen != core->full_req_gen.load()) return;
        {
            std::lock_guard<std::mutex> lk(core->list_mtx);
            core->full_loading = false;
            core->full_main_items = std::move(out);
            core->full_status = std::move(status);
        }
        if (core->ui_alive.load() && IsWindow(hwnd)) PostMessageW(hwnd, WM_APP_LIST_READY, 0, 0);
    }).detach();
}

void MainWindow::do_full_open_playlist(const std::string& uri, const std::string& title, bool append, bool from_search) {
    full_section_ = FullSection::Playlist;
    can_go_back_to_search_ = from_search;
    int offset = 0;
    {
        std::lock_guard<std::mutex> lk(core_->list_mtx);
        if (!append) {
            core_->full_main_items.clear();
            core_->full_next_offset = 0;
            core_->full_has_more = false;
        } else {
            offset = core_->full_next_offset;
        }
        core_->full_loading = true;
        core_->full_header_title = title.empty() ? "Плейлист" : title;
        core_->full_context_uri = uri;
        core_->full_status.clear();
    }
    InvalidateRect(hwnd_, nullptr, FALSE);

    uint64_t gen = core_->full_req_gen.load();
    auto core = core_;
    HWND hwnd = hwnd_;
    std::thread([core, hwnd, gen, uri, offset, append]() {
        std::string err;
        PagedTracks page = core->api.get_playlist_items(uri, offset, 50, err);
        if (!core->ui_alive.load() || gen != core->full_req_gen.load()) return;
        {
            std::lock_guard<std::mutex> lk(core->list_mtx);
            core->full_loading = false;
            if (err.empty()) {
                if (!append) core->full_main_items = std::move(page.items);
                else {
                    for (auto& it : page.items) core->full_main_items.push_back(std::move(it));
                }
                core->full_next_offset = offset + 50;
                core->full_has_more = page.has_more;
            } else {
                core->full_status = err;
            }
        }
        if (core->ui_alive.load() && IsWindow(hwnd)) PostMessageW(hwnd, WM_APP_LIST_READY, 0, 0);
    }).detach();
}

void MainWindow::do_full_open_album(const std::string& uri, const std::string& title, const std::string& cover_url, bool append, bool from_search) {
    full_section_ = FullSection::Album;
    can_go_back_to_search_ = from_search;
    active_album_cover_ = cover_url;
    int offset = 0;
    {
        std::lock_guard<std::mutex> lk(core_->list_mtx);
        if (!append) {
            core_->full_main_items.clear();
            core_->full_next_offset = 0;
            core_->full_has_more = false;
        } else {
            offset = core_->full_next_offset;
        }
        core_->full_loading = true;
        core_->full_header_title = title.empty() ? "Альбом" : title;
        core_->full_context_uri = uri;
        core_->full_status.clear();
    }
    InvalidateRect(hwnd_, nullptr, FALSE);

    uint64_t gen = core_->full_req_gen.load();
    auto core = core_;
    HWND hwnd = hwnd_;
    std::thread([core, hwnd, gen, uri, title, cover_url, offset, append]() {
        std::string err;
        PagedTracks page = core->api.get_album_tracks(uri, title, cover_url, offset, 50, err);
        if (!core->ui_alive.load() || gen != core->full_req_gen.load()) return;
        {
            std::lock_guard<std::mutex> lk(core->list_mtx);
            core->full_loading = false;
            if (err.empty()) {
                if (!append) core->full_main_items = std::move(page.items);
                else {
                    for (auto& it : page.items) core->full_main_items.push_back(std::move(it));
                }
                core->full_next_offset = offset + 50;
                core->full_has_more = page.has_more;
            } else {
                core->full_status = err;
            }
        }
        if (core->ui_alive.load() && IsWindow(hwnd)) PostMessageW(hwnd, WM_APP_LIST_READY, 0, 0);
    }).detach();
}

void MainWindow::do_activate_this_pc() {
    auto core = core_;
    HWND hwnd = hwnd_;
    std::thread([core, hwnd]() {
        bool ok = core->soloist.run_ctl_command("activate");
        if (!ok && core->api.is_signed_in()) {
            std::string err;
            auto devs = core->api.get_devices(err);
            for (const auto& d : devs) {
                if (d.name == core->cfg.device_name) {
                    core->api.transfer_playback(d.id, true, err);
                    break;
                }
            }
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(400));
        if (!core->ui_alive.load()) return;
        std::string err;
        auto devs = core->api.get_devices(err);
        {
            std::lock_guard<std::mutex> lk(core->list_mtx);
            core->device_items = std::move(devs);
            core->drawer_status = err;
            core->full_status = err;
        }
        if (core->ui_alive.load() && IsWindow(hwnd)) PostMessageW(hwnd, WM_APP_LIST_READY, 0, 0);
    }).detach();
}

void MainWindow::do_toggle_play() {
    PlayerSnapshot snap = core_->soloist.snapshot();
    if (!core_->cfg.remote_only_mode && core_->soloist.is_ws_connected()) {
        if (snap.playing) core_->soloist.cmd_pause();
        else core_->soloist.cmd_play();
    } else if (core_->api.is_signed_in()) {
        auto core = core_;
        std::thread([core, playing = snap.playing]() {
            std::string err;
            if (playing) core->api.remote_pause(err);
            else core->api.remote_play(err);
            PlayerSnapshot remote;
            if (!core->shutting_down.load() && core->api.fetch_player_state(remote, err)) {
                core->soloist.patch_remote_state(remote);
            }
        }).detach();
    }
}

void MainWindow::do_next() {
    if (!core_->cfg.remote_only_mode && core_->soloist.is_ws_connected()) {
        core_->soloist.cmd_next();
    } else if (core_->api.is_signed_in()) {
        auto core = core_;
        std::thread([core]() {
            std::string err;
            core->api.remote_next(err);
            std::this_thread::sleep_for(std::chrono::milliseconds(250));
            PlayerSnapshot remote;
            if (!core->shutting_down.load() && core->api.fetch_player_state(remote, err)) {
                core->soloist.patch_remote_state(remote);
            }
        }).detach();
    }
}

void MainWindow::do_prev() {
    if (!core_->cfg.remote_only_mode && core_->soloist.is_ws_connected()) {
        core_->soloist.cmd_prev();
    } else if (core_->api.is_signed_in()) {
        auto core = core_;
        std::thread([core]() {
            std::string err;
            core->api.remote_prev(err);
            std::this_thread::sleep_for(std::chrono::milliseconds(250));
            PlayerSnapshot remote;
            if (!core->shutting_down.load() && core->api.fetch_player_state(remote, err)) {
                core->soloist.patch_remote_state(remote);
            }
        }).detach();
    }
}

void MainWindow::do_seek(int64_t ms) {
    if (!core_->cfg.remote_only_mode && core_->soloist.is_ws_connected()) {
        core_->soloist.cmd_seek(ms);
    } else if (core_->api.is_signed_in()) {
        auto core = core_;
        std::thread([core, ms]() {
            std::string err;
            core->api.remote_seek(ms, err);
        }).detach();
    }
}

void MainWindow::do_volume(int vol) {
    if (!core_->cfg.remote_only_mode && core_->soloist.is_ws_connected()) {
        core_->soloist.cmd_set_volume(vol);
    } else if (core_->api.is_signed_in()) {
        auto core = core_;
        std::thread([core, vol]() {
            std::string err;
            core->api.remote_volume(vol, err);
        }).detach();
    }
}

void MainWindow::do_shuffle() {
    PlayerSnapshot snap = core_->soloist.snapshot();
    bool target = !snap.shuffle;
    if (!core_->cfg.remote_only_mode && core_->soloist.is_ws_connected()) {
        core_->soloist.cmd_set_shuffle(target);
    } else if (core_->api.is_signed_in()) {
        auto core = core_;
        std::thread([core, target]() {
            std::string err;
            core->api.remote_shuffle(target, err);
            PlayerSnapshot remote;
            if (!core->shutting_down.load() && core->api.fetch_player_state(remote, err)) {
                core->soloist.patch_remote_state(remote);
            }
        }).detach();
    }
}

void MainWindow::do_repeat() {
    PlayerSnapshot snap = core_->soloist.snapshot();
    std::string next_mode = "context";
    if (snap.repeat_mode == "context") next_mode = "track";
    else if (snap.repeat_mode == "track") next_mode = "off";

    if (!core_->cfg.remote_only_mode && core_->soloist.is_ws_connected()) {
        core_->soloist.cmd_set_repeat(next_mode);
    } else if (core_->api.is_signed_in()) {
        auto core = core_;
        std::thread([core, next_mode]() {
            std::string err;
            core->api.remote_repeat(next_mode, err);
            PlayerSnapshot remote;
            if (!core->shutting_down.load() && core->api.fetch_player_state(remote, err)) {
                core->soloist.patch_remote_state(remote);
            }
        }).detach();
    }
}

void MainWindow::do_toggle_like() {
    PlayerSnapshot snap = core_->soloist.snapshot();
    if (snap.track_uri.empty() || !core_->api.is_signed_in()) return;
    bool target = (snap.is_liked != 1);
    auto core = core_;
    std::thread([core, uri = snap.track_uri, target]() {
        std::string err;
        if (core->api.set_saved_track(uri, target, err)) {
            core->soloist.set_liked_state(uri, target ? 1 : 0);
        }
    }).detach();
}

void MainWindow::do_play_uri(const std::string& uri) {
    if (!core_->cfg.remote_only_mode && core_->soloist.is_ws_connected()) {
        core_->soloist.cmd_play(uri);
        return;
    }
    if (core_->api.is_signed_in()) {
        auto core = core_;
        std::thread([core, uri]() {
            std::string err;
            core->api.play_uri(uri, {}, err);
            std::this_thread::sleep_for(std::chrono::milliseconds(300));
            PlayerSnapshot remote;
            if (!core->shutting_down.load() && core->api.fetch_player_state(remote, err)) {
                core->soloist.patch_remote_state(remote);
            }
        }).detach();
    }
}

namespace {
void run_play_uris_batch_async(std::shared_ptr<SharedCore> core, HWND hwnd, std::vector<std::string> uris, int offset_pos) {
    if (uris.empty()) return;
    if (offset_pos < 0 || offset_pos >= static_cast<int>(uris.size())) offset_pos = 0;

    if (!core->cfg.remote_only_mode && core->soloist.is_ws_connected() && !core->soloist.snapshot().is_active_device) {
        core->soloist.run_ctl_command("activate");
        std::this_thread::sleep_for(std::chrono::milliseconds(250));
    }

    std::string err;
    bool ok = core->api.play_uris(uris, offset_pos, core->cfg.device_name, err);
    if (!ok && !core->cfg.remote_only_mode && core->soloist.is_ws_connected()) {
        core->soloist.cmd_play(uris[static_cast<size_t>(offset_pos)]);
        std::this_thread::sleep_for(std::chrono::milliseconds(250));
        for (size_t i = static_cast<size_t>(offset_pos + 1); i < uris.size() && i < static_cast<size_t>(offset_pos + 25); ++i) {
            core->soloist.cmd_add_to_queue(uris[i]);
        }
    }

    std::this_thread::sleep_for(std::chrono::milliseconds(500));
    if (core->shutting_down.load()) return;
    if (!core->cfg.remote_only_mode && core->soloist.is_ws_connected()) {
        core->soloist.cmd_refresh_queue();
    } else {
        PlayerSnapshot remote;
        if (core->api.fetch_player_state(remote, err)) {
            core->soloist.patch_remote_state(remote);
        }
    }
    if (core->ui_alive.load() && IsWindow(hwnd)) PostMessageW(hwnd, WM_APP_LIST_READY, 0, 0);
}
} // namespace

void MainWindow::do_play_uris_batch(std::vector<std::string> uris, int offset_pos) {
    if (uris.empty()) return;
    if (offset_pos < 0 || offset_pos >= static_cast<int>(uris.size())) offset_pos = 0;

    if (!core_->api.is_signed_in()) {
        do_play_uri(uris[static_cast<size_t>(offset_pos)]);
        return;
    }

    auto core = core_;
    HWND hwnd = hwnd_;
    std::thread([core, hwnd, uris = std::move(uris), offset_pos]() mutable {
        run_play_uris_batch_async(core, hwnd, std::move(uris), offset_pos);
    }).detach();
}

void MainWindow::do_play_all_liked() {
    if (!core_->api.is_signed_in()) return;

    std::vector<std::string> cached_uris;
    {
        std::lock_guard<std::mutex> lk(core_->list_mtx);
        const auto& src = (view_mode_ == ViewMode::Full) ? core_->full_main_items : core_->lib_items;
        for (const auto& it : src) {
            if (!it.is_playlist && !it.uri.empty() && it.uri.find(":track:") != std::string::npos) {
                cached_uris.push_back(it.uri);
                if (cached_uris.size() >= 100) break;
            }
        }
    }

    auto pick_start = [](const std::shared_ptr<SharedCore>& core, size_t count) -> int {
        if (count <= 1 || !core->soloist.snapshot().shuffle) return 0;
        return static_cast<int>(GetTickCount64() % count);
    };

    if (cached_uris.size() >= 50) {
        if (cached_uris.size() < 100) {
            auto core = core_;
            HWND hwnd = hwnd_;
            std::thread([core, hwnd, cached = std::move(cached_uris), pick_start]() mutable {
                std::string err;
                auto page2 = core->api.get_saved_tracks(static_cast<int>(cached.size()), 50, err);
                for (const auto& it : page2) {
                    if (!it.uri.empty() && cached.size() < 100) cached.push_back(it.uri);
                }
                if (core->shutting_down.load() || cached.empty()) return;
                int start = pick_start(core, cached.size());
                run_play_uris_batch_async(core, hwnd, std::move(cached), start);
            }).detach();
            return;
        }
        int start = pick_start(core_, cached_uris.size());
        do_play_uris_batch(std::move(cached_uris), start);
        return;
    }

    auto core = core_;
    HWND hwnd = hwnd_;
    std::thread([core, hwnd, pick_start]() {
        std::string err;
        std::vector<std::string> uris;
        bool more = false;
        auto p1 = core->api.get_saved_tracks(0, 50, err, &more);
        for (const auto& it : p1) {
            if (!it.uri.empty()) uris.push_back(it.uri);
        }
        if (more && uris.size() < 100) {
            auto p2 = core->api.get_saved_tracks(50, 50, err);
            for (const auto& it : p2) {
                if (!it.uri.empty() && uris.size() < 100) uris.push_back(it.uri);
            }
        }
        if (core->shutting_down.load() || uris.empty()) return;
        int start = pick_start(core, uris.size());
        run_play_uris_batch_async(core, hwnd, std::move(uris), start);
    }).detach();
}

void MainWindow::do_play_row(int row_index, const std::string& uri) {
    if (uri.find(":track:") == std::string::npos) {
        do_play_uri(uri);
        return;
    }

    bool use_context = false;
    std::string ctx_uri;
    std::vector<std::string> list_uris;
    int offset_in_list = 0;

    {
        std::lock_guard<std::mutex> lk(core_->list_mtx);
        if (view_mode_ == ViewMode::Full &&
            (full_section_ == FullSection::Playlist || full_section_ == FullSection::Album) &&
            !core_->full_context_uri.empty()) {
            use_context = true;
            ctx_uri = core_->full_context_uri;
        } else {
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
        std::thread([core, ctx_uri, uri]() {
            if (!core->cfg.remote_only_mode && core->soloist.is_ws_connected() && !core->soloist.snapshot().is_active_device) {
                core->soloist.run_ctl_command("activate");
                std::this_thread::sleep_for(std::chrono::milliseconds(250));
            }
            std::string err;
            if (!core->api.play_in_context(ctx_uri, uri, core->cfg.device_name, err)) {
                if (!core->cfg.remote_only_mode && core->soloist.is_ws_connected()) {
                    core->soloist.cmd_play(uri);
                }
            }
            std::this_thread::sleep_for(std::chrono::milliseconds(400));
            if (!core->shutting_down.load()) {
                if (!core->cfg.remote_only_mode && core->soloist.is_ws_connected()) {
                    core->soloist.cmd_refresh_queue();
                } else {
                    PlayerSnapshot remote;
                    if (core->api.fetch_player_state(remote, err)) {
                        core->soloist.patch_remote_state(remote);
                    }
                }
            }
        }).detach();
        return;
    }

    if (list_uris.size() > 1) {
        do_play_uris_batch(std::move(list_uris), offset_in_list);
        return;
    }

    do_play_uri(uri);
}

void MainWindow::do_queue_uri(const std::string& uri) {
    if (!core_->cfg.remote_only_mode && core_->soloist.is_ws_connected()) {
        core_->soloist.cmd_add_to_queue(uri);
        core_->soloist.cmd_refresh_queue();
        return;
    }
    if (core_->api.is_signed_in()) {
        auto core = core_;
        std::thread([core, uri]() {
            std::string err;
            core->api.add_to_queue(uri, err);
        }).detach();
    }
}

void MainWindow::do_poll_remote() {
    uint64_t now = GetTickCount64();
    if (now - last_remote_poll_tick_ < 800) return;
    last_remote_poll_tick_ = now;
    auto core = core_;
    std::thread([core]() {
        PlayerSnapshot remote;
        std::string err;
        if (!core->shutting_down.load() && core->api.fetch_player_state(remote, err)) {
            core->soloist.patch_remote_state(remote);
        }
    }).detach();
}

} // namespace sl
