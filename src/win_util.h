#pragma once

#include <windows.h>

#include <filesystem>
#include <string>
#include <string_view>

namespace hnknta2::win {

std::wstring Utf8ToWide(std::string_view utf8);
std::string WideToUtf8(std::wstring_view wide);

std::filesystem::path GetAppDataDir();
std::filesystem::path GetWebView2DataDir();
std::filesystem::path GetOfflineCacheDir();
std::filesystem::path GetStateFilePath();

bool CopyTextToClipboard(HWND owner, const std::wstring& text);
bool OpenExternalUrl(HWND owner, std::string_view rawUrl);
bool IsNetworkConnected();

void ApplyDarkTitleBarIfSupported(HWND hwnd);
void CenterWindowOnScreen(HWND hwnd);
HFONT CreateUiFont(int pointSize, bool bold = false);

}  // namespace hnknta2::win
