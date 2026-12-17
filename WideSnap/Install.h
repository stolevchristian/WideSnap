#pragma once

constexpr wchar_t kMainWindowClass[] = L"WideSnapMain";

// Register or remove the "run at logon with highest privileges" scheduled task.
// Both relaunch themselves through UAC when not elevated, and return a process exit code.
int InstallTask();
int UninstallTask();
