#include <winsock2.h>
#include "main_window.hpp"
#include <commctrl.h>
#include <objidl.h>
#include <gdiplus.h>

namespace {
constexpr const wchar_t* kMutexName = L"Local\\SpotiLite_SingleInstance_Mutex";
}

int WINAPI wWinMain(HINSTANCE hInstance, HINSTANCE, PWSTR, int nCmdShow) {
    SetProcessDPIAware();

    HANDLE hMutex = CreateMutexW(nullptr, TRUE, kMutexName);
    if (hMutex && GetLastError() == ERROR_ALREADY_EXISTS) {
        HWND existing = FindWindowW(L"SpotiLiteMainClass", L"SpotiLite");
        if (existing) {
            ShowWindow(existing, SW_SHOW);
            SetForegroundWindow(existing);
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
        if (app.create(hInstance, nCmdShow)) {
            MSG msg{};
            while (GetMessageW(&msg, nullptr, 0, 0) > 0) {
                if (msg.hwnd == app.search_edit_hwnd() && msg.message == WM_KEYDOWN && msg.wParam == VK_RETURN) {
                    app.trigger_search_from_enter();
                    continue;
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
