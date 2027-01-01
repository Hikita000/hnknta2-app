#include <windows.h>

#include "app_window.h"
#include "os_compat.h"
#include "webview_bootstrap.h"

namespace {

constexpr wchar_t kSingleInstanceMutexName[] = L"Local\\HNKNTA2HubSingleInstanceMutex";

void ActivateExistingWindow() {
    HWND existing = FindWindowW(hnknta2::ui::AppWindow::kWindowClassName, nullptr);
    if (!existing) {
        return;
    }
    if (IsIconic(existing)) {
        ShowWindow(existing, SW_RESTORE);
    }
    SetForegroundWindow(existing);
}

}  // namespace

int WINAPI wWinMain(HINSTANCE hInstance,
                    HINSTANCE /*hPrevInstance*/,
                    PWSTR /*pCmdLine*/,
                    int nCmdShow) {
    HANDLE mutex = CreateMutexW(nullptr, TRUE, kSingleInstanceMutexName);
    if (mutex && GetLastError() == ERROR_ALREADY_EXISTS) {
        ActivateExistingWindow();
        CloseHandle(mutex);
        return 0;
    }

    const HRESULT comHr = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
    if (FAILED(comHr)) {
        if (mutex) {
            CloseHandle(mutex);
        }
        return 1;
    }

    const auto osVer = hnknta2::os::DetectWindowsVersion();
    if (!osVer.IsSupported()) {
        MessageBoxW(
            nullptr,
            L"Эта версия Windows не поддерживается.\n"
            L"Минимальная требуемая версия: Windows 7 SP1 (x64).",
            L"HNKNTA2 Hub", MB_OK | MB_ICONERROR);
        CoUninitialize();
        if (mutex) {
            CloseHandle(mutex);
        }
        return 0;
    }

    // If WebView2 Runtime is missing, prompt (with Win 7/8/8.1 warning) and auto-install if accepted.
    if (!hnknta2::bootstrap::EnsureWebView2Runtime(nullptr, osVer)) {
        CoUninitialize();
        if (mutex) {
            CloseHandle(mutex);
        }
        return 0;
    }

    // If WebView2 was already installed on Win 7/8/8.1, confirm legacy security warning once.
    if (!hnknta2::os::ConfirmLegacyWarningIfNeeded(nullptr, osVer)) {
        CoUninitialize();
        if (mutex) {
            CloseHandle(mutex);
        }
        return 0;
    }

    int exitCode = 0;
    {
        hnknta2::ui::AppWindow window;
        if (!window.Create(hInstance, nCmdShow)) {
            MessageBoxW(
                nullptr,
                L"Не удалось создать главное окно приложения.",
                L"HNKNTA2 Hub — Ошибка", MB_OK | MB_ICONERROR);
            exitCode = 1;
        } else {
            MSG msg = {};
            while (GetMessageW(&msg, nullptr, 0, 0) > 0) {
                TranslateMessage(&msg);
                DispatchMessageW(&msg);
            }
            exitCode = static_cast<int>(msg.wParam);
        }
    }

    CoUninitialize();
    if (mutex) {
        CloseHandle(mutex);
    }
    return exitCode;
}
