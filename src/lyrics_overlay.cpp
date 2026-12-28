#include "ui_common.hpp"
#include <windowsx.h>

namespace sl {
void LyricsOverlay::open(HWND owner, int dpi) {
    if (hwnd_) return;
    owner_ = owner;
    dpi_ = dpi;
    WNDCLASSW wc{};
    wc.hInstance = GetModuleHandleW(nullptr);
    wc.lpfnWndProc = proc;
    wc.lpszClassName = L"SpotiLiteLyricsOverlay";
    wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    RegisterClassW(&wc);
    MONITORINFO mi{};
    mi.cbSize = sizeof(mi);
    GetMonitorInfoW(MonitorFromWindow(owner, MONITOR_DEFAULTTONEAREST), &mi);
    RECT r = mi.rcWork;
    int width = std::min<int>(S(700), r.right - r.left - S(24));
    int height = S(96);
    // Independent tool window stays visible when the player is sent to the tray.
    hwnd_ = CreateWindowExW(WS_EX_TOPMOST | WS_EX_TOOLWINDOW | WS_EX_LAYERED | WS_EX_NOACTIVATE,
        wc.lpszClassName, L"Текст песни • SpotiLite", WS_POPUP,
        (r.left + r.right - width) / 2, r.bottom - height - S(56), width, height,
        nullptr, nullptr, wc.hInstance, this);
    if (!hwnd_) return;
    auto font = [&](int size, int weight) {
        return CreateFontW(-S(size), 0, 0, 0, weight, FALSE, FALSE, FALSE, DEFAULT_CHARSET,
            OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, ANTIALIASED_QUALITY, DEFAULT_PITCH, L"Segoe UI");
    };
    primary_ = font(22, FW_SEMIBOLD);
    secondary_ = font(15, FW_NORMAL);
    SetLayeredWindowAttributes(hwnd_, 0, 215, LWA_ALPHA);
    DWORD corner = DWMWCP_ROUND;
    DwmSetWindowAttribute(hwnd_, DWMWA_WINDOW_CORNER_PREFERENCE, &corner, sizeof(corner));
    ShowWindow(hwnd_, SW_SHOWNOACTIVATE);
}

void LyricsOverlay::close() {
    if (hwnd_) DestroyWindow(hwnd_);
}

void LyricsOverlay::set_text(std::wstring text, std::wstring next) {
    if (text == text_ && next == next_) return;
    text_ = std::move(text);
    next_ = std::move(next);
    InvalidateRect(hwnd_, nullptr, FALSE);
}

void LyricsOverlay::update(const std::shared_ptr<SharedCore>& core, const PlayerSnapshot& snap) {
    if (!hwnd_) return;
    if (snap.track_name.empty() || snap.track_uri.empty()) {
        request_.reset(); uri_.clear();
        set_text(L"Включите трек", L"Перетащите строку, чтобы переместить окно");
        return;
    }
    if (uri_ != snap.track_uri || !request_) {
        uri_ = snap.track_uri;
        request_ = std::make_shared<Request>();
        index_ = 0;
        {
            std::lock_guard lock(core->list_mtx);
            if (core->full_lyrics.track_uri == uri_ && core->full_lyrics.loaded) {
                request_->data = core->full_lyrics;
                request_->ready = true;
            }
        }
        if (!request_->ready) {
            auto req = request_;
            bool queued = core->jobs.post([core, req, owner = owner_, artist = snap.artist_name,
                    title = snap.track_name, album = snap.album_name, duration = snap.duration_ms]() {
                if (req.use_count() == 1 || !core->ui_alive.load()) return;
                core->api.fetch_lyrics_lrclib(artist, title, album, duration, req->data);
                req->ready.store(true);
                if (core->ui_alive.load()) PostMessageW(owner, WM_APP_OVERLAY_UPDATED, 0, 0);
            });
            if (!queued) { request_.reset(); set_text(L"Загрузка отложена"); return; }
        }
    }
    if (!request_->ready.load()) { set_text(utf8_to_wide(snap.track_name), L"Загрузка текста…"); return; }
    const auto& d = request_->data;
    if (d.lines.empty()) {
        set_text(utf8_to_wide(snap.track_name), d.instrumental ? L"Инструментальная композиция" :
            d.error.empty() ? L"Текст не найден" : utf8_to_wide(d.error));
        return;
    }
    if (d.synced) {
        auto pos = snap.interpolated_position_ms(GetTickCount64());
        auto it = std::upper_bound(d.lines.begin(), d.lines.end(), pos,
            [](int64_t t, const LyricLine& l){ return l.time_ms < 0 || t < l.time_ms; });
        index_ = static_cast<int>(it - d.lines.begin()) - 1;
    }
    const int n = static_cast<int>(d.lines.size());
    auto line = [&](int i) { return i >= 0 && i < n ? utf8_to_wide(d.lines[i].text) : std::wstring{}; };
    auto title = line(index_);
    if (title.empty()) title = utf8_to_wide(snap.track_name);
    set_text(std::move(title), line(index_ + 1));
}

void LyricsOverlay::paint() {
    PAINTSTRUCT ps{};
    HDC dc = BeginPaint(hwnd_, &ps);
    RECT rc{}; GetClientRect(hwnd_, &rc);
    SetDCBrushColor(dc, RGB(16,19,24));
    FillRect(dc, &rc, static_cast<HBRUSH>(GetStockObject(DC_BRUSH)));
    SetBkMode(dc, TRANSPARENT);
    HGDIOBJ saved = SelectObject(dc, primary_);
    SetTextColor(dc, RGB(246,248,253));
    RECT line{S(28), S(5), rc.right-S(28), S(64)};
    DrawTextW(dc, text_.c_str(), -1, &line, DT_CENTER | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS | DT_NOPREFIX);
    SelectObject(dc, secondary_);
    SetTextColor(dc, RGB(178,188,202));
    line.top = S(57); line.bottom = S(85);
    DrawTextW(dc, next_.c_str(), -1, &line, DT_CENTER | DT_SINGLELINE | DT_END_ELLIPSIS | DT_NOPREFIX);
    RECT close{rc.right-S(30), 0, rc.right, S(30)};
    DrawTextW(dc, L"×", -1, &close, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
    SelectObject(dc, saved);
    EndPaint(hwnd_, &ps);
}

LRESULT CALLBACK LyricsOverlay::proc(HWND w, UINT msg, WPARAM wp, LPARAM lp) {
    if (msg == WM_NCCREATE) SetWindowLongPtrW(w, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(reinterpret_cast<CREATESTRUCTW*>(lp)->lpCreateParams));
    auto* p = reinterpret_cast<LyricsOverlay*>(GetWindowLongPtrW(w, GWLP_USERDATA));
    if (!p) return DefWindowProcW(w,msg,wp,lp);
    switch (msg) {
        case WM_PAINT: p->paint(); return 0;
        case WM_LBUTTONDOWN: {
            RECT rc{}; GetClientRect(w, &rc);
            if (GET_X_LPARAM(lp) >= rc.right - p->S(30) && GET_Y_LPARAM(lp) < p->S(30)) DestroyWindow(w);
            else { POINT pt{}; GetCursorPos(&pt); SendMessageW(w, WM_NCLBUTTONDOWN, HTCAPTION, MAKELPARAM(pt.x, pt.y)); }
            return 0;
        }
        case WM_MOUSEWHEEL:
            if (p->request_ && p->request_->ready.load()) {
                const auto& data = p->request_->data;
                if (!data.synced && !data.lines.empty()) {
                    p->index_ = std::clamp(p->index_ + (GET_WHEEL_DELTA_WPARAM(wp) < 0 ? 1 : -1), 0, static_cast<int>(data.lines.size()) - 1);
                    PostMessageW(p->owner_, WM_APP_OVERLAY_UPDATED, 0, 0);
                }
            }
            return 0;
        case WM_RBUTTONUP: DestroyWindow(w); return 0;
        case WM_DESTROY:
            p->hwnd_ = nullptr;
            if (p->primary_) DeleteObject(p->primary_);
            if (p->secondary_) DeleteObject(p->secondary_);
            p->primary_ = p->secondary_ = nullptr;
            p->request_.reset(); p->uri_.clear(); p->text_.clear(); p->next_.clear();
            PostMessageW(p->owner_, WM_APP_OVERLAY_UPDATED, 0, 0);
            return 0;
    }
    return DefWindowProcW(w,msg,wp,lp);
}
} // namespace sl
