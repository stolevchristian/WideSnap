#include "Install.h"
#include "Snapper.h"
#include <shellapi.h>

namespace {

constexpr UINT WM_APP_TRAY = WM_APP + 10;
constexpr UINT kTrayId = 1;
enum : UINT { kCmdReset = 1, kCmdExit };

Snapper g_snapper;
UINT g_taskbarCreated = 0;

void AddTrayIcon(HWND hwnd) {
    NOTIFYICONDATAW nid{sizeof(nid)};
    nid.hWnd = hwnd;
    nid.uID = kTrayId;
    nid.uFlags = NIF_ICON | NIF_MESSAGE | NIF_TIP;
    nid.uCallbackMessage = WM_APP_TRAY;
    nid.hIcon = LoadIconW(nullptr, IDI_APPLICATION);
    wcscpy_s(nid.szTip, L"WideSnap");
    Shell_NotifyIconW(NIM_ADD, &nid);
}

void RemoveTrayIcon(HWND hwnd) {
    NOTIFYICONDATAW nid{sizeof(nid)};
    nid.hWnd = hwnd;
    nid.uID = kTrayId;
    Shell_NotifyIconW(NIM_DELETE, &nid);
}

void ShowTrayMenu(HWND hwnd) {
    HMENU menu = CreatePopupMenu();
    AppendMenuW(menu, MF_STRING | MF_GRAYED, 0, L"WideSnap");
    AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
    AppendMenuW(menu, MF_STRING, kCmdReset, L"Reset all layouts");
    AppendMenuW(menu, MF_STRING, kCmdExit, L"Exit");

    POINT pt;
    GetCursorPos(&pt);
    SetForegroundWindow(hwnd);  // otherwise the menu doesn't close when clicking elsewhere
    const UINT cmd = TrackPopupMenu(menu, TPM_RETURNCMD | TPM_RIGHTBUTTON | TPM_NONOTIFY, pt.x, pt.y, 0, hwnd, nullptr);
    PostMessageW(hwnd, WM_NULL, 0, 0);
    DestroyMenu(menu);

    if (cmd == kCmdReset)
        g_snapper.ResetLayouts();
    else if (cmd == kCmdExit)
        DestroyWindow(hwnd);
}

LRESULT CALLBACK WndProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    if (g_snapper.HandleMessage(msg, wp, lp))
        return 0;
    if (g_taskbarCreated && msg == g_taskbarCreated) {  // Explorer restarted
        AddTrayIcon(hwnd);
        return 0;
    }

    switch (msg) {
    case WM_APP_TRAY:
        if (LOWORD(lp) == WM_RBUTTONUP || LOWORD(lp) == WM_LBUTTONUP)
            ShowTrayMenu(hwnd);
        return 0;
    case WM_CLOSE:
        DestroyWindow(hwnd);
        return 0;
    case WM_DESTROY:
        g_snapper.Stop();
        RemoveTrayIcon(hwnd);
        PostQuitMessage(0);
        return 0;
    }
    return DefWindowProcW(hwnd, msg, wp, lp);
}

}  // namespace

int APIENTRY wWinMain(_In_ HINSTANCE instance, _In_opt_ HINSTANCE, _In_ PWSTR, _In_ int) {
    int argc = 0;
    LPWSTR* argv = CommandLineToArgvW(GetCommandLineW(), &argc);
    const bool install = argc > 1 && _wcsicmp(argv[1], L"--install") == 0;
    const bool uninstall = argc > 1 && _wcsicmp(argv[1], L"--uninstall") == 0;
    LocalFree(argv);
    if (install)
        return InstallTask();
    if (uninstall)
        return UninstallTask();

    SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);

    HANDLE mutex = CreateMutexW(nullptr, FALSE, L"Local\\WideSnap.Instance");
    if (GetLastError() == ERROR_ALREADY_EXISTS) {
        if (mutex)
            CloseHandle(mutex);
        return 0;
    }

    WNDCLASSEXW wc{sizeof(wc)};
    wc.lpfnWndProc = WndProc;
    wc.hInstance = instance;
    wc.lpszClassName = kMainWindowClass;
    RegisterClassExW(&wc);

    // Hidden top-level window (not message-only, so it receives the TaskbarCreated broadcast).
    HWND hwnd = CreateWindowExW(0, kMainWindowClass, L"WideSnap", WS_OVERLAPPED, 0, 0, 0, 0, nullptr, nullptr,
                                instance, nullptr);
    if (!hwnd)
        return 1;

    // When elevated, UIPI would otherwise drop these messages coming from the non-elevated Explorer.
    g_taskbarCreated = RegisterWindowMessageW(L"TaskbarCreated");
    ChangeWindowMessageFilterEx(hwnd, g_taskbarCreated, MSGFLT_ALLOW, nullptr);
    ChangeWindowMessageFilterEx(hwnd, WM_APP_TRAY, MSGFLT_ALLOW, nullptr);
    AddTrayIcon(hwnd);

    if (!g_snapper.Start(instance, hwnd)) {
        MessageBoxW(nullptr, L"Failed to install the window event hook.", L"WideSnap", MB_ICONERROR);
        DestroyWindow(hwnd);
    }

    MSG msg;
    while (GetMessageW(&msg, nullptr, 0, 0) > 0) {
        TranslateMessage(&msg);
        DispatchMessageW(&msg);
    }

    CloseHandle(mutex);
    return 0;
}
