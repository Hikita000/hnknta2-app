#include "app_window.h"

#include "resource.h"
#include "share_dialog.h"
#include "url_policy.h"
#include "win_util.h"

#include <shlwapi.h>
#include <wrl/event.h>

#include <algorithm>
#include <memory>
#include <string>
#include <vector>

namespace hnknta2::ui {
namespace {

using Microsoft::WRL::Callback;
using Microsoft::WRL::ComPtr;

constexpr COLORREF kBackgroundColor = RGB(0x09, 0x09, 0x0B);
constexpr int kDefaultWidth = 1200;
constexpr int kDefaultHeight = 800;
constexpr int kMinWidth = 480;
constexpr int kMinHeight = 600;

constexpr wchar_t kAndroidBridgeScript[] = LR"JS(
(function() {
    if (window.location && window.location.protocol !== 'https:') {
        return;
    }
    if (window.AndroidApp && typeof window.AndroidApp.share === 'function') {
        return;
    }
    Object.defineProperty(window, 'AndroidApp', {
        configurable: false,
        enumerable: true,
        writable: false,
        value: Object.freeze({
            share: function(title, text, url) {
                try {
                    if (window.chrome && window.chrome.webview) {
                        window.chrome.webview.postMessage(JSON.stringify({
                            type: 'share',
                            title: String(title || ''),
                            text: String(text || ''),
                            url: String(url || '')
                        }));
                    }
                } catch (e) {}
            }
        })
    });
})();
)JS";

constexpr wchar_t kOfflineErrorHtml[] = LR"HTML(
<!DOCTYPE html>
<html lang="ru">
<head>
<meta charset="utf-8">
<meta name="viewport" content="width=device-width,initial-scale=1">
<title>Нет подключения — HNKNTA2 Hub</title>
<style>
  html, body {
    margin: 0;
    padding: 0;
    height: 100%;
    background: #09090b;
    color: #f4f4f5;
    font-family: "Segoe UI", system-ui, -apple-system, sans-serif;
    display: flex;
    align-items: center;
    justify-content: center;
    user-select: none;
  }
  .card {
    max-width: 420px;
    padding: 32px;
    text-align: center;
    border: 1px solid #27272a;
    border-radius: 14px;
    background: #18181b;
  }
  h1 {
    margin: 0 0 12px;
    font-size: 20px;
    font-weight: 600;
  }
  p {
    margin: 0 0 24px;
    color: #a1a1aa;
    font-size: 14px;
    line-height: 1.5;
  }
  button {
    border: 0;
    border-radius: 8px;
    padding: 10px 20px;
    background: #f4f4f5;
    color: #09090b;
    font-size: 14px;
    font-weight: 600;
    cursor: pointer;
  }
  button:hover {
    background: #e4e4e7;
  }
</style>
</head>
<body>
  <div class="card">
    <h1>Нет подключения к интернету</h1>
    <p>Сохранённой офлайн-копии этой страницы пока нет. Проверьте соединение и повторите попытку.</p>
    <button onclick="retry()">Повторить попытку</button>
  </div>
  <script>
    function retry() {
      if (window.chrome && window.chrome.webview) {
        window.chrome.webview.postMessage(JSON.stringify({ type: 'retry' }));
      }
    }
  </script>
</body>
</html>
)HTML";

std::string TakeCoTaskStringUtf8(LPWSTR ptr) {
    if (!ptr) {
        return {};
    }
    std::string utf8 = win::WideToUtf8(ptr);
    CoTaskMemFree(ptr);
    return utf8;
}

std::wstring TakeCoTaskStringWide(LPWSTR ptr) {
    if (!ptr) {
        return {};
    }
    std::wstring wide(ptr);
    CoTaskMemFree(ptr);
    return wide;
}

std::string GetHeaderUtf8(ICoreWebView2HttpResponseHeaders* headers, const wchar_t* name) {
    if (!headers) {
        return {};
    }
    LPWSTR value = nullptr;
    if (SUCCEEDED(headers->GetHeader(name, &value)) && value) {
        return TakeCoTaskStringUtf8(value);
    }
    return {};
}

std::vector<std::uint8_t> ReadStreamBounded(IStream* stream, std::size_t maxBytes, bool& ok) {
    ok = false;
    if (!stream) {
        return {};
    }
    std::vector<std::uint8_t> data;
    std::uint8_t buffer[16384];
    while (true) {
        ULONG bytesRead = 0;
        const HRESULT hr = stream->Read(buffer, sizeof(buffer), &bytesRead);
        if (FAILED(hr)) {
            return {};
        }
        if (bytesRead == 0) {
            break;
        }
        if (data.size() + bytesRead > maxBytes) {
            return {};
        }
        data.insert(data.end(), buffer, buffer + bytesRead);
        if (hr == S_FALSE) {
            break;
        }
    }
    ok = !data.empty();
    return data;
}

}  // namespace

AppWindow::AppWindow()
    : alive_(std::make_shared<std::atomic<bool>>(true)),
      offlineCache_(std::make_shared<OfflineCache>(win::GetOfflineCacheDir())) {}

AppWindow::~AppWindow() {
    if (alive_) {
        alive_->store(false);
    }
    if (controller_) {
        controller_->Close();
        controller_.Reset();
    }
    webView_.Reset();
    environment_.Reset();
    if (bgBrush_) {
        DeleteObject(bgBrush_);
        bgBrush_ = nullptr;
    }
}

bool AppWindow::Create(HINSTANCE instance, int nCmdShow) {
    bgBrush_ = CreateSolidBrush(kBackgroundColor);

    WNDCLASSEXW wc = {};
    wc.cbSize = sizeof(wc);
    wc.style = CS_HREDRAW | CS_VREDRAW;
    wc.lpfnWndProc = StaticWndProc;
    wc.hInstance = instance;
    wc.hIcon = LoadIconW(instance, MAKEINTRESOURCEW(IDI_APP_ICON));
    if (!wc.hIcon) {
        wc.hIcon = LoadIconW(nullptr, IDI_APPLICATION);
    }
    wc.hIconSm = wc.hIcon;
    wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    wc.hbrBackground = bgBrush_;
    wc.lpszClassName = kWindowClassName;

    if (!RegisterClassExW(&wc) && GetLastError() != ERROR_CLASS_ALREADY_EXISTS) {
        return false;
    }

    hwnd_ = CreateWindowExW(
        0,
        kWindowClassName,
        L"HNKNTA2 Hub",
        WS_OVERLAPPEDWINDOW,
        CW_USEDEFAULT, CW_USEDEFAULT,
        kDefaultWidth, kDefaultHeight,
        nullptr, nullptr, instance, this);

    if (!hwnd_) {
        return false;
    }

    win::ApplyDarkTitleBarIfSupported(hwnd_);
    win::CenterWindowOnScreen(hwnd_);

    ShowWindow(hwnd_, nCmdShow);
    UpdateWindow(hwnd_);

    InitWebView2();
    return true;
}

LRESULT CALLBACK AppWindow::StaticWndProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam) {
    AppWindow* self = nullptr;
    if (msg == WM_NCCREATE) {
        auto* cs = reinterpret_cast<CREATESTRUCTW*>(lParam);
        self = reinterpret_cast<AppWindow*>(cs->lpCreateParams);
        SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(self));
        self->hwnd_ = hwnd;
    } else {
        self = reinterpret_cast<AppWindow*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
    }

    if (self) {
        return self->HandleMessage(msg, wParam, lParam);
    }
    return DefWindowProcW(hwnd, msg, wParam, lParam);
}

LRESULT AppWindow::HandleMessage(UINT msg, WPARAM wParam, LPARAM lParam) {
    switch (msg) {
        case WM_SIZE:
            ResizeWebView();
            return 0;

        case WM_GETMINMAXINFO: {
            auto* mmi = reinterpret_cast<MINMAXINFO*>(lParam);
            mmi->ptMinTrackSize.x = kMinWidth;
            mmi->ptMinTrackSize.y = kMinHeight;
            return 0;
        }

        case WM_SETFOCUS:
            if (controller_) {
                controller_->MoveFocus(COREWEBVIEW2_MOVE_FOCUS_REASON_PROGRAMMATIC);
            }
            return 0;

        case WM_XBUTTONUP:
            if (webView_) {
                const WORD button = GET_XBUTTON_WPARAM(wParam);
                if (button == XBUTTON1) {
                    BOOL canGoBack = FALSE;
                    if (SUCCEEDED(webView_->get_CanGoBack(&canGoBack)) && canGoBack) {
                        webView_->GoBack();
                    }
                    return TRUE;
                }
                if (button == XBUTTON2) {
                    BOOL canGoForward = FALSE;
                    if (SUCCEEDED(webView_->get_CanGoForward(&canGoForward)) && canGoForward) {
                        webView_->GoForward();
                    }
                    return TRUE;
                }
            }
            break;

        case WM_DESTROY:
            if (alive_) {
                alive_->store(false);
            }
            if (controller_) {
                controller_->Close();
                controller_.Reset();
            }
            webView_.Reset();
            environment_.Reset();
            PostQuitMessage(0);
            return 0;
    }
    return DefWindowProcW(hwnd_, msg, wParam, lParam);
}

void AppWindow::InitWebView2() {
    const std::wstring userDataDir = win::GetWebView2DataDir().wstring();
    const auto alive = alive_;

    const HRESULT hr = CreateCoreWebView2EnvironmentWithOptions(
        nullptr,
        userDataDir.c_str(),
        nullptr,
        Callback<ICoreWebView2CreateCoreWebView2EnvironmentCompletedHandler>(
            [this, alive](HRESULT envResult, ICoreWebView2Environment* env) -> HRESULT {
                if (!alive->load() || !hwnd_) {
                    return S_OK;
                }
                if (FAILED(envResult) || !env) {
                    MessageBoxW(
                        hwnd_,
                        L"Не удалось инициализировать Microsoft Edge WebView2.",
                        L"HNKNTA2 Hub — Ошибка",
                        MB_OK | MB_ICONERROR);
                    PostQuitMessage(1);
                    return envResult;
                }
                environment_ = env;

                const HRESULT ctrlHr = env->CreateCoreWebView2Controller(
                    hwnd_,
                    Callback<ICoreWebView2CreateCoreWebView2ControllerCompletedHandler>(
                        [this, alive](HRESULT ctrlResult, ICoreWebView2Controller* controller) -> HRESULT {
                            if (!alive->load() || !hwnd_) {
                                return S_OK;
                            }
                            if (FAILED(ctrlResult) || !controller) {
                                MessageBoxW(
                                    hwnd_,
                                    L"Не удалось создать окно браузера WebView2.",
                                    L"HNKNTA2 Hub — Ошибка",
                                    MB_OK | MB_ICONERROR);
                                PostQuitMessage(1);
                                return ctrlResult;
                            }
                            controller_ = controller;
                            controller_->get_CoreWebView2(&webView_);
                            if (!webView_) {
                                PostQuitMessage(1);
                                return E_FAIL;
                            }

                            ConfigureWebView();
                            InjectAndroidBridgeScript();
                            RegisterWebViewEvents();
                            ResizeWebView();

                            if (!win::IsNetworkConnected()) {
                                forceOfflineFallback_ = true;
                            }
                            NavigateHome(false);
                            return S_OK;
                        })
                        .Get());

                return ctrlHr;
            })
            .Get());

    if (FAILED(hr)) {
        MessageBoxW(
            hwnd_,
            L"Не удалось запустить WebView2 Runtime.",
            L"HNKNTA2 Hub — Ошибка",
            MB_OK | MB_ICONERROR);
        PostQuitMessage(1);
    }
}

void AppWindow::ConfigureWebView() {
    ComPtr<ICoreWebView2Settings> settings;
    if (SUCCEEDED(webView_->get_Settings(&settings)) && settings) {
        settings->put_IsScriptEnabled(TRUE);
        settings->put_IsWebMessageEnabled(TRUE);
        settings->put_AreDefaultScriptDialogsEnabled(TRUE);
        settings->put_IsStatusBarEnabled(FALSE);
        settings->put_AreDevToolsEnabled(FALSE);
        settings->put_AreDefaultContextMenusEnabled(TRUE);
    }

    // Match dark background while the page initially paints.
    ComPtr<ICoreWebView2Controller2> controller2;
    if (SUCCEEDED(controller_.As(&controller2)) && controller2) {
        COREWEBVIEW2_COLOR bg = {255, 0x09, 0x09, 0x0B};
        controller2->put_DefaultBackgroundColor(bg);
    }
}

void AppWindow::InjectAndroidBridgeScript() {
    webView_->AddScriptToExecuteOnDocumentCreated(kAndroidBridgeScript, nullptr);
}

void AppWindow::RegisterWebViewEvents() {
    EventRegistrationToken token = {};

    // Intercept top-level navigations: HTTPS internal only, whitelisted external schemes, block rest.
    webView_->add_NavigationStarting(
        Callback<ICoreWebView2NavigationStartingEventHandler>(
            [this](ICoreWebView2*, ICoreWebView2NavigationStartingEventArgs* args) -> HRESULT {
                LPWSTR uriRaw = nullptr;
                if (FAILED(args->get_Uri(&uriRaw)) || !uriRaw) {
                    return S_OK;
                }
                const std::string uri = TakeCoTaskStringUtf8(uriRaw);

                if (uri == "about:blank" && showingErrorPage_) {
                    return S_OK;
                }

                const UrlAction action = ClassifyNavigationUrl(uri);
                if (action == UrlAction::Internal) {
                    showingErrorPage_ = false;
                    return S_OK;
                }
                args->put_Cancel(TRUE);
                if (action == UrlAction::External) {
                    win::OpenExternalUrl(hwnd_, uri);
                }
                return S_OK;
            })
            .Get(),
        &token);

    // Handle target="_blank" / window.open() using the same strict URL policy.
    webView_->add_NewWindowRequested(
        Callback<ICoreWebView2NewWindowRequestedEventHandler>(
            [this](ICoreWebView2*, ICoreWebView2NewWindowRequestedEventArgs* args) -> HRESULT {
                args->put_Handled(TRUE);
                LPWSTR uriRaw = nullptr;
                if (FAILED(args->get_Uri(&uriRaw)) || !uriRaw) {
                    return S_OK;
                }
                const std::string uri = TakeCoTaskStringUtf8(uriRaw);
                const UrlAction action = ClassifyNavigationUrl(uri);
                if (action == UrlAction::Internal) {
                    showingErrorPage_ = false;
                    webView_->Navigate(win::Utf8ToWide(uri).c_str());
                } else if (action == UrlAction::External) {
                    win::OpenExternalUrl(hwnd_, uri);
                }
                return S_OK;
            })
            .Get(),
        &token);

    // JS bridge receiver for window.AndroidApp.share() and offline retry button.
    webView_->add_WebMessageReceived(
        Callback<ICoreWebView2WebMessageReceivedEventHandler>(
            [this](ICoreWebView2*, ICoreWebView2WebMessageReceivedEventArgs* args) -> HRESULT {
                LPWSTR sourceRaw = nullptr;
                LPWSTR msgRaw = nullptr;
                const HRESULT hrSource = args->get_Source(&sourceRaw);
                const HRESULT hrMsg = args->get_WebMessageAsJson(&msgRaw);
                const std::wstring source = SUCCEEDED(hrSource) ? TakeCoTaskStringWide(sourceRaw) : L"";
                const std::wstring msg = SUCCEEDED(hrMsg) ? TakeCoTaskStringWide(msgRaw) : L"";
                if (source.empty() || msg.empty()) {
                    return S_OK;
                }
                HandleShareWebMessage(source, msg);
                return S_OK;
            })
            .Get(),
        &token);

    // Handle navigation failures by falling back to local offline cache or error page.
    webView_->add_NavigationCompleted(
        Callback<ICoreWebView2NavigationCompletedEventHandler>(
            [this](ICoreWebView2*, ICoreWebView2NavigationCompletedEventArgs* args) -> HRESULT {
                BOOL isSuccess = FALSE;
                args->get_IsSuccess(&isSuccess);
                if (isSuccess) {
                    return S_OK;
                }

                COREWEBVIEW2_WEB_ERROR_STATUS errStatus = COREWEBVIEW2_WEB_ERROR_STATUS_UNKNOWN;
                args->get_WebErrorStatus(&errStatus);
                if (errStatus == COREWEBVIEW2_WEB_ERROR_STATUS_OPERATION_CANCELED) {
                    return S_OK;
                }

                LPWSTR srcRaw = nullptr;
                std::string currentUrl;
                if (SUCCEEDED(webView_->get_Source(&srcRaw)) && srcRaw) {
                    currentUrl = TakeCoTaskStringUtf8(srcRaw);
                }
                if (currentUrl.empty() || currentUrl == "about:blank") {
                    currentUrl = std::string(kAppHomeUrl);
                }

                if (!forceOfflineFallback_ && offlineCache_->Get(currentUrl).has_value()) {
                    forceOfflineFallback_ = true;
                    webView_->Navigate(win::Utf8ToWide(currentUrl).c_str());
                    return S_OK;
                }

                ShowOfflineErrorPage();
                return S_OK;
            })
            .Get(),
        &token);

    // Two-level offline cache: intercept requests for nikita2.pp.ua when offline.
    webView_->AddWebResourceRequestedFilter(
        L"https://nikita2.pp.ua/*", COREWEBVIEW2_WEB_RESOURCE_CONTEXT_ALL);
    webView_->AddWebResourceRequestedFilter(
        L"https://*.nikita2.pp.ua/*", COREWEBVIEW2_WEB_RESOURCE_CONTEXT_ALL);

    webView_->add_WebResourceRequested(
        Callback<ICoreWebView2WebResourceRequestedEventHandler>(
            [this](ICoreWebView2*, ICoreWebView2WebResourceRequestedEventArgs* args) -> HRESULT {
                HandleOfflineWebResourceRequest(args);
                return S_OK;
            })
            .Get(),
        &token);

    // Save successful GET responses from nikita2.pp.ua (respecting Cache-Control: no-store).
    ComPtr<ICoreWebView2_2> webView2;
    if (SUCCEEDED(webView_.As(&webView2)) && webView2) {
        webView2->add_WebResourceResponseReceived(
            Callback<ICoreWebView2WebResourceResponseReceivedEventHandler>(
                [this](ICoreWebView2*,
                       ICoreWebView2WebResourceResponseReceivedEventArgs* args) -> HRESULT {
                    HandleWebResourceResponseReceived(args);
                    return S_OK;
                })
                .Get(),
            &token);
    }

    // Keyboard shortcuts (F5, Ctrl+R, Alt+Left, Alt+Right, F11).
    controller_->add_AcceleratorKeyPressed(
        Callback<ICoreWebView2AcceleratorKeyPressedEventHandler>(
            [this](ICoreWebView2Controller*,
                   ICoreWebView2AcceleratorKeyPressedEventArgs* args) -> HRESULT {
                COREWEBVIEW2_KEY_EVENT_KIND kind = COREWEBVIEW2_KEY_EVENT_KIND_KEY_DOWN;
                UINT vk = 0;
                args->get_KeyEventKind(&kind);
                args->get_VirtualKey(&vk);
                const bool isKeyDown = (kind == COREWEBVIEW2_KEY_EVENT_KIND_KEY_DOWN ||
                                        kind == COREWEBVIEW2_KEY_EVENT_KIND_SYSTEM_KEY_DOWN);
                const bool altDown = (GetKeyState(VK_MENU) & 0x8000) != 0;
                const bool ctrlDown = (GetKeyState(VK_CONTROL) & 0x8000) != 0;
                if (HandleAcceleratorKey(vk, isKeyDown, altDown, ctrlDown)) {
                    args->put_Handled(TRUE);
                }
                return S_OK;
            })
            .Get(),
        &token);
}

void AppWindow::ResizeWebView() {
    if (!controller_ || !hwnd_) {
        return;
    }
    RECT bounds = {};
    GetClientRect(hwnd_, &bounds);
    controller_->put_Bounds(bounds);
}

void AppWindow::ToggleFullscreen() {
    if (!hwnd_) {
        return;
    }
    if (!isFullscreen_) {
        savedStyle_ = GetWindowLongPtrW(hwnd_, GWL_STYLE);
        savedPlacement_.length = sizeof(savedPlacement_);
        GetWindowPlacement(hwnd_, &savedPlacement_);

        MONITORINFO mi = {};
        mi.cbSize = sizeof(mi);
        if (GetMonitorInfoW(MonitorFromWindow(hwnd_, MONITOR_DEFAULTTOPRIMARY), &mi)) {
            SetWindowLongPtrW(hwnd_, GWL_STYLE, savedStyle_ & ~WS_OVERLAPPEDWINDOW);
            SetWindowPos(hwnd_, HWND_TOP,
                         mi.rcMonitor.left, mi.rcMonitor.top,
                         mi.rcMonitor.right - mi.rcMonitor.left,
                         mi.rcMonitor.bottom - mi.rcMonitor.top,
                         SWP_NOOWNERZORDER | SWP_FRAMECHANGED);
            isFullscreen_ = true;
        }
    } else {
        SetWindowLongPtrW(hwnd_, GWL_STYLE, savedStyle_);
        SetWindowPlacement(hwnd_, &savedPlacement_);
        SetWindowPos(hwnd_, nullptr, 0, 0, 0, 0,
                     SWP_NOMOVE | SWP_NOSIZE | SWP_NOZORDER |
                     SWP_NOOWNERZORDER | SWP_FRAMECHANGED);
        isFullscreen_ = false;
    }
}

void AppWindow::NavigateHome(bool clearOfflineFallback) {
    if (!webView_) {
        return;
    }
    if (clearOfflineFallback) {
        forceOfflineFallback_ = !win::IsNetworkConnected();
    }
    showingErrorPage_ = false;
    webView_->Navigate(win::Utf8ToWide(kAppHomeUrl).c_str());
}

void AppWindow::ShowOfflineErrorPage() {
    if (!webView_) {
        return;
    }
    showingErrorPage_ = true;
    webView_->NavigateToString(kOfflineErrorHtml);
}

void AppWindow::HandleShareWebMessage(const std::wstring& sourceUri,
                                      const std::wstring& jsonMsg) {
    // WebMessageAsJson wraps JSON strings in quotes when postMessage receives a string.
    std::string rawJson = win::WideToUtf8(jsonMsg);
    if (rawJson.size() >= 2 && rawJson.front() == '"' && rawJson.back() == '"') {
        // Unwrap stringified JSON sent by window.chrome.webview.postMessage(JSON.stringify(...)).
        std::string unwrapped;
        unwrapped.reserve(rawJson.size());
        for (std::size_t i = 1; i + 1 < rawJson.size(); ++i) {
            if (rawJson[i] == '\\' && i + 2 < rawJson.size()) {
                const char next = rawJson[++i];
                switch (next) {
                    case '"': unwrapped.push_back('"'); break;
                    case '\\': unwrapped.push_back('\\'); break;
                    case '/': unwrapped.push_back('/'); break;
                    case 'n': unwrapped.push_back('\n'); break;
                    case 'r': unwrapped.push_back('\r'); break;
                    case 't': unwrapped.push_back('\t'); break;
                    case 'b': unwrapped.push_back('\b'); break;
                    case 'f': unwrapped.push_back('\f'); break;
                    default:
                        unwrapped.push_back('\\');
                        unwrapped.push_back(next);
                        break;
                }
            } else {
                unwrapped.push_back(rawJson[i]);
            }
        }
        rawJson = std::move(unwrapped);
    }

    const std::string sourceUtf8 = win::WideToUtf8(sourceUri);

    // Retry button is allowed only from our built-in offline error page.
    if (showingErrorPage_ && sourceUtf8 == "about:blank" &&
        rawJson.find("\"type\":\"retry\"") != std::string::npos) {
        NavigateHome(true);
        return;
    }

    if (!IsAllowedOrigin(sourceUtf8)) {
        return;
    }

    auto payload = ParseShareMessageJson(rawJson);
    if (!payload.has_value()) {
        return;
    }

    ShowShareDialog(hwnd_, *payload);
}

void AppWindow::HandleOfflineWebResourceRequest(
    ICoreWebView2WebResourceRequestedEventArgs* args) {
    if (!environment_ || (!forceOfflineFallback_ && win::IsNetworkConnected())) {
        return;
    }

    ComPtr<ICoreWebView2WebResourceRequest> req;
    if (FAILED(args->get_Request(&req)) || !req) {
        return;
    }

    LPWSTR methodRaw = nullptr;
    if (FAILED(req->get_Method(&methodRaw)) || !methodRaw) {
        return;
    }
    const std::string method = TakeCoTaskStringUtf8(methodRaw);
    if (method != "GET" && method != "get") {
        return;
    }

    LPWSTR uriRaw = nullptr;
    if (FAILED(req->get_Uri(&uriRaw)) || !uriRaw) {
        return;
    }
    const std::string uri = TakeCoTaskStringUtf8(uriRaw);

    const auto cached = offlineCache_->Get(uri);
    if (!cached.has_value()) {
        return;
    }

    ComPtr<IStream> stream;
    stream.Attach(SHCreateMemStream(cached->body.data(),
                                    static_cast<UINT>(cached->body.size())));
    if (!stream) {
        return;
    }

    const std::wstring headers =
        L"Content-Type: " + win::Utf8ToWide(cached->contentType) +
        L"\r\nX-HNKNTA2-Cache: offline\r\n";

    ComPtr<ICoreWebView2WebResourceResponse> response;
    if (SUCCEEDED(environment_->CreateWebResourceResponse(
            stream.Get(), 200, L"OK", headers.c_str(), &response)) &&
        response) {
        args->put_Response(response.Get());
    }
}

void AppWindow::HandleWebResourceResponseReceived(
    ICoreWebView2WebResourceResponseReceivedEventArgs* args) {
    ComPtr<ICoreWebView2WebResourceRequest> req;
    ComPtr<ICoreWebView2WebResourceResponseView> resp;
    if (FAILED(args->get_Request(&req)) || !req ||
        FAILED(args->get_Response(&resp)) || !resp) {
        return;
    }

    LPWSTR methodRaw = nullptr;
    LPWSTR uriRaw = nullptr;
    if (FAILED(req->get_Method(&methodRaw)) || !methodRaw ||
        FAILED(req->get_Uri(&uriRaw)) || !uriRaw) {
        if (methodRaw) CoTaskMemFree(methodRaw);
        if (uriRaw) CoTaskMemFree(uriRaw);
        return;
    }
    const std::string method = TakeCoTaskStringUtf8(methodRaw);
    const std::string uri = TakeCoTaskStringUtf8(uriRaw);

    int statusCode = 0;
    resp->get_StatusCode(&statusCode);

    ComPtr<ICoreWebView2HttpResponseHeaders> headers;
    if (FAILED(resp->get_Headers(&headers))) {
        headers.Reset();
    }
    const std::string cacheControl = GetHeaderUtf8(headers.Get(), L"Cache-Control");
    const std::string contentType = GetHeaderUtf8(headers.Get(), L"Content-Type");

    if (!ShouldCacheResponse(uri, statusCode, method, cacheControl, 1)) {
        return;
    }

    // Never re-save responses that we ourselves served from offline cache.
    if (!GetHeaderUtf8(headers.Get(), L"X-HNKNTA2-Cache").empty()) {
        return;
    }

    const auto cache = offlineCache_;
    const auto alive = alive_;
    resp->GetContent(
        Callback<ICoreWebView2WebResourceResponseViewGetContentCompletedHandler>(
            [cache, alive, uri, contentType](HRESULT hr, IStream* stream) -> HRESULT {
                if (!alive->load() || FAILED(hr) || !stream) {
                    return S_OK;
                }
                bool ok = false;
                auto bytes = ReadStreamBounded(stream, kDefaultMaxCacheEntryBytes, ok);
                if (ok && ShouldCacheResponse(uri, 200, "GET", "", bytes.size())) {
                    cache->Put(uri, contentType, bytes);
                }
                return S_OK;
            })
            .Get());
}

bool AppWindow::HandleAcceleratorKey(UINT virtualKey,
                                     bool isKeyDown,
                                     bool altDown,
                                     bool ctrlDown) {
    if (!isKeyDown || !webView_) {
        return false;
    }

    if (virtualKey == VK_F5 || (ctrlDown && (virtualKey == 'R' || virtualKey == 'r'))) {
        forceOfflineFallback_ = !win::IsNetworkConnected();
        if (showingErrorPage_) {
            NavigateHome(true);
        } else {
            webView_->Reload();
        }
        return true;
    }

    if (altDown && virtualKey == VK_LEFT) {
        BOOL canGoBack = FALSE;
        if (SUCCEEDED(webView_->get_CanGoBack(&canGoBack)) && canGoBack) {
            webView_->GoBack();
            return true;
        }
    }

    if (altDown && virtualKey == VK_RIGHT) {
        BOOL canGoForward = FALSE;
        if (SUCCEEDED(webView_->get_CanGoForward(&canGoForward)) && canGoForward) {
            webView_->GoForward();
            return true;
        }
    }

    if (virtualKey == VK_F11) {
        ToggleFullscreen();
        return true;
    }

    return false;
}

}  // namespace hnknta2::ui
