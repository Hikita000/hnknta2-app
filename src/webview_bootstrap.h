#pragma once

#include <windows.h>

#include "os_compat.h"

#include <string>

namespace hnknta2::bootstrap {

std::wstring GetInstalledWebView2Version();

// Ensures a compatible WebView2 Runtime is installed.
// - On Win 7/8/8.1 with missing Runtime: warns about EOL OS & Chromium 109 risks, offers auto-install.
// - On Win 10/11 with missing Runtime: offers auto-install of Evergreen WebView2 Runtime.
// - If user clicks No: informs user app cannot run and returns false.
// - If user clicks Yes: downloads official Microsoft Evergreen Bootstrapper over HTTPS,
//   verifies Authenticode signature (Microsoft Corporation), runs installer, and re-verifies.
bool EnsureWebView2Runtime(HWND owner, const os::WindowsVersionInfo& osVer);

}  // namespace hnknta2::bootstrap
