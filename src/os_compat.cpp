#include "os_compat.h"

#include "win_util.h"

#include <sstream>

namespace hnknta2::os {
namespace {

using RtlGetVersionFn = LONG(WINAPI*)(OSVERSIONINFOEXW*);

constexpr wchar_t kIniSection[] = L"LegacyWarning";
constexpr wchar_t kIniKey[] = L"AcceptedWin7To81";

}  // namespace

std::wstring WindowsVersionInfo::DisplayName() const {
    if (major == 6 && minor == 1) {
        return L"Windows 7";
    }
    if (major == 6 && minor == 2) {
        return L"Windows 8";
    }
    if (major == 6 && minor == 3) {
        return L"Windows 8.1";
    }
    if (major == 10 && build >= 22000) {
        return L"Windows 11";
    }
    if (major == 10) {
        return L"Windows 10";
    }
    std::wostringstream oss;
    oss << L"Windows " << major << L"." << minor << L" (build " << build << L")";
    return oss.str();
}

WindowsVersionInfo DetectWindowsVersion() {
    WindowsVersionInfo info;
    HMODULE ntdll = GetModuleHandleW(L"ntdll.dll");
    if (ntdll) {
        auto rtlGetVersion =
            reinterpret_cast<RtlGetVersionFn>(GetProcAddress(ntdll, "RtlGetVersion"));
        if (rtlGetVersion) {
            OSVERSIONINFOEXW osvi = {};
            osvi.dwOSVersionInfoSize = sizeof(osvi);
            if (rtlGetVersion(&osvi) == 0) {
                info.major = osvi.dwMajorVersion;
                info.minor = osvi.dwMinorVersion;
                info.build = osvi.dwBuildNumber;
                return info;
            }
        }
    }

    // Fallback should not normally be needed on NT systems.
    info.major = 6;
    info.minor = 1;
    info.build = 7601;
    return info;
}

bool HasAcceptedLegacyWarning() {
    const auto iniPath = win::GetStateFilePath();
    return GetPrivateProfileIntW(kIniSection, kIniKey, 0, iniPath.c_str()) == 1;
}

void SaveAcceptedLegacyWarning() {
    const auto iniPath = win::GetStateFilePath();
    WritePrivateProfileStringW(kIniSection, kIniKey, L"1", iniPath.c_str());
}

bool ConfirmLegacyWarningIfNeeded(HWND owner, const WindowsVersionInfo& ver) {
    if (!ver.IsLegacyWindows()) {
        return true;
    }
    if (HasAcceptedLegacyWarning()) {
        return true;
    }

    std::wstring msg =
        L"Вы используете " + ver.DisplayName() +
        L".\n\n"
        L"Microsoft прекратила поддержку этой версии Windows и обновления безопасности "
        L"для Microsoft Edge WebView2 Runtime 109 (последняя совместимая версия, "
        L"содержит известные незакрытые уязвимости Chromium 109).\n\n"
        L"Продолжить запуск приложения на свой страх и риск?";

    const int choice = MessageBoxW(
        owner, msg.c_str(), L"HNKNTA2 Hub — Предупреждение безопасности",
        MB_YESNO | MB_ICONWARNING | MB_DEFBUTTON2);

    if (choice == IDYES) {
        SaveAcceptedLegacyWarning();
        return true;
    }

    MessageBoxW(
        owner,
        L"Без подтверждения вы не сможете использовать приложение на этой версии Windows.\n"
        L"Программа будет закрыта.",
        L"HNKNTA2 Hub", MB_OK | MB_ICONINFORMATION);
    return false;
}

}  // namespace hnknta2::os
