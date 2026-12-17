#pragma once
#include <windows.h>
#include <cstdio>

// Debug output, visible in Visual Studio's Output window or Sysinternals DebugView.
template <typename... Args>
void Log(const wchar_t* format, Args... args) {
    wchar_t buffer[512];
    _snwprintf_s(buffer, _countof(buffer), _TRUNCATE, format, args...);
    OutputDebugStringW(L"[WideSnap] ");
    OutputDebugStringW(buffer);
    OutputDebugStringW(L"\n");
}
