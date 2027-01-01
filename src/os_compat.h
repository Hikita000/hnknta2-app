#pragma once

#include <windows.h>

#include <string>

namespace hnknta2::os {

struct WindowsVersionInfo {
    DWORD major = 0;
    DWORD minor = 0;
    DWORD build = 0;

    bool IsSupported() const {
        return major > 6 || (major == 6 && minor >= 1);
    }

    // Windows 7 (6.1), Windows 8 (6.2), Windows 8.1 (6.3).
    bool IsLegacyWindows() const {
        return major == 6 && (minor == 1 || minor == 2 || minor == 3);
    }

    bool IsWindows10OrNewer() const {
        return major >= 10;
    }

    std::wstring DisplayName() const;
};

WindowsVersionInfo DetectWindowsVersion();

bool HasAcceptedLegacyWarning();
void SaveAcceptedLegacyWarning();

// Returns true if user accepts risk and wants to continue; false if app should exit.
bool ConfirmLegacyWarningIfNeeded(HWND owner, const WindowsVersionInfo& ver);

}  // namespace hnknta2::os
