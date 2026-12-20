#include "settings_dialog.hpp"
#include "soloist_manager.hpp"
#include "utf8.hpp"
#include <commdlg.h>
#include <dwmapi.h>
#include <shellapi.h>
#include <thread>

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
constexpr int IDC_CHK_REMOTE = 2009;
constexpr int IDC_CHK_TOPMOST = 2010;
constexpr int IDC_CHK_TRAY = 2011;
constexpr int IDC_CHK_TRIM = 2012;
constexpr int IDC_BTN_SAVE = 2013;
constexpr int IDC_BTN_CANCEL = 2014;
constexpr int IDC_BTN_COPY_URI = 2015;

constexpr UINT WM_APP_DL_RESULT = WM_APP + 101;
constexpr UINT WM_APP_OAUTH_RESULT = WM_APP + 102;

struct AsyncMsg {
    bool ok = false;
    std::string text;
};
} // namespace

SettingsDialog::SettingsDialog(std::shared_ptr<SharedCore> core, SaveCallback on_save)
    : core_(std::move(core)), on_save_(std::move(on_save)) {}

SettingsDialog::~SettingsDialog() {
    if (br_bg_) DeleteObject(br_bg_);
    if (br_edit_) DeleteObject(br_edit_);
    if (font_normal_) DeleteObject(font_normal_);
    if (font_bold_) DeleteObject(font_bold_);
    if (font_small_) DeleteObject(font_small_);
}

void SettingsDialog::show(HWND parent) {
    parent_ = parent;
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
    int w = 480, h = 500;
    int x = pr.left + (pr.right - pr.left - w) / 2;
    int y = pr.top + (pr.bottom - pr.top - h) / 2;
    if (x < 20) x = 20;
    if (y < 20) y = 20;

    hwnd_ = CreateWindowExW(
        WS_EX_TOPMOST,
        L"SpotiLiteSettingsClass",
        L"Настройки SpotiLite",
        WS_OVERLAPPED | WS_CAPTION | WS_SYSMENU,
        x, y, w, h,
        parent, nullptr, GetModuleHandleW(nullptr), this);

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

void SettingsDialog::create_controls(HWND hwnd) {
    br_bg_ = CreateSolidBrush(RGB(15, 18, 24));
    br_edit_ = CreateSolidBrush(RGB(26, 31, 41));
    font_normal_ = CreateFontW(15, 0, 0, 0, FW_NORMAL, FALSE, FALSE, FALSE, DEFAULT_CHARSET,
                               OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY, DEFAULT_PITCH, L"Segoe UI");
    font_bold_ = CreateFontW(16, 0, 0, 0, FW_SEMIBOLD, FALSE, FALSE, FALSE, DEFAULT_CHARSET,
                             OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY, DEFAULT_PITCH, L"Segoe UI");
    font_small_ = CreateFontW(13, 0, 0, 0, FW_NORMAL, FALSE, FALSE, FALSE, DEFAULT_CHARSET,
                              OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY, DEFAULT_PITCH, L"Segoe UI");

    auto make_lbl = [&](const wchar_t* text, int x, int y, int w, int h, HFONT f) -> HWND {
        HWND c = CreateWindowW(L"STATIC", text, WS_CHILD | WS_VISIBLE, x, y, w, h, hwnd, nullptr, nullptr, nullptr);
        SendMessageW(c, WM_SETFONT, reinterpret_cast<WPARAM>(f), TRUE);
        return c;
    };
    auto make_edit = [&](const std::wstring& text, int x, int y, int w, int h, int id, DWORD extra = 0) -> HWND {
        HWND c = CreateWindowExW(WS_EX_CLIENTEDGE, L"EDIT", text.c_str(),
                                 WS_CHILD | WS_VISIBLE | WS_TABSTOP | ES_AUTOHSCROLL | extra,
                                 x, y, w, h, hwnd, reinterpret_cast<HMENU>(static_cast<intptr_t>(id)), nullptr, nullptr);
        SendMessageW(c, WM_SETFONT, reinterpret_cast<WPARAM>(font_normal_), TRUE);
        return c;
    };
    auto make_btn = [&](const wchar_t* text, int x, int y, int w, int h, int id) -> HWND {
        HWND c = CreateWindowW(L"BUTTON", text, WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_PUSHBUTTON,
                               x, y, w, h, hwnd, reinterpret_cast<HMENU>(static_cast<intptr_t>(id)), nullptr, nullptr);
        SendMessageW(c, WM_SETFONT, reinterpret_cast<WPARAM>(font_normal_), TRUE);
        return c;
    };
    auto make_chk = [&](const wchar_t* text, int x, int y, int w, int h, int id, bool checked) -> HWND {
        HWND c = CreateWindowW(L"BUTTON", text, WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_AUTOCHECKBOX,
                               x, y, w, h, hwnd, reinterpret_cast<HMENU>(static_cast<intptr_t>(id)), nullptr, nullptr);
        SendMessageW(c, WM_SETFONT, reinterpret_cast<WPARAM>(font_normal_), TRUE);
        SendMessageW(c, BM_SETCHECK, checked ? BST_CHECKED : BST_UNCHECKED, 0);
        return c;
    };

    const AppConfig& cfg_ = core_->cfg;
    int y = 14;
    make_lbl(L"1. Движок звука Spotify Soloist (Windows x64):", 16, y, 440, 20, font_bold_);
    y += 24;
    std::wstring spath = cfg_.soloist_path.empty() ? get_default_soloist_exe() : utf8_to_wide(cfg_.soloist_path);
    ed_soloist_path_ = make_edit(spath, 16, y, 355, 24, IDC_ED_SOLOIST_PATH);
    make_btn(L"Обзор...", 378, y, 80, 24, IDC_BTN_BROWSE);
    y += 30;
    btn_download_ = make_btn(L"Скачать официальный Soloist (~10 МБ)", 16, y, 270, 26, IDC_BTN_DOWNLOAD);
    lbl_dl_status_ = make_lbl(
        GetFileAttributesW(spath.c_str()) != INVALID_FILE_ATTRIBUTES ? L"soloist.exe найден" : L"soloist.exe не найден",
        294, y + 4, 165, 20, font_small_);

    y += 36;
    make_lbl(L"Soloist API Key (из Spotify for Developers):", 16, y, 300, 18, font_normal_);
    make_btn(L"Dashboard", 358, y - 2, 100, 22, IDC_BTN_DASHBOARD);
    y += 22;
    ed_soloist_key_ = make_edit(utf8_to_wide(cfg_.soloist_api_key), 16, y, 260, 24, IDC_ED_SOLOIST_KEY, ES_PASSWORD);
    make_lbl(L"Устройство:", 284, y + 3, 75, 18, font_small_);
    ed_device_name_ = make_edit(utf8_to_wide(cfg_.device_name), 360, y, 98, 24, IDC_ED_DEVICE);

    y += 36;
    make_lbl(L"2. Spotify Web API (Поиск, лайки, плейлисты — опционально):", 16, y, 440, 20, font_bold_);
    y += 24;
    make_lbl(L"Client ID:", 16, y + 3, 65, 18, font_normal_);
    ed_client_id_ = make_edit(utf8_to_wide(cfg_.spotify_client_id), 84, y, 250, 24, IDC_ED_CLIENT_ID);
    btn_oauth_ = make_btn(L"Войти", 342, y, 116, 24, IDC_BTN_OAUTH);
    y += 28;
    lbl_oauth_status_ = make_lbl(L"", 16, y, 315, 18, font_small_);
    make_btn(L"Копир. Redirect URI", 336, y - 2, 122, 22, IDC_BTN_COPY_URI);

    y += 30;
    make_lbl(L"3. Поведение и экономия памяти:", 16, y, 440, 20, font_bold_);
    y += 24;
    chk_remote_only_ = make_chk(L"Только пульт Spotify Connect (не запускать Soloist на этом ПК)", 16, y, 440, 20, IDC_CHK_REMOTE, cfg_.remote_only_mode);
    y += 24;
    chk_topmost_ = make_chk(L"Поверх всех окон (Always on Top)", 16, y, 440, 20, IDC_CHK_TOPMOST, cfg_.always_on_top);
    y += 24;
    chk_tray_ = make_chk(L"Сворачивать в трей при закрытии (в фоне ~0% CPU)", 16, y, 440, 20, IDC_CHK_TRAY, cfg_.minimize_to_tray);
    y += 24;
    chk_trim_ = make_chk(L"Автоматически сжимать RAM (Working Set Trim)", 16, y, 440, 20, IDC_CHK_TRIM, cfg_.auto_trim_ram);

    y += 36;
    make_btn(L"Сохранить и применить", 190, y, 175, 30, IDC_BTN_SAVE);
    make_btn(L"Отмена", 373, y, 85, 30, IDC_BTN_CANCEL);

    update_oauth_label();
}

void SettingsDialog::update_oauth_label() {
    if (!lbl_oauth_status_ || !btn_oauth_) return;
    if (core_->api.is_signed_in()) {
        SetWindowTextW(lbl_oauth_status_, L"Статус: Spotify аккаунт подключён (PKCE)");
        SetWindowTextW(btn_oauth_, L"Выйти");
    } else {
        SetWindowTextW(lbl_oauth_status_, L"Redirect URI: http://127.0.0.1:8989/callback");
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
    if (busy_download_) return;
    busy_download_ = true;
    EnableWindow(btn_download_, FALSE);
    SetWindowTextW(lbl_dl_status_, L"Скачивание...");

    std::wstring dest = get_default_soloist_exe();
    HWND hwnd = hwnd_;
    auto core = core_;
    std::thread([hwnd, dest, core]() {
        std::string err;
        bool ok = SoloistManager::download_official_soloist(dest, err);
        if (!core->ui_alive.load()) return;
        auto* msg = new AsyncMsg{ok, ok ? wide_to_utf8(dest) : err};
        if (!IsWindow(hwnd) || !PostMessageW(hwnd, WM_APP_DL_RESULT, 0, reinterpret_cast<LPARAM>(msg))) {
            delete msg;
        }
    }).detach();
}

void SettingsDialog::on_oauth_click() {
    if (busy_oauth_) return;
    if (core_->api.is_signed_in()) {
        core_->api.sign_out();
        update_oauth_label();
        return;
    }

    wchar_t cid_buf[256]{};
    GetWindowTextW(ed_client_id_, cid_buf, 255);
    std::string cid = trim(wide_to_utf8(cid_buf));
    if (cid.empty()) {
        MessageBoxW(hwnd_, L"Введите Client ID из Spotify for Developers Dashboard.", L"SpotiLite", MB_ICONINFORMATION);
        return;
    }
    core_->cfg.spotify_client_id = cid;
    save_config(core_->cfg);

    busy_oauth_ = true;
    EnableWindow(btn_oauth_, FALSE);
    SetWindowTextW(lbl_oauth_status_, L"Откройте браузер и подтвердите доступ...");

    HWND hwnd = hwnd_;
    auto core = core_;
    std::thread([hwnd, core]() {
        std::string err;
        bool ok = core->api.login_pkce(err, &core->shutting_down);
        if (!core->ui_alive.load()) return;
        auto* msg = new AsyncMsg{ok, ok ? "OK" : err};
        if (!IsWindow(hwnd) || !PostMessageW(hwnd, WM_APP_OAUTH_RESULT, 0, reinterpret_cast<LPARAM>(msg))) {
            delete msg;
        }
    }).detach();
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
    bool new_remote = (SendMessageW(chk_remote_only_, BM_GETCHECK, 0, 0) == BST_CHECKED);

    auto& cfg = core_->cfg;
    bool restart_soloist = (new_path != cfg.soloist_path) ||
                           (new_key != cfg.soloist_api_key) ||
                           (new_dev != cfg.device_name) ||
                           (new_remote != cfg.remote_only_mode);

    cfg.soloist_path = new_path;
    cfg.soloist_api_key = new_key;
    cfg.device_name = new_dev.empty() ? "SpotiLite" : new_dev;
    cfg.spotify_client_id = new_cid;
    cfg.remote_only_mode = new_remote;
    cfg.always_on_top = (SendMessageW(chk_topmost_, BM_GETCHECK, 0, 0) == BST_CHECKED);
    cfg.minimize_to_tray = (SendMessageW(chk_tray_, BM_GETCHECK, 0, 0) == BST_CHECKED);
    cfg.auto_trim_ram = (SendMessageW(chk_trim_, BM_GETCHECK, 0, 0) == BST_CHECKED);

    save_config(cfg);
    if (on_save_) on_save_(cfg, restart_soloist);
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
            SetTextColor(hdc, RGB(224, 230, 238));
            SetBkColor(hdc, RGB(15, 18, 24));
            return reinterpret_cast<LRESULT>(br_bg_);
        }

        case WM_CTLCOLOREDIT: {
            HDC hdc = reinterpret_cast<HDC>(wParam);
            SetTextColor(hdc, RGB(235, 240, 247));
            SetBkColor(hdc, RGB(26, 31, 41));
            return reinterpret_cast<LRESULT>(br_edit_);
        }

        case WM_ERASEBKGND: {
            RECT rc{};
            GetClientRect(hwnd_, &rc);
            FillRect(reinterpret_cast<HDC>(wParam), &rc, br_bg_);
            return 1;
        }

        case WM_COMMAND: {
            int id = LOWORD(wParam);
            if (id == IDC_BTN_BROWSE) on_browse_soloist();
            else if (id == IDC_BTN_DOWNLOAD) on_download_soloist();
            else if (id == IDC_BTN_OAUTH) on_oauth_click();
            else if (id == IDC_BTN_DASHBOARD) {
                ShellExecuteW(nullptr, L"open", L"https://developer.spotify.com/dashboard", nullptr, nullptr, SW_SHOWNORMAL);
            } else if (id == IDC_BTN_COPY_URI) {
                if (OpenClipboard(hwnd_)) {
                    EmptyClipboard();
                    const wchar_t* uri = L"http://127.0.0.1:8989/callback";
                    size_t bytes = (wcslen(uri) + 1) * sizeof(wchar_t);
                    HGLOBAL hg = GlobalAlloc(GMEM_MOVEABLE, bytes);
                    if (hg) {
                        memcpy(GlobalLock(hg), uri, bytes);
                        GlobalUnlock(hg);
                        SetClipboardData(CF_UNICODETEXT, hg);
                    }
                    CloseClipboard();
                    SetWindowTextW(lbl_oauth_status_, L"Скопировано: http://127.0.0.1:8989/callback");
                }
            } else if (id == IDC_BTN_SAVE) on_save_click();
            else if (id == IDC_BTN_CANCEL) DestroyWindow(hwnd_);
            return 0;
        }

        case WM_APP_DL_RESULT: {
            auto* res = reinterpret_cast<AsyncMsg*>(lParam);
            busy_download_ = false;
            EnableWindow(btn_download_, TRUE);
            if (res) {
                if (res->ok) {
                    SetWindowTextW(ed_soloist_path_, utf8_to_wide(res->text).c_str());
                    SetWindowTextW(lbl_dl_status_, L"Скачано успешно!");
                } else {
                    SetWindowTextW(lbl_dl_status_, L"Ошибка загрузки");
                    MessageBoxW(hwnd_, utf8_to_wide(res->text).c_str(), L"Загрузка Soloist", MB_ICONWARNING);
                }
                delete res;
            }
            return 0;
        }

        case WM_APP_OAUTH_RESULT: {
            auto* res = reinterpret_cast<AsyncMsg*>(lParam);
            busy_oauth_ = false;
            EnableWindow(btn_oauth_, TRUE);
            update_oauth_label();
            if (res) {
                if (!res->ok) {
                    MessageBoxW(hwnd_, utf8_to_wide(res->text).c_str(), L"Вход в Spotify", MB_ICONWARNING);
                }
                delete res;
            }
            return 0;
        }

        case WM_CLOSE:
            DestroyWindow(hwnd_);
            return 0;

        case WM_NCDESTROY:
            hwnd_ = nullptr;
            return 0;
    }
    return DefWindowProcW(hwnd_, msg, wParam, lParam);
}

} // namespace sl
