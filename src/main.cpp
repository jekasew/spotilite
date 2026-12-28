#include <winsock2.h>
#include "ui_common.hpp"
#include <commctrl.h>
#include <objidl.h>
#include <gdiplus.h>
#include <cwchar>

namespace {
constexpr const wchar_t* kMutexName = L"Local\\SpotiLite_SingleInstance_Mutex";
}

int WINAPI wWinMain(HINSTANCE hInstance, HINSTANCE, PWSTR lpCmdLine, int nCmdShow) {
    SetProcessDPIAware();

    bool start_in_tray = (lpCmdLine && std::wcsstr(lpCmdLine, L"--tray") != nullptr);

    HANDLE hMutex = CreateMutexW(nullptr, TRUE, kMutexName);
    if (hMutex && GetLastError() == ERROR_ALREADY_EXISTS) {
        HWND existing = FindWindowW(L"SpotiLiteMainClass", L"SpotiLite");
        if (existing) {
            if (!start_in_tray) PostMessageW(existing, sl::WM_APP_SHOW_PLAYER, 0, 0);
        }
        CloseHandle(hMutex);
        return 0;
    }

    WSADATA wsa{};
    WSAStartup(MAKEWORD(2, 2), &wsa);

    INITCOMMONCONTROLSEX icc{sizeof(icc), ICC_STANDARD_CLASSES};
    InitCommonControlsEx(&icc);

    Gdiplus::GdiplusStartupInput gdip_in;
    ULONG_PTR gdip_token = 0;
    Gdiplus::GdiplusStartup(&gdip_token, &gdip_in, nullptr);

    {
        sl::MainWindow app;
        if (app.create(hInstance, nCmdShow, start_in_tray)) {
            MSG msg{};
            while (GetMessageW(&msg, nullptr, 0, 0) > 0) {
                HWND sh = app.settings_hwnd();
                if (sh && IsWindow(sh) && IsDialogMessageW(sh, &msg)) {
                    continue;
                }
                if (msg.hwnd == app.search_edit_hwnd() && msg.message == WM_KEYDOWN) {
                    if (msg.wParam == VK_RETURN) {
                        app.trigger_search_from_enter();
                        continue;
                    }
                    if (msg.wParam == VK_ESCAPE) {
                        SetFocus(app.hwnd());
                        continue;
                    }
                }
                if (msg.hwnd == app.filter_edit_hwnd() && msg.message == WM_KEYDOWN) {
                    if (msg.wParam == VK_ESCAPE || msg.wParam == VK_RETURN) {
                        if (msg.wParam == VK_ESCAPE) app.trigger_filter_escape();
                        SetFocus(app.hwnd());
                        continue;
                    }
                }
                if (msg.message == WM_KEYDOWN && (msg.hwnd == app.hwnd() || IsChild(app.hwnd(), msg.hwnd))) {
                    if (msg.wParam == VK_F8 || msg.wParam == VK_F9 ||
                        (msg.hwnd != app.search_edit_hwnd() && msg.hwnd != app.filter_edit_hwnd())) {
                        if (app.handle_window_keydown(msg.wParam)) {
                            continue;
                        }
                    }
                }
                TranslateMessage(&msg);
                DispatchMessageW(&msg);
            }
        }
    }

    Gdiplus::GdiplusShutdown(gdip_token);
    WSACleanup();
    if (hMutex) CloseHandle(hMutex);
    return 0;
}
