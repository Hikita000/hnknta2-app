#include "win_util.h"

#include "url_policy.h"

#include <dwmapi.h>
#include <shellapi.h>
#include <shlobj.h>
#include <wininet.h>

#include <cstring>

namespace hnknta2::win {
namespace {

using DwmSetWindowAttributeFn = HRESULT(WINAPI*)(HWND, DWORD, LPCVOID, DWORD);

constexpr DWORD kDwmwaUseImmersiveDarkModeOld = 19;
constexpr DWORD kDwmwaUseImmersiveDarkMode = 20;

}  // namespace

std::wstring Utf8ToWide(std::string_view utf8) {
    if (utf8.empty()) {
        return {};
    }
    const int needed = MultiByteToWideChar(
        CP_UTF8, 0, utf8.data(), static_cast<int>(utf8.size()), nullptr, 0);
    if (needed <= 0) {
        return {};
    }
    std::wstring wide(static_cast<std::size_t>(needed), L'\0');
    MultiByteToWideChar(CP_UTF8, 0, utf8.data(), static_cast<int>(utf8.size()),
                        wide.data(), needed);
    return wide;
}

std::string WideToUtf8(std::wstring_view wide) {
    if (wide.empty()) {
        return {};
    }
    const int needed = WideCharToMultiByte(
        CP_UTF8, 0, wide.data(), static_cast<int>(wide.size()),
        nullptr, 0, nullptr, nullptr);
    if (needed <= 0) {
        return {};
    }
    std::string utf8(static_cast<std::size_t>(needed), '\0');
    WideCharToMultiByte(CP_UTF8, 0, wide.data(), static_cast<int>(wide.size()),
                        utf8.data(), needed, nullptr, nullptr);
    return utf8;
}

std::filesystem::path GetAppDataDir() {
    PWSTR localAppData = nullptr;
    std::filesystem::path dir;
    if (SUCCEEDED(SHGetKnownFolderPath(FOLDERID_LocalAppData, 0, nullptr, &localAppData)) &&
        localAppData != nullptr) {
        dir = std::filesystem::path(localAppData) / L"HNKNTA2Hub";
        CoTaskMemFree(localAppData);
    } else {
        wchar_t tempPath[MAX_PATH] = {};
        GetTempPathW(MAX_PATH, tempPath);
        dir = std::filesystem::path(tempPath) / L"HNKNTA2Hub";
    }
    std::error_code ec;
    std::filesystem::create_directories(dir, ec);
    return dir;
}

std::filesystem::path GetWebView2DataDir() {
    auto dir = GetAppDataDir() / L"WebView2";
    std::error_code ec;
    std::filesystem::create_directories(dir, ec);
    return dir;
}

std::filesystem::path GetOfflineCacheDir() {
    auto dir = GetAppDataDir() / L"OfflineCache";
    std::error_code ec;
    std::filesystem::create_directories(dir, ec);
    return dir;
}

std::filesystem::path GetStateFilePath() {
    return GetAppDataDir() / L"state.ini";
}

bool CopyTextToClipboard(HWND owner, const std::wstring& text) {
    if (!OpenClipboard(owner)) {
        return false;
    }
    EmptyClipboard();

    const std::size_t bytes = (text.size() + 1) * sizeof(wchar_t);
    HGLOBAL mem = GlobalAlloc(GMEM_MOVEABLE, bytes);
    if (!mem) {
        CloseClipboard();
        return false;
    }
    void* locked = GlobalLock(mem);
    if (!locked) {
        GlobalFree(mem);
        CloseClipboard();
        return false;
    }
    std::memcpy(locked, text.c_str(), bytes);
    GlobalUnlock(mem);

    if (!SetClipboardData(CF_UNICODETEXT, mem)) {
        GlobalFree(mem);
        CloseClipboard();
        return false;
    }
    CloseClipboard();
    return true;
}

bool OpenExternalUrl(HWND owner, std::string_view rawUrl) {
    if (ClassifyNavigationUrl(rawUrl) != UrlAction::External) {
        return false;
    }
    const std::wstring wideUrl = Utf8ToWide(rawUrl);
    if (wideUrl.empty()) {
        return false;
    }
    const INT_PTR result = reinterpret_cast<INT_PTR>(
        ShellExecuteW(owner, L"open", wideUrl.c_str(), nullptr, nullptr, SW_SHOWNORMAL));
    return result > 32;
}

bool IsNetworkConnected() {
    DWORD flags = 0;
    return InternetGetConnectedState(&flags, 0) == TRUE;
}

void ApplyDarkTitleBarIfSupported(HWND hwnd) {
    // Load dwmapi dynamically so Windows 7 never fails on missing attributes or DLL issues.
    HMODULE dwm = LoadLibraryW(L"dwmapi.dll");
    if (!dwm) {
        return;
    }
    auto setAttr = reinterpret_cast<DwmSetWindowAttributeFn>(
        GetProcAddress(dwm, "DwmSetWindowAttribute"));
    if (setAttr) {
        const BOOL useDark = TRUE;
        if (FAILED(setAttr(hwnd, kDwmwaUseImmersiveDarkMode, &useDark, sizeof(useDark)))) {
            setAttr(hwnd, kDwmwaUseImmersiveDarkModeOld, &useDark, sizeof(useDark));
        }
    }
    FreeLibrary(dwm);
}

void CenterWindowOnScreen(HWND hwnd) {
    RECT rc = {};
    GetWindowRect(hwnd, &rc);
    const int width = rc.right - rc.left;
    const int height = rc.bottom - rc.top;

    MONITORINFO mi = {};
    mi.cbSize = sizeof(mi);
    HMONITOR mon = MonitorFromWindow(hwnd, MONITOR_DEFAULTTOPRIMARY);
    if (GetMonitorInfoW(mon, &mi)) {
        const int x = mi.rcWork.left + ((mi.rcWork.right - mi.rcWork.left) - width) / 2;
        const int y = mi.rcWork.top + ((mi.rcWork.bottom - mi.rcWork.top) - height) / 2;
        SetWindowPos(hwnd, nullptr, x, y, 0, 0,
                     SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE);
    }
}

HFONT CreateUiFont(int pointSize, bool bold) {
    HDC hdc = GetDC(nullptr);
    const int dpiY = hdc ? GetDeviceCaps(hdc, LOGPIXELSY) : 96;
    if (hdc) {
        ReleaseDC(nullptr, hdc);
    }
    const int height = -MulDiv(pointSize, dpiY, 72);
    return CreateFontW(height, 0, 0, 0, bold ? FW_SEMIBOLD : FW_NORMAL,
                       FALSE, FALSE, FALSE, DEFAULT_CHARSET,
                       OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS,
                       CLEARTYPE_QUALITY, DEFAULT_PITCH | FF_SWISS,
                       L"Segoe UI");
}

}  // namespace hnknta2::win
