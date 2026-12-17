#include "Install.h"
#include <windows.h>
#include <shellapi.h>
#define SECURITY_WIN32
#include <security.h>
#include <cstdio>
#include <string>

#pragma comment(lib, "Secur32.lib")

namespace {

constexpr wchar_t kTaskName[] = L"WideSnap";

std::wstring ExePath() {
    wchar_t buffer[MAX_PATH * 4];
    const DWORD length = GetModuleFileNameW(nullptr, buffer, _countof(buffer));
    return {buffer, length};
}

std::wstring SchtasksPath() {
    wchar_t buffer[MAX_PATH];
    const UINT length = GetSystemDirectoryW(buffer, _countof(buffer));
    return std::wstring(buffer, length) + L"\\schtasks.exe";
}

std::wstring CurrentUser() {
    wchar_t buffer[512];
    ULONG size = _countof(buffer);
    return GetUserNameExW(NameSamCompatible, buffer, &size) ? buffer : L"";
}

std::wstring XmlEscape(const std::wstring& text) {
    std::wstring out;
    for (wchar_t c : text) {
        switch (c) {
        case L'&': out += L"&amp;"; break;
        case L'<': out += L"&lt;"; break;
        case L'>': out += L"&gt;"; break;
        case L'"': out += L"&quot;"; break;
        default: out += c;
        }
    }
    return out;
}

bool IsElevated() {
    HANDLE token = nullptr;
    TOKEN_ELEVATION elevation{};
    DWORD size = 0;
    bool elevated = false;
    if (OpenProcessToken(GetCurrentProcess(), TOKEN_QUERY, &token)) {
        if (GetTokenInformation(token, TokenElevation, &elevation, sizeof(elevation), &size))
            elevated = elevation.TokenIsElevated != 0;
        CloseHandle(token);
    }
    return elevated;
}

int RelaunchElevated(const wchar_t* args) {
    const std::wstring exe = ExePath();
    SHELLEXECUTEINFOW sei{sizeof(sei)};
    sei.fMask = SEE_MASK_NOCLOSEPROCESS;
    sei.lpVerb = L"runas";
    sei.lpFile = exe.c_str();
    sei.lpParameters = args;
    sei.nShow = SW_NORMAL;
    if (!ShellExecuteExW(&sei))
        return 1;  // includes declining the UAC prompt

    WaitForSingleObject(sei.hProcess, INFINITE);
    DWORD code = 1;
    GetExitCodeProcess(sei.hProcess, &code);
    CloseHandle(sei.hProcess);
    return static_cast<int>(code);
}

DWORD Run(std::wstring commandLine) {
    STARTUPINFOW si{sizeof(si)};
    PROCESS_INFORMATION pi{};
    if (!CreateProcessW(nullptr, commandLine.data(), nullptr, nullptr, FALSE, CREATE_NO_WINDOW, nullptr, nullptr, &si,
                        &pi))
        return GetLastError();

    WaitForSingleObject(pi.hProcess, INFINITE);
    DWORD code = 1;
    GetExitCodeProcess(pi.hProcess, &code);
    CloseHandle(pi.hThread);
    CloseHandle(pi.hProcess);
    return code;
}

DWORD Schtasks(const std::wstring& args) {
    return Run(L"\"" + SchtasksPath() + L"\" " + args);
}

// Asks a running instance to exit and waits briefly for it.
void CloseRunningInstance() {
    for (int i = 0; i < 40; ++i) {
        HWND hwnd = FindWindowW(kMainWindowClass, nullptr);
        if (!hwnd)
            return;
        if (i == 0)
            PostMessageW(hwnd, WM_CLOSE, 0, 0);
        Sleep(50);
    }
}

std::wstring TaskXml(const std::wstring& exe, const std::wstring& user) {
    // Priority 4 is normal; the scheduler's default of 7 runs the process below normal priority,
    // which is bad for something sitting on the input path.
    return LR"(<?xml version="1.0" encoding="UTF-16"?>
<Task version="1.2" xmlns="http://schemas.microsoft.com/windows/2004/02/mit/task">
  <RegistrationInfo>
    <Description>WideSnap window zones</Description>
  </RegistrationInfo>
  <Triggers>
    <LogonTrigger>
      <Enabled>true</Enabled>
      <UserId>)" + XmlEscape(user) + LR"(</UserId>
    </LogonTrigger>
  </Triggers>
  <Principals>
    <Principal id="Author">
      <UserId>)" + XmlEscape(user) + LR"(</UserId>
      <LogonType>InteractiveToken</LogonType>
      <RunLevel>HighestAvailable</RunLevel>
    </Principal>
  </Principals>
  <Settings>
    <MultipleInstancesPolicy>IgnoreNew</MultipleInstancesPolicy>
    <DisallowStartIfOnBatteries>false</DisallowStartIfOnBatteries>
    <StopIfGoingOnBatteries>false</StopIfGoingOnBatteries>
    <AllowHardTerminate>true</AllowHardTerminate>
    <StartWhenAvailable>false</StartWhenAvailable>
    <RunOnlyIfNetworkAvailable>false</RunOnlyIfNetworkAvailable>
    <IdleSettings>
      <StopOnIdleEnd>false</StopOnIdleEnd>
      <RestartOnIdle>false</RestartOnIdle>
    </IdleSettings>
    <AllowStartOnDemand>true</AllowStartOnDemand>
    <Enabled>true</Enabled>
    <Hidden>false</Hidden>
    <RunOnlyIfIdle>false</RunOnlyIfIdle>
    <WakeToRun>false</WakeToRun>
    <ExecutionTimeLimit>PT0S</ExecutionTimeLimit>
    <Priority>4</Priority>
  </Settings>
  <Actions Context="Author">
    <Exec>
      <Command>")" + XmlEscape(exe) + LR"("</Command>
    </Exec>
  </Actions>
</Task>
)";
}

bool WriteUtf16File(const std::wstring& path, const std::wstring& text) {
    HANDLE file = CreateFileW(path.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_TEMPORARY, nullptr);
    if (file == INVALID_HANDLE_VALUE)
        return false;
    const wchar_t bom = 0xFEFF;
    DWORD written = 0;
    bool ok = WriteFile(file, &bom, sizeof(bom), &written, nullptr) &&
              WriteFile(file, text.data(), static_cast<DWORD>(text.size() * sizeof(wchar_t)), &written, nullptr);
    CloseHandle(file);
    return ok;
}

}  // namespace

int InstallTask() {
    if (!IsElevated())
        return RelaunchElevated(L"--install");

    const std::wstring exe = ExePath();
    const std::wstring user = CurrentUser();
    if (user.empty()) {
        MessageBoxW(nullptr, L"Could not determine the current user name.", L"WideSnap", MB_ICONERROR);
        return 1;
    }

    wchar_t tempDir[MAX_PATH], xmlPath[MAX_PATH]{};
    if (!GetTempPathW(_countof(tempDir), tempDir) || !GetTempFileNameW(tempDir, L"wsn", 0, xmlPath) ||
        !WriteUtf16File(xmlPath, TaskXml(exe, user))) {
        if (xmlPath[0])
            DeleteFileW(xmlPath);  // GetTempFileName already created the file
        MessageBoxW(nullptr, L"Could not write the task definition to the temp folder.", L"WideSnap", MB_ICONERROR);
        return 1;
    }

    const DWORD code = Schtasks(std::wstring(L"/Create /F /TN \"") + kTaskName + L"\" /XML \"" + xmlPath + L"\"");
    DeleteFileW(xmlPath);
    if (code != 0) {
        wchar_t message[128];
        swprintf_s(message, L"schtasks /Create failed with exit code %lu.", code);
        MessageBoxW(nullptr, message, L"WideSnap", MB_ICONERROR);
        return static_cast<int>(code);
    }

    // Replace any instance started by hand with one started by the task (elevated).
    CloseRunningInstance();
    Schtasks(std::wstring(L"/Run /TN \"") + kTaskName + L"\"");

    const std::wstring message = L"WideSnap is now running and will start as administrator every time you log on.\n\n"
                                 L"The task points at:\n" + exe +
                                 L"\n\nIf you move the exe, run --install again from the new location.";
    MessageBoxW(nullptr, message.c_str(), L"WideSnap", MB_ICONINFORMATION);
    return 0;
}

int UninstallTask() {
    if (!IsElevated())
        return RelaunchElevated(L"--uninstall");

    const DWORD code = Schtasks(std::wstring(L"/Delete /F /TN \"") + kTaskName + L"\"");
    CloseRunningInstance();
    MessageBoxW(nullptr,
                code == 0 ? L"WideSnap was removed from startup and stopped."
                          : L"No WideSnap startup task was found. Any running instance was stopped.",
                L"WideSnap", MB_ICONINFORMATION);
    return 0;
}
