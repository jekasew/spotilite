#include "ui_common.hpp"
#include <windowsx.h>

namespace sl {
namespace {
enum { Up = 101, Down, Play, Cancel };
}
void QueueEditor::open(HWND parent, int dpi, std::vector<TrackItem> items,
                       std::function<void(std::vector<std::string>)> play) {
    if (hwnd_) { SetForegroundWindow(hwnd_); return; }
    auto s = [dpi](int px) { return MulDiv(px, dpi, 96); };
    items_ = std::move(items);
    play_ = std::move(play);
    WNDCLASSW wc{};
    wc.hInstance = GetModuleHandleW(nullptr);
    wc.lpfnWndProc = proc;
    wc.lpszClassName = L"SpotiLiteQueueOrder";
    wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    RegisterClassW(&wc);
    MONITORINFO mi{}; mi.cbSize = sizeof(mi);
    GetMonitorInfoW(MonitorFromWindow(parent, MONITOR_DEFAULTTONEAREST), &mi);
    RECT wa = mi.rcWork;
    const DWORD style = WS_POPUP | WS_CAPTION | WS_SYSMENU | WS_CLIPCHILDREN;
    int height = std::min<int>(s(440), wa.bottom-wa.top-s(64));
    RECT r{0,0,s(460),height}; AdjustWindowRectEx(&r,style,FALSE,WS_EX_TOOLWINDOW);
    int w = r.right-r.left, h = r.bottom-r.top;
    bg_ = CreateSolidBrush(RGB(23,26,31));
    hwnd_ = CreateWindowExW(WS_EX_TOOLWINDOW, wc.lpszClassName, L"Порядок треков", style,
         (wa.left+wa.right-w)/2, (wa.top+wa.bottom-h)/2, w, h, parent, nullptr, wc.hInstance, this);
    if (!hwnd_) { DeleteObject(bg_); bg_ = nullptr; return; }
    BOOL dark=TRUE; DwmSetWindowAttribute(hwnd_, DWMWA_USE_IMMERSIVE_DARK_MODE, &dark, sizeof(dark));
    font_ = CreateFontW(-s(14),0,0,0,FW_NORMAL,FALSE,FALSE,FALSE,DEFAULT_CHARSET,OUT_DEFAULT_PRECIS,
         CLIP_DEFAULT_PRECIS,CLEARTYPE_QUALITY,DEFAULT_PITCH,L"Segoe UI");
    auto child=[&](const wchar_t* cls, const wchar_t* label, int id, DWORD flags, int x, int y, int width, int cy) {
        HWND c = CreateWindowW(cls, label, WS_CHILD | WS_VISIBLE | flags, s(x), y, s(width), cy,
            hwnd_, reinterpret_cast<HMENU>(static_cast<INT_PTR>(id)), wc.hInstance, nullptr);
        SendMessageW(c, WM_SETFONT, reinterpret_cast<WPARAM>(font_), TRUE);
        return c;
    };
    child(L"STATIC", L"Перетащите треки. «Играть» запустит новый список с начала.",0,0,14,s(10),436,s(40));
    list_=child(L"LISTBOX",L"",1,LBS_NOINTEGRALHEIGHT | WS_VSCROLL | WS_TABSTOP | LBS_NOTIFY,14,s(52),432,height-s(106));
    SetWindowSubclass(list_,list_proc,1,reinterpret_cast<DWORD_PTR>(this));
    child(L"BUTTON",L"↑ Выше",Up,WS_TABSTOP,14,height-s(42),86,s(30));
    child(L"BUTTON",L"↓ Ниже",Down,WS_TABSTOP,106,height-s(42),86,s(30));
    child(L"BUTTON",L"Отмена",Cancel,WS_TABSTOP,238,height-s(42),90,s(30));
    child(L"BUTTON",L"Играть",Play,WS_TABSTOP | BS_DEFPUSHBUTTON,334,height-s(42),112,s(30));
    rebuild(0);
    ShowWindow(hwnd_, SW_SHOW);
    SetFocus(list_);
}

void QueueEditor::rebuild(int selection) {
    int top=static_cast<int>(SendMessageW(list_,LB_GETTOPINDEX,0,0));
    SendMessageW(list_,WM_SETREDRAW,FALSE,0);
    SendMessageW(list_,LB_RESETCONTENT,0,0);
    int i=0;
    for(const auto& t:items_) {
        auto label=std::to_wstring(++i)+L".   "+utf8_to_wide(t.title.empty()?t.uri:t.title);
        if(!t.subtitle.empty()) label+=L" — "+utf8_to_wide(t.subtitle);
        SendMessageW(list_, LB_ADDSTRING,0,reinterpret_cast<LPARAM>(label.c_str()));
    }
    SendMessageW(list_,LB_SETTOPINDEX,top,0);
    SendMessageW(list_,LB_SETCURSEL,selection,0);
    SendMessageW(list_,WM_SETREDRAW,TRUE,0);
    InvalidateRect(list_,nullptr,TRUE);
}
void QueueEditor::move(int from, int to) {
    if(move_row(items_,from,to)) rebuild(to);
}
LRESULT CALLBACK QueueEditor::list_proc(HWND w, UINT msg, WPARAM wp, LPARAM lp, UINT_PTR, DWORD_PTR data) {
    auto* p = reinterpret_cast<QueueEditor*>(data);
    if(msg==WM_LBUTTONDOWN) {
        auto hit=SendMessageW(w,LB_ITEMFROMPOINT,0,lp);
        if(!HIWORD(hit) && LOWORD(hit)<p->items_.size()) {
            SetFocus(w); p->drag_=LOWORD(hit);
            SendMessageW(w,LB_SETCURSEL,p->drag_,0); SetCapture(w); return 0;
        }
    } else if(msg==WM_MOUSEMOVE && p->drag_>=0 && GetCapture()==w) {
        auto hit=SendMessageW(w,LB_ITEMFROMPOINT,0,lp);
        int dest=LOWORD(hit);
        if(HIWORD(hit)) dest+=GET_Y_LPARAM(lp)<0?-1:1;
        if(dest>=0 && dest<static_cast<int>(p->items_.size()) && dest!=p->drag_) {
            p->move(p->drag_,dest); p->drag_=dest;
        }
        return 0;
    } else if(msg==WM_LBUTTONUP && p->drag_>=0) {
        p->drag_=-1; ReleaseCapture(); return 0;
    } else if(msg==WM_CAPTURECHANGED) p->drag_=-1;
    else if(msg==WM_KEYDOWN) {
        if(wp==VK_ESCAPE || wp==VK_RETURN) { SendMessageW(p->hwnd_,WM_COMMAND,wp==VK_ESCAPE?Cancel:Play,0); return 0; }
        if((wp==VK_UP || wp==VK_DOWN) && GetKeyState(VK_CONTROL)<0) {
            SendMessageW(p->hwnd_,WM_COMMAND,wp==VK_UP?Up:Down,0); return 0;
        }
    }
    return DefSubclassProc(w,msg,wp,lp);
}
LRESULT CALLBACK QueueEditor::proc(HWND w, UINT msg, WPARAM wp, LPARAM lp) {
    if(msg==WM_NCCREATE) SetWindowLongPtrW(w,GWLP_USERDATA,reinterpret_cast<LONG_PTR>(reinterpret_cast<CREATESTRUCTW*>(lp)->lpCreateParams));
    auto* p=reinterpret_cast<QueueEditor*>(GetWindowLongPtrW(w,GWLP_USERDATA));
    if(!p) return DefWindowProcW(w,msg,wp,lp);
    if(msg==WM_ERASEBKGND) { RECT r{}; GetClientRect(w,&r); FillRect(reinterpret_cast<HDC>(wp),&r,p->bg_); return TRUE; }
    if(msg==WM_CTLCOLORSTATIC || msg==WM_CTLCOLORLISTBOX) {
        HDC dc=reinterpret_cast<HDC>(wp); SetTextColor(dc,RGB(234,239,246)); SetBkColor(dc,RGB(23,26,31)); return reinterpret_cast<LRESULT>(p->bg_);
    }
    if(msg==WM_COMMAND) {
        const int id=LOWORD(wp);
        if(id==Up || id==Down) {
            int sel=static_cast<int>(SendMessageW(p->list_,LB_GETCURSEL,0,0));
            p->move(sel,sel+(id==Up?-1:1)); SetFocus(p->list_);
        } else if(id==Play) {
            std::vector<std::string> uris;
            for(const auto& t:p->items_) uris.push_back(t.uri);
            auto play=std::move(p->play_);
            DestroyWindow(w); if(play) play(std::move(uris));
        } else if(id==Cancel) DestroyWindow(w);
        return 0;
    }
    if(msg==WM_DESTROY) {
        p->hwnd_=p->list_=nullptr; p->drag_=-1; p->play_={};
        std::vector<TrackItem>().swap(p->items_);
        if(p->font_) DeleteObject(p->font_);
        if(p->bg_) DeleteObject(p->bg_);
        p->font_=nullptr; p->bg_=nullptr;
    }
    return DefWindowProcW(w,msg,wp,lp);
}
} // namespace sl
