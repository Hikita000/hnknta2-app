#include "share_dialog.h"

#include "win_util.h"

#include <string>

namespace hnknta2::ui {
namespace {

constexpr int kIdBtnCopyUrl = 2001;
constexpr int kIdBtnCopyAll = 2002;
constexpr int kIdBtnTelegram = 2003;
constexpr int kIdBtnClose = 2004;
constexpr int kIdStatus = 2005;

constexpr wchar_t kShareClassName[] = L"HNKNTA2ShareDialogClass";

struct ShareDialogState {
    const SharePayload* payload = nullptr;
    HWND statusLabel = nullptr;
    HFONT font = nullptr;
    HFONT boldFont = nullptr;
    bool done = false;
};

std::wstring BuildFullShareText(const SharePayload& payload) {
    std::string combined;
    if (!payload.title.empty()) {
        combined.append(payload.title);
    }
    if (!payload.text.empty()) {
        if (!combined.empty()) {
            combined.append("\r\n\r\n");
        }
        combined.append(payload.text);
    }
    if (!payload.url.empty()) {
        if (!combined.empty()) {
            combined.append("\r\n");
        }
        combined.append(payload.url);
    }
    return win::Utf8ToWide(combined);
}

LRESULT CALLBACK ShareDialogProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam) {
    auto* state = reinterpret_cast<ShareDialogState*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));

    switch (msg) {
        case WM_CREATE: {
            auto* cs = reinterpret_cast<CREATESTRUCTW*>(lParam);
            state = reinterpret_cast<ShareDialogState*>(cs->lpCreateParams);
            SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(state));

            state->font = win::CreateUiFont(10, false);
            state->boldFont = win::CreateUiFont(11, true);

            HWND heading = CreateWindowExW(
                0, L"STATIC", L"Поделиться содержимым",
                WS_CHILD | WS_VISIBLE, 16, 14, 388, 24, hwnd, nullptr,
                cs->hInstance, nullptr);
            SendMessageW(heading, WM_SETFONT, reinterpret_cast<WPARAM>(state->boldFont), TRUE);

            const std::wstring preview = BuildFullShareText(*state->payload);
            HWND edit = CreateWindowExW(
                WS_EX_CLIENTEDGE, L"EDIT", preview.c_str(),
                WS_CHILD | WS_VISIBLE | WS_VSCROLL | ES_MULTILINE | ES_READONLY | ES_AUTOVSCROLL,
                16, 44, 388, 120, hwnd, nullptr, cs->hInstance, nullptr);
            SendMessageW(edit, WM_SETFONT, reinterpret_cast<WPARAM>(state->font), TRUE);

            const bool hasUrl = !state->payload->url.empty() &&
                                IsAllowedExternalShareUrl(state->payload->url);

            HWND btnCopyUrl = CreateWindowExW(
                0, L"BUTTON", L"Копировать ссылку",
                WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_PUSHBUTTON,
                16, 176, 188, 32, hwnd,
                reinterpret_cast<HMENU>(static_cast<INT_PTR>(kIdBtnCopyUrl)),
                cs->hInstance, nullptr);
            SendMessageW(btnCopyUrl, WM_SETFONT, reinterpret_cast<WPARAM>(state->font), TRUE);
            EnableWindow(btnCopyUrl, hasUrl ? TRUE : FALSE);

            HWND btnCopyAll = CreateWindowExW(
                0, L"BUTTON", L"Копировать всё",
                WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_PUSHBUTTON,
                216, 176, 188, 32, hwnd,
                reinterpret_cast<HMENU>(static_cast<INT_PTR>(kIdBtnCopyAll)),
                cs->hInstance, nullptr);
            SendMessageW(btnCopyAll, WM_SETFONT, reinterpret_cast<WPARAM>(state->font), TRUE);

            HWND btnTg = CreateWindowExW(
                0, L"BUTTON", L"Открыть в Telegram",
                WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_DEFPUSHBUTTON,
                16, 218, 188, 32, hwnd,
                reinterpret_cast<HMENU>(static_cast<INT_PTR>(kIdBtnTelegram)),
                cs->hInstance, nullptr);
            SendMessageW(btnTg, WM_SETFONT, reinterpret_cast<WPARAM>(state->font), TRUE);

            HWND btnClose = CreateWindowExW(
                0, L"BUTTON", L"Закрыть",
                WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_PUSHBUTTON,
                216, 218, 188, 32, hwnd,
                reinterpret_cast<HMENU>(static_cast<INT_PTR>(kIdBtnClose)),
                cs->hInstance, nullptr);
            SendMessageW(btnClose, WM_SETFONT, reinterpret_cast<WPARAM>(state->font), TRUE);

            state->statusLabel = CreateWindowExW(
                0, L"STATIC", L"",
                WS_CHILD | WS_VISIBLE,
                16, 260, 388, 22, hwnd,
                reinterpret_cast<HMENU>(static_cast<INT_PTR>(kIdStatus)),
                cs->hInstance, nullptr);
            SendMessageW(state->statusLabel, WM_SETFONT, reinterpret_cast<WPARAM>(state->font), TRUE);

            win::ApplyDarkTitleBarIfSupported(hwnd);
            win::CenterWindowOnScreen(hwnd);
            return 0;
        }

        case WM_COMMAND: {
            if (!state || !state->payload) {
                break;
            }
            const int id = LOWORD(wParam);
            if (id == kIdBtnCopyUrl) {
                const bool ok = win::CopyTextToClipboard(hwnd, win::Utf8ToWide(state->payload->url));
                SetWindowTextW(state->statusLabel,
                               ok ? L"Ссылка скопирована в буфер обмена."
                                  : L"Не удалось скопировать ссылку.");
                return 0;
            }
            if (id == kIdBtnCopyAll) {
                const bool ok = win::CopyTextToClipboard(hwnd, BuildFullShareText(*state->payload));
                SetWindowTextW(state->statusLabel,
                               ok ? L"Текст скопирован в буфер обмена."
                                  : L"Не удалось скопировать текст.");
                return 0;
            }
            if (id == kIdBtnTelegram) {
                const std::string tgUrl = BuildTelegramShareUrl(
                    state->payload->title, state->payload->text, state->payload->url);
                if (win::OpenExternalUrl(hwnd, tgUrl)) {
                    DestroyWindow(hwnd);
                } else {
                    SetWindowTextW(state->statusLabel, L"Не удалось открыть Telegram.");
                }
                return 0;
            }
            if (id == kIdBtnClose || id == IDCANCEL) {
                DestroyWindow(hwnd);
                return 0;
            }
            break;
        }

        case WM_KEYDOWN:
            if (wParam == VK_ESCAPE) {
                DestroyWindow(hwnd);
                return 0;
            }
            break;

        case WM_CLOSE:
            DestroyWindow(hwnd);
            return 0;

        case WM_DESTROY:
            if (state) {
                if (state->font) {
                    DeleteObject(state->font);
                    state->font = nullptr;
                }
                if (state->boldFont) {
                    DeleteObject(state->boldFont);
                    state->boldFont = nullptr;
                }
                state->done = true;
            }
            return 0;
    }

    return DefWindowProcW(hwnd, msg, wParam, lParam);
}

bool EnsureShareClassRegistered(HINSTANCE instance) {
    static bool registered = false;
    if (registered) {
        return true;
    }
    WNDCLASSEXW wc = {};
    wc.cbSize = sizeof(wc);
    wc.lpfnWndProc = ShareDialogProc;
    wc.hInstance = instance;
    wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    wc.hbrBackground = reinterpret_cast<HBRUSH>(COLOR_BTNFACE + 1);
    wc.lpszClassName = kShareClassName;
    if (RegisterClassExW(&wc) || GetLastError() == ERROR_CLASS_ALREADY_EXISTS) {
        registered = true;
        return true;
    }
    return false;
}

}  // namespace

void ShowShareDialog(HWND owner, const SharePayload& payload) {
    HINSTANCE instance = GetModuleHandleW(nullptr);
    if (!EnsureShareClassRegistered(instance)) {
        return;
    }

    ShareDialogState state;
    state.payload = &payload;

    HWND dialog = CreateWindowExW(
        WS_EX_DLGMODALFRAME,
        kShareClassName,
        L"Поделиться — HNKNTA2 Hub",
        WS_POPUP | WS_CAPTION | WS_SYSMENU | WS_VISIBLE,
        CW_USEDEFAULT, CW_USEDEFAULT, 436, 330,
        owner, nullptr, instance, &state);
    if (!dialog) {
        return;
    }

    if (owner) {
        EnableWindow(owner, FALSE);
    }

    MSG msg = {};
    while (!state.done && GetMessageW(&msg, nullptr, 0, 0) > 0) {
        if (!IsDialogMessageW(dialog, &msg)) {
            TranslateMessage(&msg);
            DispatchMessageW(&msg);
        }
    }

    if (owner) {
        EnableWindow(owner, TRUE);
        SetForegroundWindow(owner);
    }
}

}  // namespace hnknta2::ui
