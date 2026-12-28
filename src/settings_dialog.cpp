#include "settings_dialog.hpp"
#include "soloist_manager.hpp"
#include "utf8.hpp"
#include <commctrl.h>
#include <commdlg.h>
#include <dwmapi.h>
#include <shellapi.h>
#include <algorithm>
#include <utility>

#ifndef DWMWA_USE_IMMERSIVE_DARK_MODE
#define DWMWA_USE_IMMERSIVE_DARK_MODE 20
#endif

namespace sl {

namespace {
constexpr int IDC_ED_SOLOIST_PATH = 2001;
constexpr int IDC_BTN_BROWSE = 2002;
constexpr int IDC_BTN_DOWNLOAD = 2003;
constexpr int IDC_ED_SOLOIST_KEY = 2004;
constexpr int IDC_ED_DEVICE = 2005;
constexpr int IDC_ED_CLIENT_ID = 2006;
constexpr int IDC_BTN_OAUTH = 2007;
constexpr int IDC_BTN_DASHBOARD = 2008;
constexpr int IDC_BTN_LOCAL = 2009;
constexpr int IDC_CHK_TOPMOST = 2010;
constexpr int IDC_CHK_TRAY = 2011;
constexpr int IDC_CHK_TRIM = 2012;
constexpr int IDC_BTN_SAVE = 2013;
constexpr int IDC_BTN_COPY_URI = 2015;
constexpr int IDC_CHK_AUTOSTART = 2016;
constexpr int IDC_CHK_MEDIA_KEYS = 2017;
constexpr int IDC_BTN_RESET_HOTKEYS = 2018;
constexpr int IDC_CHK_VISUALIZER = 2019;
constexpr int IDC_BTN_HK_BASE = 2020; // 2020..2025

constexpr int IDC_BTN_REMOTE = 2026;
constexpr int IDC_BTN_PAGE = 2030;  // Connection, appearance, shortcuts
constexpr int IDC_BTN_THEME = 2040; // 2040..2043
constexpr int IDC_BTN_STYLE = 2050; // 2050..2052
constexpr int IDC_CHK_REMEMBER = 2060;
constexpr int IDC_BTN_CLEAR_HISTORY = 2061;
constexpr int IDC_BTN_SETUP_HELP = 2062;
constexpr UINT_PTR TIMER_PENDING = 1;
constexpr int kWidth = 536, kHeight = 444;

constexpr const wchar_t* kHotkeyLabels[6] = {
    L"Пауза или воспроизведение",
    L"Следующий трек",
    L"Предыдущий трек",
    L"Быстрый поиск",
    L"Мини / Полный вид",
    L"Лайк трека"
};

bool checked(HWND control) {
    return SendMessageW(control, BM_GETCHECK, 0, 0) == BST_CHECKED;
}
} // namespace

SettingsDialog::SettingsDialog(std::shared_ptr<SharedCore> core, SaveCallback on_save)
    : core_(std::move(core)), on_save_(std::move(on_save)) {}

SettingsDialog::~SettingsDialog() {
    cancel_pending();
    if (is_open()) DestroyWindow(hwnd_);
}

void SettingsDialog::cancel_pending() {
    if (oauth_) oauth_->cancelled.store(true);
}

void SettingsDialog::release_controls() {
    // WM_NCDESTROY runs after the child windows stop using our GDI objects.
    for (auto& controls : groups_) controls.clear();
    if (br_bg_) DeleteObject(std::exchange(br_bg_, nullptr));
    if (br_edit_) DeleteObject(std::exchange(br_edit_, nullptr));
    if (font_normal_) DeleteObject(std::exchange(font_normal_, nullptr));
    if (font_bold_) DeleteObject(std::exchange(font_bold_, nullptr));
    if (font_small_) DeleteObject(std::exchange(font_small_, nullptr));
}

void SettingsDialog::show(HWND parent) {
    if (hwnd_ && IsWindow(hwnd_)) {
        ShowWindow(hwnd_, SW_SHOW);
        SetForegroundWindow(hwnd_);
        return;
    }

    static bool registered = false;
    if (!registered) {
        WNDCLASSEXW wc{};
        wc.cbSize = sizeof(wc);
        wc.lpfnWndProc = SettingsDialog::WndProc;
        wc.hInstance = GetModuleHandleW(nullptr);
        wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
        wc.lpszClassName = L"SpotiLiteSettingsClass";
        RegisterClassExW(&wc);
        registered = true;
    }

    RECT pr{};
    GetWindowRect(parent, &pr);
    MONITORINFO mi{};
    mi.cbSize = sizeof(mi);
    if (!GetMonitorInfoW(MonitorFromWindow(parent, MONITOR_DEFAULTTONEAREST), &mi)) {
        SystemParametersInfoW(SPI_GETWORKAREA, 0, &mi.rcWork, 0);
    }
    RECT work = mi.rcWork;
    constexpr DWORD style = WS_OVERLAPPED | WS_CAPTION | WS_SYSMENU | WS_CLIPCHILDREN;
    RECT frame{};
    AdjustWindowRectEx(&frame, style, FALSE, WS_EX_TOPMOST);
    int frame_w = frame.right - frame.left, frame_h = frame.bottom - frame.top;
    HDC dc = GetDC(parent);
    int display_dpi = dc ? GetDeviceCaps(dc, LOGPIXELSX) : 96;
    if (dc) ReleaseDC(parent, dc);
    int fit_w = (work.right - work.left - frame_w) * 96 / kWidth;
    int fit_h = (work.bottom - work.top - frame_h) * 96 / kHeight;
    dpi_ = std::max(72, std::min({display_dpi, fit_w, fit_h}));
    int w = scale(kWidth) + frame_w;
    int h = scale(kHeight) + frame_h;
    int x = std::clamp(pr.left + (pr.right - pr.left - w) / 2, work.left, std::max(work.left, work.right - w));
    int y = std::clamp(pr.top + (pr.bottom - pr.top - h) / 2, work.top, std::max(work.top, work.bottom - h));

    hwnd_ = CreateWindowExW(
        WS_EX_TOPMOST,
        L"SpotiLiteSettingsClass",
        L"Настройки SpotiLite",
        style,
        x, y, w, h,
        parent, nullptr, GetModuleHandleW(nullptr), this);

    if (!hwnd_) return;
    BOOL dark = TRUE;
    DwmSetWindowAttribute(hwnd_, DWMWA_USE_IMMERSIVE_DARK_MODE, &dark, sizeof(dark));
    ShowWindow(hwnd_, SW_SHOW);
    UpdateWindow(hwnd_);
}

LRESULT CALLBACK SettingsDialog::WndProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam) {
    SettingsDialog* self = nullptr;
    if (msg == WM_NCCREATE) {
        auto* cs = reinterpret_cast<CREATESTRUCTW*>(lParam);
        self = reinterpret_cast<SettingsDialog*>(cs->lpCreateParams);
        SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(self));
        self->hwnd_ = hwnd;
    } else {
        self = reinterpret_cast<SettingsDialog*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
    }
    if (self) return self->handle_msg(msg, wParam, lParam);
    return DefWindowProcW(hwnd, msg, wParam, lParam);
}

LRESULT CALLBACK SettingsDialog::HotkeyBtnSubclassProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam, UINT_PTR, DWORD_PTR dwRefData) {
    auto* self = reinterpret_cast<SettingsDialog*>(dwRefData);
    int idx = GetDlgCtrlID(hwnd) - IDC_BTN_HK_BASE;
    if (self && idx >= 0 && idx < 6) {
        if (msg == WM_GETDLGCODE && self->capturing_hk_idx_ == idx) {
            return DLGC_WANTALLKEYS;
        }
        if ((msg == WM_KEYDOWN || msg == WM_SYSKEYDOWN) && self->capturing_hk_idx_ == idx) {
            UINT vk = static_cast<UINT>(wParam);
            if (vk == VK_CONTROL || vk == VK_SHIFT || vk == VK_MENU || vk == VK_LWIN || vk == VK_RWIN) {
                return 0;
            }
            if (vk == VK_ESCAPE) {
                self->capturing_hk_idx_ = -1;
                self->update_hotkey_buttons();
                return 0;
            }
            if (vk == VK_BACK || vk == VK_DELETE) {
                self->hotkey_specs_[idx].clear();
                self->capturing_hk_idx_ = -1;
                self->update_hotkey_buttons();
                return 0;
            }
            UINT mods = 0;
            if (GetKeyState(VK_CONTROL) & 0x8000) mods |= MOD_CONTROL;
            if (GetKeyState(VK_MENU) & 0x8000) mods |= MOD_ALT;
            if (GetKeyState(VK_SHIFT) & 0x8000) mods |= MOD_SHIFT;
            if ((GetKeyState(VK_LWIN) | GetKeyState(VK_RWIN)) & 0x8000) mods |= MOD_WIN;
            std::string spec = format_hotkey_spec(mods, vk);
            if (!spec.empty()) {
                self->hotkey_specs_[idx] = spec;
                self->capturing_hk_idx_ = -1;
                self->update_hotkey_buttons();
            }
            return 0;
        }
        if (msg == WM_KILLFOCUS && self->capturing_hk_idx_ == idx) {
            self->capturing_hk_idx_ = -1;
            self->update_hotkey_buttons();
        }
    }
    return DefSubclassProc(hwnd, msg, wParam, lParam);
}

void SettingsDialog::create_controls(HWND hwnd) {
    br_bg_ = CreateSolidBrush(RGB(20, 22, 26));
    br_edit_ = CreateSolidBrush(RGB(27, 30, 36));
    auto make_font = [&](int height, int weight) {
        return CreateFontW(-scale(height), 0, 0, 0, weight, FALSE, FALSE, FALSE, DEFAULT_CHARSET,
                           OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY, DEFAULT_PITCH, L"Segoe UI");
    };
    font_normal_ = make_font(14, FW_NORMAL);
    font_bold_ = make_font(15, FW_SEMIBOLD);
    font_small_ = make_font(13, FW_NORMAL);

    Page group = PageCount; // always-visible navigation and footer
    auto make = [&](const wchar_t* type, const wchar_t* text, int x, int y, int w, int h, int id,
                    DWORD flags, HFONT font, DWORD ex = 0) {
        HWND c = CreateWindowExW(ex, type, text, WS_CHILD | flags, scale(x), scale(y), scale(w), scale(h),
                                 hwnd, reinterpret_cast<HMENU>(static_cast<intptr_t>(id)), nullptr, nullptr);
        SendMessageW(c, WM_SETFONT, reinterpret_cast<WPARAM>(font), FALSE);
        if (group != PageCount) groups_[group].push_back(c);
        else ShowWindow(c, SW_SHOWNA);
        return c;
    };
    auto label = [&](const wchar_t* text, int x, int y, int w, int h, HFONT font) {
        return make(L"STATIC", text, x, y, w, h, 0, SS_NOPREFIX, font);
    };
    auto edit = [&](const std::wstring& text, int x, int y, int w, int id, DWORD flags = 0) {
        return make(L"EDIT", text.c_str(), x, y, w, 26, id, WS_TABSTOP | ES_AUTOHSCROLL | flags,
                    font_normal_, WS_EX_CLIENTEDGE);
    };
    auto button = [&](const wchar_t* text, int x, int y, int w, int h, int id) {
        return make(L"BUTTON", text, x, y, w, h, id, WS_TABSTOP | BS_OWNERDRAW, font_normal_);
    };
    auto checkbox = [&](const wchar_t* text, int y, int id, bool value) {
        HWND c = make(L"BUTTON", text, 20, y, 496, 22, id, WS_TABSTOP | BS_AUTOCHECKBOX, font_normal_);
        SendMessageW(c, BM_SETCHECK, value ? BST_CHECKED : BST_UNCHECKED, 0);
        using SetThemeFn = HRESULT(WINAPI*)(HWND, LPCWSTR, LPCWSTR);
        static auto set_theme = reinterpret_cast<SetThemeFn>(
            reinterpret_cast<void*>(GetProcAddress(LoadLibraryW(L"uxtheme.dll"), "SetWindowTheme")));
        if (set_theme) set_theme(c, L"", L"");
        return c;
    };

    const auto& cfg = core_->cfg;
    remote_ = cfg.remote_only_mode;
    theme_ = cfg.theme;
    viz_style_ = cfg.viz_style;
    clear_history_ = false;
    button(L"Подключение", 20, 14, 160, 32, IDC_BTN_PAGE + Connection);
    button(L"Интерфейс", 188, 14, 160, 32, IDC_BTN_PAGE + Appearance);
    button(L"Горячие клавиши", 356, 14, 160, 32, IDC_BTN_PAGE + Shortcuts);

    group = Connection;
    label(L"1. Где слушать музыку?", 20, 65, 300, 22, font_bold_);
    button(L"Открыть Dashboard", 348, 60, 168, 28, IDC_BTN_DASHBOARD);
    button(L"На этом ПК через Soloist", 20, 96, 244, 32, IDC_BTN_LOCAL);
    button(L"Пульт Spotify Connect", 272, 96, 244, 32, IDC_BTN_REMOTE);

    group = LocalOnly;
    label(L"Установите Soloist и вставьте ключ из Dashboard. После сохранения выберите это устройство в Spotify.",
          20, 134, 496, 40, font_small_);
    std::wstring path = cfg.soloist_path.empty() ? get_default_soloist_exe() : utf8_to_wide(cfg.soloist_path);
    ed_soloist_path_ = edit(path, 20, 176, 398, IDC_ED_SOLOIST_PATH);
    button(L"Обзор…", 426, 176, 90, 26, IDC_BTN_BROWSE);
    btn_download_ = button(L"Скачать или обновить Soloist", 20, 210, 244, 26, IDC_BTN_DOWNLOAD);
    lbl_dl_status_ = label(GetFileAttributesW(path.c_str()) != INVALID_FILE_ATTRIBUTES ?
                           L"Soloist установлен" : L"Выберите файл или скачайте его", 274, 214, 242, 20, font_small_);
    label(L"Soloist API Key", 20, 242, 292, 21, font_small_);
    ed_soloist_key_ = edit(utf8_to_wide(cfg.soloist_api_key), 20, 264, 300, IDC_ED_SOLOIST_KEY, ES_PASSWORD);
    label(L"Имя устройства", 330, 242, 186, 21, font_small_);
    ed_device_name_ = edit(utf8_to_wide(cfg.device_name), 330, 264, 186, IDC_ED_DEVICE);

    group = RemoteOnly;
    label(L"SpotiLite управляет музыкой на другом устройстве. Для этого режима достаточно войти в Spotify. Звуковой движок на этом ПК запускаться не будет.",
          20, 140, 496, 58, font_normal_);
    label(L"Подготовьте приложение в Dashboard", 20, 208, 496, 22, font_bold_);
    label(L"Создайте приложение с Web API. Скопируйте Redirect URI кнопкой ниже и добавьте его в настройках приложения. Затем вставьте Client ID, войдите в аккаунт и сохраните настройки.",
          20, 234, 496, 62, font_normal_);

    group = Connection;
    lbl_api_ = label(L"", 20, 302, 496, 22, font_bold_);
    label(L"Client ID", 20, 333, 60, 20, font_normal_);
    ed_client_id_ = edit(utf8_to_wide(cfg.spotify_client_id), 84, 328, 264, IDC_ED_CLIENT_ID);
    SendMessageW(ed_client_id_, EM_SETLIMITTEXT, 255, 0);
    btn_oauth_ = button(L"Войти через Spotify", 356, 328, 160, 26, IDC_BTN_OAUTH);
    lbl_oauth_status_ = label(L"", 20, 366, 308, 20, font_small_);
    button(L"Копировать Redirect URI", 336, 360, 180, 28, IDC_BTN_COPY_URI);
    button(L"Как подключиться?", 20, 402, 164, 30, IDC_BTN_SETUP_HELP);

    group = Appearance;
    label(L"Цвет акцента", 20, 65, 496, 22, font_bold_);
    const wchar_t* themes[] = {L"Зелёный", L"Синий", L"Фиолетовый", L"С обложки"};
    for (int i = 0; i < 4; ++i) button(themes[i], 20 + i * 126, 92, 118, 30, IDC_BTN_THEME + i);
    chk_visualizer_ = checkbox(L"Визуализатор звука в мини-плеере и большом окне", 136, IDC_CHK_VISUALIZER, cfg.show_visualizer);
    const wchar_t* styles[] = {L"Столбцы", L"Линия", L"Точки"};
    for (int i = 0; i < 3; ++i) button(styles[i], 20 + i * 168, 166, 160, 30, IDC_BTN_STYLE + i);
    label(L"Поведение", 20, 212, 496, 22, font_bold_);
    chk_topmost_ = checkbox(L"Закрепить поверх всех окон", 240, IDC_CHK_TOPMOST, cfg.always_on_top);
    chk_tray_ = checkbox(L"При закрытии сворачивать в трей", 266, IDC_CHK_TRAY, cfg.minimize_to_tray);
    chk_trim_ = checkbox(L"Сокращать рабочий набор памяти при сворачивании", 292, IDC_CHK_TRIM, cfg.auto_trim_ram);
    chk_autostart_ = checkbox(L"Запускать в трее вместе с Windows", 318, IDC_CHK_AUTOSTART, is_autostart_enabled());
    chk_remember_ = checkbox(L"Запоминать последний плейлист", 344, IDC_CHK_REMEMBER, cfg.remember_playlist);
    label(L"На этом ПК хранится до 10 запросов.", 20, 373, 302, 20, font_small_);
    auto clear = button(L"Очистить историю", 332, 368, 184, 26, IDC_BTN_CLEAR_HISTORY);
    EnableWindow(clear, !cfg.search_history.empty());

    group = Shortcuts;
    chk_media_keys_ = checkbox(L"Перехватывать медиаклавиши для управления плеером", 66, IDC_CHK_MEDIA_KEYS, cfg.intercept_media_keys);
    label(L"Выберите действие и нажмите новое сочетание клавиш. Нажмите Delete, чтобы отключить сочетание, или Esc, чтобы отменить ввод.",
          20, 102, 496, 42, font_normal_);
    hotkey_specs_ = {cfg.hk_play_pause, cfg.hk_next, cfg.hk_prev, cfg.hk_search, cfg.hk_toggle_mode, cfg.hk_like};
    for (int i = 0; i < 6; ++i) {
        int y = 150 + i * 34;
        label(kHotkeyLabels[i], 20, y + 4, 236, 22, font_normal_);
        btn_hotkeys_[i] = button(L"", 272, y, 244, 28, IDC_BTN_HK_BASE + i);
        SetWindowSubclass(btn_hotkeys_[i], SettingsDialog::HotkeyBtnSubclassProc, 1, reinterpret_cast<DWORD_PTR>(this));
    }
    button(L"Восстановить по умолчанию", 272, 360, 244, 28, IDC_BTN_RESET_HOTKEYS);
    group = PageCount;
    button(L"Сохранить и применить", 204, 402, 208, 30, IDC_BTN_SAVE);
    button(L"Отмена", 420, 402, 96, 30, IDCANCEL);

    update_hotkey_buttons();
    update_oauth_label();
    if (download_) {
        SetWindowTextW(lbl_dl_status_, L"Загрузка Soloist…");
        EnableWindow(btn_download_, FALSE);
        EnableWindow(GetDlgItem(hwnd_, IDC_BTN_SAVE), FALSE);
        SetTimer(hwnd_, TIMER_PENDING, 200, nullptr);
    }
    show_page(Connection);
}

void SettingsDialog::show_page(Page page) {
    page_ = page;
    SetWindowTextW(lbl_api_, remote_ ? L"2. Войдите в Spotify" : L"2. Поиск, лайки и плейлисты (по желанию)");
    for (int i = 0; i < PageCount; ++i) {
        bool visible = i == page || (page == Connection && i == (remote_ ? RemoteOnly : LocalOnly));
        for (HWND child : groups_[i]) ShowWindow(child, visible ? SW_SHOWNA : SW_HIDE);
    }
    RedrawWindow(hwnd_, nullptr, nullptr, RDW_INVALIDATE | RDW_ERASE | RDW_ALLCHILDREN);
}

void SettingsDialog::update_hotkey_buttons() {
    for (int i = 0; i < 6; ++i) {
        std::wstring text = capturing_hk_idx_ == i ? L"Нажмите сочетание…" :
                            hotkey_specs_[i].empty() ? L"Выключено" : utf8_to_wide(hotkey_specs_[i]);
        SetWindowTextW(btn_hotkeys_[i], text.c_str());
    }
}

void SettingsDialog::update_oauth_label() {
    if (!lbl_oauth_status_ || !btn_oauth_) return;
    bool signed_in = core_->api.is_signed_in();
    EnableWindow(ed_client_id_, !signed_in && !oauth_);
    if (signed_in) {
        SetWindowTextW(lbl_oauth_status_, L"Аккаунт Spotify подключён");
        SetWindowTextW(btn_oauth_, L"Выйти");
    } else {
        SetWindowTextW(lbl_oauth_status_, L"http://127.0.0.1:8989/callback");
        SetWindowTextW(btn_oauth_, L"Войти через Spotify");
    }
}

void SettingsDialog::on_browse_soloist() {
    wchar_t file[MAX_PATH]{};
    OPENFILENAMEW ofn{};
    ofn.lStructSize = sizeof(ofn);
    ofn.hwndOwner = hwnd_;
    ofn.lpstrFilter = L"Soloist (soloist.exe)\0soloist.exe\0Все файлы\0*.*\0";
    ofn.lpstrFile = file;
    ofn.nMaxFile = MAX_PATH;
    ofn.Flags = OFN_FILEMUSTEXIST | OFN_PATHMUSTEXIST;
    if (GetOpenFileNameW(&ofn)) {
        SetWindowTextW(ed_soloist_path_, file);
        SetWindowTextW(lbl_dl_status_, L"soloist.exe выбран");
    }
}

void SettingsDialog::on_download_soloist() {
    if (download_ || core_->soloist_update_active.exchange(true)) {
        SetWindowTextW(lbl_dl_status_, L"Обновление уже выполняется");
        return;
    }
    auto core = core_;
    auto action = std::make_shared<PendingAction>();
    const auto dest = get_default_soloist_exe();
    if (!core->jobs.post([action, dest, core] {
            core->soloist.stop();
            action->ok = SoloistManager::download_official_soloist(dest, action->result);
            if (action->ok) action->result = wide_to_utf8(dest);
            AppConfig cfg;
            {
                std::lock_guard lock(config_mutex);
                cfg = core->cfg;
            }
            // A failed download must not leave an existing player stopped.
            if (!cfg.remote_only_mode && !cfg.soloist_api_key.empty() && !core->shutting_down.load()) {
                core->soloist.start(cfg);
            }
            core->soloist_update_active.store(false);
            action->done.store(true);
        })) {
        core->soloist_update_active.store(false);
        SetWindowTextW(lbl_dl_status_, L"Плеер занят. Повторите позже");
        return;
    }
    download_ = std::move(action);
    EnableWindow(btn_download_, FALSE);
    EnableWindow(GetDlgItem(hwnd_, IDC_BTN_SAVE), FALSE);
    SetWindowTextW(lbl_dl_status_, L"Загрузка Soloist…");
    SetTimer(hwnd_, TIMER_PENDING, 200, nullptr);
}

void SettingsDialog::on_oauth_click() {
    if (oauth_) {
        cancel_pending();
        EnableWindow(btn_oauth_, FALSE);
        SetWindowTextW(lbl_oauth_status_, L"Отмена входа…");
        return;
    }
    if (core_->api.is_signed_in()) {
        core_->api.sign_out();
        update_oauth_label();
        return;
    }

    wchar_t cid_buf[256]{};
    GetWindowTextW(ed_client_id_, cid_buf, 256);
    std::string cid = trim(wide_to_utf8(cid_buf));
    if (cid.empty()) {
        MessageBoxW(hwnd_, L"Укажите Client ID из Spotify for Developers Dashboard.", L"SpotiLite", MB_ICONINFORMATION);
        return;
    }
    {
        std::lock_guard lock(config_mutex);
        core_->cfg.spotify_client_id = cid;
    }
    auto action = std::make_shared<PendingAction>();
    auto core = core_;
    if (!core->jobs.post([core, action] {
            if (!action->cancelled.load() && !core->shutting_down.load()) {
                action->ok = core->api.login_pkce(action->result, &action->cancelled);
            }
            action->done.store(true);
        })) {
        SetWindowTextW(lbl_oauth_status_, L"Плеер занят. Повторите позже");
        return;
    }
    oauth_ = std::move(action);
    EnableWindow(ed_client_id_, FALSE);
    EnableWindow(GetDlgItem(hwnd_, IDC_BTN_SAVE), FALSE);
    SetWindowTextW(btn_oauth_, L"Отменить вход");
    SetWindowTextW(lbl_oauth_status_, L"Подтвердите вход в браузере…");
    SetTimer(hwnd_, TIMER_PENDING, 200, nullptr);
}

void SettingsDialog::check_pending() {
    // Only poll while a user-initiated task is running. Its result remains owned
    // by the task even if a window is closed and its HWND gets recycled.
    if (download_ && download_->done.load()) {
        auto action = std::move(download_);
        EnableWindow(btn_download_, TRUE);
        if (action->ok) {
            SetWindowTextW(ed_soloist_path_, utf8_to_wide(action->result).c_str());
            SetWindowTextW(lbl_dl_status_, L"Soloist обновлён");
        } else {
            SetWindowTextW(lbl_dl_status_, L"Ошибка загрузки");
            MessageBoxW(hwnd_, utf8_to_wide(action->result).c_str(), L"Загрузка Soloist", MB_ICONWARNING);
        }
    }
    if (oauth_ && oauth_->done.load()) {
        auto action = std::move(oauth_);
        EnableWindow(btn_oauth_, TRUE);
        update_oauth_label();
        if (!action->ok && !action->cancelled.load()) {
            MessageBoxW(hwnd_, utf8_to_wide(action->result).c_str(), L"Вход в Spotify", MB_ICONWARNING);
        }
    }
    if (!download_ && !oauth_) {
        KillTimer(hwnd_, TIMER_PENDING);
        EnableWindow(GetDlgItem(hwnd_, IDC_BTN_SAVE), TRUE);
    }
}

void SettingsDialog::on_save_click() {
    auto get_txt = [](HWND ed) -> std::string {
        int len = GetWindowTextLengthW(ed);
        std::wstring w(static_cast<size_t>(len + 1), L'\0');
        GetWindowTextW(ed, w.data(), len + 1);
        w.resize(static_cast<size_t>(len));
        return trim(wide_to_utf8(w));
    };

    std::string new_path = get_txt(ed_soloist_path_);
    std::string new_key = get_txt(ed_soloist_key_);
    std::string new_dev = get_txt(ed_device_name_);
    std::string new_cid = get_txt(ed_client_id_);
    if (new_dev.empty()) new_dev = "SpotiLite";
    // Keep the portable default relative to the executable after moving the app.
    if (new_path == wide_to_utf8(get_default_soloist_exe())) new_path.clear();
    if (download_ || oauth_) return;
    if (core_->soloist_update_active.load()) {
        MessageBoxW(hwnd_, L"Дождитесь завершения обновления Soloist.", L"SpotiLite", MB_ICONINFORMATION);
        return;
    }
    for (int i = 0; i < 6; ++i) {
        UINT mods = 0, key = 0;
        if (!parse_hotkey_spec(hotkey_specs_[i], mods, key)) continue;
        for (int j = 0; j < i; ++j) {
            UINT other_mods = 0, other_key = 0;
            if (parse_hotkey_spec(hotkey_specs_[j], other_mods, other_key) && mods == other_mods && key == other_key) {
                show_page(Shortcuts);
                std::wstring message = L"Сочетание " + utf8_to_wide(hotkey_specs_[i]) + L" уже назначено действию «" +
                                       kHotkeyLabels[j] + L"». Выберите другое сочетание для действия «" + kHotkeyLabels[i] + L"».";
                MessageBoxW(hwnd_, message.c_str(), L"Повтор горячих клавиш", MB_ICONWARNING);
                SetFocus(btn_hotkeys_[i]);
                return;
            }
        }
    }

    bool restart_soloist = false;
    bool saved = false;
    {
        std::lock_guard lock(config_mutex);
        AppConfig cfg = core_->cfg;
        restart_soloist = (new_path != cfg.soloist_path) || (new_key != cfg.soloist_api_key) ||
                          (new_dev != cfg.device_name) || (remote_ != cfg.remote_only_mode);
        cfg.soloist_path = std::move(new_path);
        cfg.soloist_api_key = std::move(new_key);
        cfg.device_name = std::move(new_dev);
        cfg.spotify_client_id = std::move(new_cid);
        cfg.remote_only_mode = remote_;
        cfg.always_on_top = checked(chk_topmost_);
        cfg.minimize_to_tray = checked(chk_tray_);
        cfg.auto_trim_ram = checked(chk_trim_);
        cfg.intercept_media_keys = checked(chk_media_keys_);
        cfg.show_visualizer = checked(chk_visualizer_);
        cfg.remember_playlist = checked(chk_remember_);
        if (!cfg.remember_playlist) {
            cfg.last_playlist_uri.clear();
            cfg.last_playlist_title.clear();
        }
        if (clear_history_) cfg.search_history.clear();
        cfg.theme = theme_;
        cfg.viz_style = viz_style_;
        cfg.hk_play_pause = hotkey_specs_[0];
        cfg.hk_next = hotkey_specs_[1];
        cfg.hk_prev = hotkey_specs_[2];
        cfg.hk_search = hotkey_specs_[3];
        cfg.hk_toggle_mode = hotkey_specs_[4];
        cfg.hk_like = hotkey_specs_[5];
        saved = save_config(cfg);
        if (saved) core_->cfg = std::move(cfg);
    }
    if (!saved) {
        MessageBoxW(hwnd_, L"Не удалось сохранить настройки. Проверьте доступ к папке spotilite_data.",
                    L"SpotiLite", MB_ICONWARNING);
        return;
    }
    bool want_autostart = checked(chk_autostart_);
    std::string auto_err;
    if (want_autostart != is_autostart_enabled() && !set_autostart_enabled(want_autostart, true, auto_err)) {
        MessageBoxW(hwnd_, utf8_to_wide(auto_err).c_str(), L"Автозапуск", MB_ICONWARNING);
    }
    if (on_save_) on_save_(core_->cfg, restart_soloist);
    DestroyWindow(hwnd_);
}

LRESULT SettingsDialog::handle_msg(UINT msg, WPARAM wParam, LPARAM lParam) {
    switch (msg) {
        case WM_CREATE:
            create_controls(hwnd_);
            return 0;

        case WM_CTLCOLORSTATIC:
        case WM_CTLCOLORBTN: {
            HDC hdc = reinterpret_cast<HDC>(wParam);
            SetTextColor(hdc, RGB(239, 242, 246));
            SetBkColor(hdc, RGB(20, 22, 26));
            return reinterpret_cast<LRESULT>(br_bg_);
        }

        case WM_CTLCOLOREDIT: {
            HDC hdc = reinterpret_cast<HDC>(wParam);
            SetTextColor(hdc, RGB(239, 242, 246));
            SetBkColor(hdc, RGB(27, 30, 36));
            return reinterpret_cast<LRESULT>(br_edit_);
        }

        case WM_DRAWITEM: {
            auto* dis = reinterpret_cast<DRAWITEMSTRUCT*>(lParam);
            if (!dis || dis->CtlType != ODT_BUTTON) break;
            HDC hdc = dis->hDC;
            RECT rc = dis->rcItem;
            FillRect(hdc, &rc, br_bg_);
            auto id = static_cast<int>(dis->CtlID);
            bool selected = id == IDC_BTN_PAGE + page_ || id == (remote_ ? IDC_BTN_REMOTE : IDC_BTN_LOCAL) ||
                            id == IDC_BTN_THEME + theme_ || id == IDC_BTN_STYLE + viz_style_;
            bool primary = id == IDC_BTN_SAVE;
            bool disabled = (dis->itemState & ODS_DISABLED) != 0;
            bool pressed = (dis->itemState & ODS_SELECTED) != 0;
            bool focused = (dis->itemState & ODS_FOCUS) != 0;
            bool capturing = selected || (dis->CtlID >= IDC_BTN_HK_BASE && dis->CtlID < IDC_BTN_HK_BASE + 6 &&
                              capturing_hk_idx_ == static_cast<int>(dis->CtlID - IDC_BTN_HK_BASE));

            COLORREF bg = primary ? (disabled ? RGB(28, 72, 44) : (pressed ? RGB(24, 175, 78) : RGB(30, 215, 96)))
                                  : (capturing ? RGB(23, 42, 30) : (pressed ? RGB(42, 47, 56) : RGB(27, 30, 36)));
            COLORREF border = focused ? RGB(239, 242, 246)
                                      : (capturing ? RGB(52, 226, 114) : (primary ? bg : RGB(52, 58, 70)));
            COLORREF fg = primary ? RGB(15, 17, 21)
                                  : (capturing ? RGB(52, 226, 114) : (disabled ? RGB(120, 128, 140) : RGB(239, 242, 246)));

            HBRUSH hbr = CreateSolidBrush(bg);
            HPEN hpen = CreatePen(PS_SOLID, 1, border);
            HGDIOBJ old_b = SelectObject(hdc, hbr);
            HGDIOBJ old_p = SelectObject(hdc, hpen);
            RoundRect(hdc, rc.left, rc.top, rc.right, rc.bottom, 6, 6);
            SelectObject(hdc, old_b);
            SelectObject(hdc, old_p);
            DeleteObject(hbr);
            DeleteObject(hpen);

            wchar_t buf[256]{};
            GetWindowTextW(dis->hwndItem, buf, 255);
            SetBkMode(hdc, TRANSPARENT);
            SetTextColor(hdc, fg);
            HGDIOBJ old_f = SelectObject(hdc, (dis->CtlID == IDC_BTN_SAVE) ? font_bold_ : font_normal_);
            DrawTextW(hdc, buf, -1, &rc, DT_CENTER | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS);
            SelectObject(hdc, old_f);
            return TRUE;
        }

        case WM_ERASEBKGND: {
            RECT rc{};
            GetClientRect(hwnd_, &rc);
            FillRect(reinterpret_cast<HDC>(wParam), &rc, br_bg_);
            return 1;
        }

        case WM_COMMAND: {
            int id = LOWORD(wParam);
            if (id >= IDC_BTN_PAGE && id <= IDC_BTN_PAGE + Shortcuts) {
                show_page(static_cast<Page>(id - IDC_BTN_PAGE));
                return 0;
            }
            if (id == IDC_BTN_LOCAL || id == IDC_BTN_REMOTE) {
                remote_ = id == IDC_BTN_REMOTE;
                show_page(Connection);
                return 0;
            }
            if (id >= IDC_BTN_THEME && id < IDC_BTN_THEME + 4) {
                theme_ = id - IDC_BTN_THEME;
                show_page(Appearance);
                return 0;
            }
            if (id >= IDC_BTN_STYLE && id < IDC_BTN_STYLE + 3) {
                viz_style_ = id - IDC_BTN_STYLE;
                show_page(Appearance);
                return 0;
            }
            if (id == IDC_BTN_CLEAR_HISTORY) {
                clear_history_ = true;
                SetDlgItemTextW(hwnd_, id, L"Удалится при сохранении");
                EnableWindow(GetDlgItem(hwnd_, id), FALSE);
                return 0;
            }
            if (id >= IDC_BTN_HK_BASE && id < IDC_BTN_HK_BASE + 6) {
                int idx = id - IDC_BTN_HK_BASE;
                capturing_hk_idx_ = (capturing_hk_idx_ == idx) ? -1 : idx;
                update_hotkey_buttons();
                if (capturing_hk_idx_ >= 0) SetFocus(btn_hotkeys_[idx]);
                return 0;
            }
            if (id == IDC_BTN_RESET_HOTKEYS) {
                capturing_hk_idx_ = -1;
                hotkey_specs_ = {
                    "Ctrl+Alt+Space",
                    "Ctrl+Alt+Right",
                    "Ctrl+Alt+Left",
                    "Ctrl+Alt+F",
                    "Ctrl+Alt+M",
                    "Ctrl+Alt+L"
                };
                update_hotkey_buttons();
                return 0;
            }
            if (id == IDC_BTN_SETUP_HELP) {
                std::wstring steps = remote_ ? L"Пульт Spotify Connect\n\n" :
                    L"Звук на этом компьютере\n\n"
                    L"Скачайте Soloist. В Dashboard создайте Soloist API Key, вставьте его в поле ключа и сохраните настройки. "
                    L"Выберите SpotiLite в списке устройств Spotify на телефоне или компьютере.\n\n"
                    L"Для поиска, плейлистов и лайков дополнительно подключите Web API.\n\n";
                steps += L"1. Откройте Dashboard и создайте приложение с Web API.\n"
                         L"2. Скопируйте Redirect URI из SpotiLite и сохраните его в настройках приложения в Dashboard.\n"
                         L"3. Вставьте Client ID в SpotiLite, войдите через браузер и сохраните настройки.";
                MessageBoxW(hwnd_, steps.c_str(), L"Подключение Spotify", MB_ICONINFORMATION);
            } else if (id == IDC_BTN_BROWSE) on_browse_soloist();
            else if (id == IDC_BTN_DOWNLOAD) on_download_soloist();
            else if (id == IDC_BTN_OAUTH) on_oauth_click();
            else if (id == IDC_BTN_DASHBOARD) {
                ShellExecuteW(nullptr, L"open", L"https://developer.spotify.com/dashboard", nullptr, nullptr, SW_SHOWNORMAL);
            } else if (id == IDC_BTN_COPY_URI) {
                constexpr wchar_t uri[] = L"http://127.0.0.1:8989/callback";
                HGLOBAL hg = GlobalAlloc(GMEM_MOVEABLE, sizeof(uri));
                if (hg) {
                    if (void* p = GlobalLock(hg)) {
                        memcpy(p, uri, sizeof(uri));
                        GlobalUnlock(hg);
                        if (OpenClipboard(hwnd_)) {
                            if (EmptyClipboard() && SetClipboardData(CF_UNICODETEXT, hg)) {
                                hg = nullptr;
                                SetWindowTextW(lbl_oauth_status_, L"Адрес скопирован в буфер обмена");
                            }
                            CloseClipboard();
                        }
                    }
                    if (hg) GlobalFree(hg);
                }
            } else if (id == IDC_BTN_SAVE) on_save_click();
            else if (id == IDCANCEL) DestroyWindow(hwnd_);
            return 0;
        }

        case WM_TIMER:
            if (wParam == TIMER_PENDING) check_pending();
            return 0;

        case WM_CLOSE:
            DestroyWindow(hwnd_);
            return 0;

        case WM_DESTROY:
            KillTimer(hwnd_, TIMER_PENDING);
            cancel_pending();
            oauth_.reset();
            return 0;

        case WM_NCDESTROY: {
            HWND old = std::exchange(hwnd_, nullptr);
            SetWindowLongPtrW(old, GWLP_USERDATA, 0);
            release_controls();
            capturing_hk_idx_ = -1;
            return DefWindowProcW(old, msg, wParam, lParam);
        }
    }
    return DefWindowProcW(hwnd_, msg, wParam, lParam);
}

} // namespace sl
