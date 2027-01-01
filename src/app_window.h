#pragma once

#include <windows.h>

#include "offline_cache.h"

#include <WebView2.h>
#include <wrl.h>

#include <atomic>
#include <memory>
#include <string>

namespace hnknta2::ui {

class AppWindow {
public:
    AppWindow();
    ~AppWindow();

    AppWindow(const AppWindow&) = delete;
    AppWindow& operator=(const AppWindow&) = delete;

    bool Create(HINSTANCE instance, int nCmdShow);
    HWND hwnd() const { return hwnd_; }

    static constexpr wchar_t kWindowClassName[] = L"HNKNTA2HubMainWindowClass";

private:
    static LRESULT CALLBACK StaticWndProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam);
    LRESULT HandleMessage(UINT msg, WPARAM wParam, LPARAM lParam);

    void InitWebView2();
    void ConfigureWebView();
    void RegisterWebViewEvents();
    void InjectAndroidBridgeScript();
    void ResizeWebView();
    void ToggleFullscreen();
    void NavigateHome(bool clearOfflineFallback);
    void ShowOfflineErrorPage();
    void HandleShareWebMessage(const std::wstring& sourceUri, const std::wstring& jsonMsg);
    void HandleOfflineWebResourceRequest(ICoreWebView2WebResourceRequestedEventArgs* args);
    void HandleWebResourceResponseReceived(ICoreWebView2WebResourceResponseReceivedEventArgs* args);
    bool HandleAcceleratorKey(UINT virtualKey, bool isKeyDown, bool altDown, bool ctrlDown);

    HWND hwnd_ = nullptr;
    HBRUSH bgBrush_ = nullptr;
    bool isFullscreen_ = false;
    WINDOWPLACEMENT savedPlacement_ = {};
    LONG_PTR savedStyle_ = 0;

    bool forceOfflineFallback_ = false;
    bool showingErrorPage_ = false;

    Microsoft::WRL::ComPtr<ICoreWebView2Environment> environment_;
    Microsoft::WRL::ComPtr<ICoreWebView2Controller> controller_;
    Microsoft::WRL::ComPtr<ICoreWebView2> webView_;

    std::shared_ptr<std::atomic<bool>> alive_;
    std::shared_ptr<OfflineCache> offlineCache_;
};

}  // namespace hnknta2::ui
