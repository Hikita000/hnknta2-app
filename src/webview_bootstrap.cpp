#include "webview_bootstrap.h"

#include "url_policy.h"
#include "win_util.h"

#include <windows.h>
#include <bcrypt.h>
#include <shellapi.h>
#include <softpub.h>
#include <wincrypt.h>
#include <winhttp.h>
#include <wintrust.h>

#include <WebView2.h>

#include <atomic>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <sstream>
#include <string>
#include <thread>
#include <vector>

namespace hnknta2::bootstrap {
namespace {

constexpr wchar_t kBootstrapperUrl[] = L"https://go.microsoft.com/fwlink/p/?LinkId=2124703";
constexpr char kWebView2DownloadPageUrl[] =
    "https://developer.microsoft.com/microsoft-edge/webview2/";
constexpr std::size_t kMaxBootstrapperBytes = 32u * 1024u * 1024u;  // 32 MiB cap
constexpr DWORD kDownloadTimeoutMs = 120000;                        // 120s
constexpr DWORD kInstallTimeoutMs = 600000;                         // 10 min

constexpr UINT kMsgUpdateStatus = WM_APP + 10;
constexpr UINT kMsgInstallFinished = WM_APP + 11;
constexpr int kIdStatusText = 3001;
constexpr int kIdCancelBtn = 3002;
constexpr wchar_t kProgressClassName[] = L"HNKNTA2BootstrapProgressClass";

#ifndef WINHTTP_FLAG_SECURE_PROTOCOL_TLS1_2
#define WINHTTP_FLAG_SECURE_PROTOCOL_TLS1_2 0x00000800
#endif

struct InstallResult {
    bool success = false;
    bool canceled = false;
    bool tlsOrCertError = false;
    std::wstring errorMessage;
};

struct ProgressState {
    HWND hwnd = nullptr;
    HWND statusLabel = nullptr;
    HFONT font = nullptr;
    std::atomic<bool> cancelRequested{false};
    std::atomic<bool> finished{false};
    InstallResult result;
    const os::WindowsVersionInfo* osVer = nullptr;
    std::thread worker;
};

void PostStatusText(HWND hwnd, const std::wstring& text) {
    auto* copy = new std::wstring(text);
    if (!PostMessageW(hwnd, kMsgUpdateStatus, 0, reinterpret_cast<LPARAM>(copy))) {
        delete copy;
    }
}

std::wstring MakeTempInstallerPath() {
    wchar_t tempBase[MAX_PATH] = {};
    GetTempPathW(MAX_PATH, tempBase);
    std::filesystem::path dir = std::filesystem::path(tempBase) / L"HNKNTA2Hub";
    std::error_code ec;
    std::filesystem::create_directories(dir, ec);

    std::uint64_t rnd = 0;
    if (BCryptGenRandom(nullptr, reinterpret_cast<PUCHAR>(&rnd), sizeof(rnd),
                        BCRYPT_USE_SYSTEM_PREFERRED_RNG) != 0) {
        rnd = static_cast<std::uint64_t>(GetTickCount64()) ^
              (static_cast<std::uint64_t>(GetCurrentProcessId()) << 32);
    }

    std::wostringstream oss;
    oss << L"MicrosoftEdgeWebview2Setup_" << std::hex << rnd << L".exe";
    return (dir / oss.str()).wstring();
}

void DeleteFileQuietly(const std::wstring& path) {
    if (!path.empty()) {
        DeleteFileW(path.c_str());
    }
}

std::wstring FormatWin32Error(DWORD err) {
    wchar_t* buf = nullptr;
    const DWORD flags = FORMAT_MESSAGE_ALLOCATE_BUFFER |
                        FORMAT_MESSAGE_FROM_SYSTEM |
                        FORMAT_MESSAGE_IGNORE_INSERTS;
    const DWORD len = FormatMessageW(
        flags, nullptr, err, MAKELANGID(LANG_RUSSIAN, SUBLANG_DEFAULT),
        reinterpret_cast<LPWSTR>(&buf), 0, nullptr);
    std::wstring result;
    if (len > 0 && buf) {
        result.assign(buf, len);
        while (!result.empty() && (result.back() == L'\r' || result.back() == L'\n')) {
            result.pop_back();
        }
        LocalFree(buf);
    } else {
        std::wostringstream oss;
        oss << L"Код ошибки: 0x" << std::hex << err;
        result = oss.str();
    }
    return result;
}

bool IsTlsOrCertWinHttpError(DWORD err) {
    return err == ERROR_WINHTTP_SECURE_FAILURE ||
           err == ERROR_WINHTTP_SECURE_CERT_DATE_INVALID ||
           err == ERROR_WINHTTP_SECURE_CERT_CN_INVALID ||
           err == ERROR_WINHTTP_SECURE_INVALID_CA ||
           err == ERROR_WINHTTP_SECURE_CERT_REV_FAILED ||
           err == ERROR_WINHTTP_SECURE_CHANNEL_ERROR;
}

bool DownloadFileHttps(const std::wstring& initialUrl,
                       const std::wstring& destPath,
                       HWND progressHwnd,
                       std::atomic<bool>& cancelFlag,
                       InstallResult& outResult) {
    std::wstring currentUrl = initialUrl;

    HINTERNET session = WinHttpOpen(
        L"HNKNTA2Hub-Bootstrapper/1.1",
        WINHTTP_ACCESS_TYPE_DEFAULT_PROXY,
        WINHTTP_NO_PROXY_NAME,
        WINHTTP_NO_PROXY_BYPASS,
        0);
    if (!session) {
        outResult.errorMessage = L"Не удалось инициализировать WinHTTP: " +
                                 FormatWin32Error(GetLastError());
        return false;
    }

    WinHttpSetTimeouts(session, kDownloadTimeoutMs, kDownloadTimeoutMs,
                       kDownloadTimeoutMs, kDownloadTimeoutMs);

    // Explicitly try enabling TLS 1.2 on Windows 7 SP1 if KB3140245 is installed.
    DWORD protocols = WINHTTP_FLAG_SECURE_PROTOCOL_TLS1_2 |
                      WINHTTP_FLAG_SECURE_PROTOCOL_TLS1_1 |
                      WINHTTP_FLAG_SECURE_PROTOCOL_TLS1;
    if (!WinHttpSetOption(session, WINHTTP_OPTION_SECURE_PROTOCOLS,
                          &protocols, sizeof(protocols))) {
        protocols = WINHTTP_FLAG_SECURE_PROTOCOL_TLS1_2;
        WinHttpSetOption(session, WINHTTP_OPTION_SECURE_PROTOCOLS,
                         &protocols, sizeof(protocols));
    }

    constexpr int kMaxRedirects = 10;
    for (int hop = 0; hop < kMaxRedirects; ++hop) {
        if (cancelFlag.load()) {
            WinHttpCloseHandle(session);
            outResult.canceled = true;
            return false;
        }

        if (!IsHttpsUrl(win::WideToUtf8(currentUrl))) {
            WinHttpCloseHandle(session);
            outResult.errorMessage = L"Перенаправление на небезопасный (не HTTPS) адрес отклонено.";
            return false;
        }

        URL_COMPONENTS uc = {};
        uc.dwStructSize = sizeof(uc);
        wchar_t hostBuf[256] = {};
        wchar_t pathBuf[2048] = {};
        uc.lpszHostName = hostBuf;
        uc.dwHostNameLength = 255;
        uc.lpszUrlPath = pathBuf;
        uc.dwUrlPathLength = 2047;

        if (!WinHttpCrackUrl(currentUrl.c_str(), 0, 0, &uc) ||
            uc.nScheme != INTERNET_SCHEME_HTTPS) {
            WinHttpCloseHandle(session);
            outResult.errorMessage = L"Некорректный HTTPS-адрес загрузчика.";
            return false;
        }

        HINTERNET connect = WinHttpConnect(session, hostBuf, uc.nPort, 0);
        if (!connect) {
            const DWORD err = GetLastError();
            WinHttpCloseHandle(session);
            outResult.tlsOrCertError = IsTlsOrCertWinHttpError(err);
            outResult.errorMessage = L"Ошибка подключения к серверу Microsoft: " +
                                     FormatWin32Error(err);
            return false;
        }

        const wchar_t* pathPtr = pathBuf[0] ? pathBuf : L"/";
        HINTERNET request = WinHttpOpenRequest(
            connect, L"GET", pathPtr, nullptr, WINHTTP_NO_REFERER,
            WINHTTP_DEFAULT_ACCEPT_TYPES, WINHTTP_FLAG_SECURE);
        if (!request) {
            const DWORD err = GetLastError();
            WinHttpCloseHandle(connect);
            WinHttpCloseHandle(session);
            outResult.errorMessage = L"Ошибка создания HTTPS-запроса: " + FormatWin32Error(err);
            return false;
        }

        // Disable automatic redirects on the request handle so every hop stays on HTTPS.
        DWORD disableFlags = WINHTTP_DISABLE_REDIRECTS;
        WinHttpSetOption(request, WINHTTP_OPTION_DISABLE_FEATURE,
                         &disableFlags, sizeof(disableFlags));

        const BOOL sent = WinHttpSendRequest(
            request, WINHTTP_NO_ADDITIONAL_HEADERS, 0,
            WINHTTP_NO_REQUEST_DATA, 0, 0, 0);
        const BOOL received = sent ? WinHttpReceiveResponse(request, nullptr) : FALSE;
        if (!received) {
            const DWORD err = GetLastError();
            WinHttpCloseHandle(request);
            WinHttpCloseHandle(connect);
            WinHttpCloseHandle(session);
            outResult.tlsOrCertError = IsTlsOrCertWinHttpError(err);
            outResult.errorMessage = L"Ошибка загрузки с серверов Microsoft: " +
                                     FormatWin32Error(err);
            return false;
        }

        DWORD statusCode = 0;
        DWORD statusSize = sizeof(statusCode);
        WinHttpQueryHeaders(
            request,
            WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER,
            WINHTTP_HEADER_NAME_BY_INDEX,
            &statusCode, &statusSize, WINHTTP_NO_HEADER_INDEX);

        if (statusCode == 301 || statusCode == 302 || statusCode == 303 ||
            statusCode == 307 || statusCode == 308) {
            DWORD locSize = 0;
            WinHttpQueryHeaders(request, WINHTTP_QUERY_LOCATION,
                                WINHTTP_HEADER_NAME_BY_INDEX,
                                nullptr, &locSize, WINHTTP_NO_HEADER_INDEX);
            if (GetLastError() != ERROR_INSUFFICIENT_BUFFER || locSize == 0) {
                WinHttpCloseHandle(request);
                WinHttpCloseHandle(connect);
                WinHttpCloseHandle(session);
                outResult.errorMessage = L"Сервер вернул перенаправление без адреса Location.";
                return false;
            }
            std::wstring location(locSize / sizeof(wchar_t), L'\0');
            if (!WinHttpQueryHeaders(request, WINHTTP_QUERY_LOCATION,
                                     WINHTTP_HEADER_NAME_BY_INDEX,
                                     location.data(), &locSize, WINHTTP_NO_HEADER_INDEX)) {
                WinHttpCloseHandle(request);
                WinHttpCloseHandle(connect);
                WinHttpCloseHandle(session);
                outResult.errorMessage = L"Не удалось прочитать заголовок перенаправления.";
                return false;
            }
            while (!location.empty() && location.back() == L'\0') {
                location.pop_back();
            }
            WinHttpCloseHandle(request);
            WinHttpCloseHandle(connect);
            currentUrl = location;
            continue;
        }

        if (statusCode != 200) {
            WinHttpCloseHandle(request);
            WinHttpCloseHandle(connect);
            WinHttpCloseHandle(session);
            std::wostringstream oss;
            oss << L"Сервер Microsoft вернул HTTP " << statusCode << L".";
            outResult.errorMessage = oss.str();
            return false;
        }

        std::ofstream out(std::filesystem::path(destPath), std::ios::binary | std::ios::trunc);
        if (!out) {
            WinHttpCloseHandle(request);
            WinHttpCloseHandle(connect);
            WinHttpCloseHandle(session);
            outResult.errorMessage = L"Не удалось создать временный файл для установщика.";
            return false;
        }

        std::size_t totalBytes = 0;
        std::vector<char> buffer(65536);
        while (true) {
            if (cancelFlag.load()) {
                out.close();
                DeleteFileQuietly(destPath);
                WinHttpCloseHandle(request);
                WinHttpCloseHandle(connect);
                WinHttpCloseHandle(session);
                outResult.canceled = true;
                return false;
            }

            DWORD available = 0;
            if (!WinHttpQueryDataAvailable(request, &available)) {
                const DWORD err = GetLastError();
                out.close();
                DeleteFileQuietly(destPath);
                WinHttpCloseHandle(request);
                WinHttpCloseHandle(connect);
                WinHttpCloseHandle(session);
                outResult.tlsOrCertError = IsTlsOrCertWinHttpError(err);
                outResult.errorMessage = L"Прервана загрузка установщика: " + FormatWin32Error(err);
                return false;
            }
            if (available == 0) {
                break;
            }
            const DWORD toRead = available > buffer.size()
                                     ? static_cast<DWORD>(buffer.size())
                                     : available;
            DWORD bytesRead = 0;
            if (!WinHttpReadData(request, buffer.data(), toRead, &bytesRead)) {
                const DWORD err = GetLastError();
                out.close();
                DeleteFileQuietly(destPath);
                WinHttpCloseHandle(request);
                WinHttpCloseHandle(connect);
                WinHttpCloseHandle(session);
                outResult.errorMessage = L"Ошибка чтения данных загрузчика: " + FormatWin32Error(err);
                return false;
            }
            if (bytesRead == 0) {
                break;
            }
            totalBytes += bytesRead;
            if (totalBytes > kMaxBootstrapperBytes) {
                out.close();
                DeleteFileQuietly(destPath);
                WinHttpCloseHandle(request);
                WinHttpCloseHandle(connect);
                WinHttpCloseHandle(session);
                outResult.errorMessage = L"Скачанный файл превышает допустимый размер (32 МБ).";
                return false;
            }
            out.write(buffer.data(), static_cast<std::streamsize>(bytesRead));
            if (!out) {
                out.close();
                DeleteFileQuietly(destPath);
                WinHttpCloseHandle(request);
                WinHttpCloseHandle(connect);
                WinHttpCloseHandle(session);
                outResult.errorMessage = L"Ошибка записи временного файла установщика.";
                return false;
            }

            std::wostringstream status;
            status << L"Загрузка Microsoft Edge WebView2… (" << (totalBytes / 1024) << L" КБ)";
            PostStatusText(progressHwnd, status.str());
        }

        out.close();
        WinHttpCloseHandle(request);
        WinHttpCloseHandle(connect);
        WinHttpCloseHandle(session);

        if (totalBytes < 100 * 1024) {
            DeleteFileQuietly(destPath);
            outResult.errorMessage = L"Скачанный установщик слишком мал или повреждён.";
            return false;
        }
        return true;
    }

    WinHttpCloseHandle(session);
    outResult.errorMessage = L"Превышено максимальное число перенаправлений при загрузке.";
    return false;
}

bool VerifyMicrosoftAuthenticode(const std::wstring& filePath, InstallResult& outResult) {
    WINTRUST_FILE_INFO fileInfo = {};
    fileInfo.cbStruct = sizeof(fileInfo);
    fileInfo.pcwszFilePath = filePath.c_str();

    GUID policyGuid = WINTRUST_ACTION_GENERIC_VERIFY_V2;

    WINTRUST_DATA trustData = {};
    trustData.cbStruct = sizeof(trustData);
    trustData.dwUIChoice = WTD_UI_NONE;
    trustData.fdwRevocationChecks = WTD_REVOKE_NONE;
    trustData.dwUnionChoice = WTD_CHOICE_FILE;
    trustData.pFile = &fileInfo;
    trustData.dwStateAction = WTD_STATEACTION_VERIFY;
    trustData.dwProvFlags = WTD_SAFER_FLAG;

    const LONG trustStatus = WinVerifyTrust(nullptr, &policyGuid, &trustData);

    trustData.dwStateAction = WTD_STATEACTION_CLOSE;
    WinVerifyTrust(nullptr, &policyGuid, &trustData);

    if (trustStatus != ERROR_SUCCESS) {
        outResult.tlsOrCertError = true;
        std::wostringstream oss;
        oss << L"Проверка цифровой подписи установщика не пройдена (0x"
            << std::hex << static_cast<unsigned long>(trustStatus) << L").";
        outResult.errorMessage = oss.str();
        return false;
    }

    // Also verify signer organization / subject is Microsoft Corporation.
    DWORD encoding = 0;
    DWORD contentType = 0;
    DWORD formatType = 0;
    HCERTSTORE store = nullptr;
    HCRYPTMSG msg = nullptr;
    if (!CryptQueryObject(CERT_QUERY_OBJECT_FILE, filePath.c_str(),
                          CERT_QUERY_CONTENT_FLAG_PKCS7_SIGNED_EMBED,
                          CERT_QUERY_FORMAT_FLAG_BINARY, 0,
                          &encoding, &contentType, &formatType,
                          &store, &msg, nullptr)) {
        outResult.errorMessage = L"Не удалось прочитать сертификат подписи установщика.";
        return false;
    }

    bool signerIsMicrosoft = false;
    DWORD signerInfoSize = 0;
    if (CryptMsgGetParam(msg, CMSG_SIGNER_INFO_PARAM, 0, nullptr, &signerInfoSize) &&
        signerInfoSize > 0) {
        std::vector<BYTE> signerBuf(signerInfoSize);
        if (CryptMsgGetParam(msg, CMSG_SIGNER_INFO_PARAM, 0, signerBuf.data(), &signerInfoSize)) {
            auto* signerInfo = reinterpret_cast<PCMSG_SIGNER_INFO>(signerBuf.data());
            CERT_INFO certInfo = {};
            certInfo.Issuer = signerInfo->Issuer;
            certInfo.SerialNumber = signerInfo->SerialNumber;

            PCCERT_CONTEXT cert = CertFindCertificateInStore(
                store, X509_ASN_ENCODING | PKCS_7_ASN_ENCODING, 0,
                CERT_FIND_SUBJECT_CERT, &certInfo, nullptr);
            if (cert) {
                wchar_t subjectName[256] = {};
                const DWORD nameLen = CertGetNameStringW(
                    cert, CERT_NAME_SIMPLE_DISPLAY_TYPE, 0, nullptr,
                    subjectName, 255);
                if (nameLen > 1 && _wcsicmp(subjectName, L"Microsoft Corporation") == 0) {
                    signerIsMicrosoft = true;
                }
                CertFreeCertificateContext(cert);
            }
        }
    }

    if (msg) {
        CryptMsgClose(msg);
    }
    if (store) {
        CertCloseStore(store, 0);
    }

    if (!signerIsMicrosoft) {
        outResult.errorMessage =
            L"Установщик подписан не Microsoft Corporation. Запуск отменён в целях безопасности.";
        return false;
    }
    return true;
}

void RunBootstrapWorker(ProgressState* state) {
    const std::wstring tempInstaller = MakeTempInstallerPath();
    PostStatusText(state->hwnd, L"Загрузка Microsoft Edge WebView2…");

    if (!DownloadFileHttps(kBootstrapperUrl, tempInstaller, state->hwnd,
                           state->cancelRequested, state->result)) {
        DeleteFileQuietly(tempInstaller);
        PostMessageW(state->hwnd, kMsgInstallFinished, 0, 0);
        return;
    }

    if (state->cancelRequested.load()) {
        DeleteFileQuietly(tempInstaller);
        state->result.canceled = true;
        PostMessageW(state->hwnd, kMsgInstallFinished, 0, 0);
        return;
    }

    PostStatusText(state->hwnd, L"Проверка цифровой подписи Microsoft…");
    if (!VerifyMicrosoftAuthenticode(tempInstaller, state->result)) {
        DeleteFileQuietly(tempInstaller);
        PostMessageW(state->hwnd, kMsgInstallFinished, 0, 0);
        return;
    }

    PostStatusText(state->hwnd,
                   L"Установка WebView2 Runtime…\n"
                   L"(подтвердите запрос администратора, если он появится)");

    SHELLEXECUTEINFOW sei = {};
    sei.cbSize = sizeof(sei);
    sei.fMask = SEE_MASK_NOCLOSEPROCESS;
    sei.hwnd = nullptr;
    sei.lpVerb = L"open";
    sei.lpFile = tempInstaller.c_str();
    sei.lpParameters = L"/silent /install";
    sei.nShow = SW_SHOWNORMAL;

    if (!ShellExecuteExW(&sei)) {
        const DWORD err = GetLastError();
        DeleteFileQuietly(tempInstaller);
        if (err == ERROR_CANCELLED) {
            state->result.canceled = true;
            state->result.errorMessage = L"Установка отменена пользователем.";
        } else {
            state->result.errorMessage = L"Не удалось запустить установщик: " +
                                         FormatWin32Error(err);
        }
        PostMessageW(state->hwnd, kMsgInstallFinished, 0, 0);
        return;
    }

    if (sei.hProcess) {
        const DWORD waitRes = WaitForSingleObject(sei.hProcess, kInstallTimeoutMs);
        CloseHandle(sei.hProcess);
        if (waitRes == WAIT_TIMEOUT) {
            DeleteFileQuietly(tempInstaller);
            state->result.errorMessage = L"Истекло время ожидания установки WebView2.";
            PostMessageW(state->hwnd, kMsgInstallFinished, 0, 0);
            return;
        }
    }

    DeleteFileQuietly(tempInstaller);

    PostStatusText(state->hwnd, L"Проверка установленного WebView2 Runtime…");
    // Poll briefly in case EdgeUpdate finishes registering right after bootstrapper exits.
    for (int attempt = 0; attempt < 15; ++attempt) {
        if (!GetInstalledWebView2Version().empty()) {
            state->result.success = true;
            PostMessageW(state->hwnd, kMsgInstallFinished, 0, 0);
            return;
        }
        Sleep(1000);
    }

    state->result.errorMessage =
        L"Установщик завершился, но Microsoft Edge WebView2 Runtime не обнаружен.";
    PostMessageW(state->hwnd, kMsgInstallFinished, 0, 0);
}

LRESULT CALLBACK ProgressWndProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam) {
    auto* state = reinterpret_cast<ProgressState*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));

    switch (msg) {
        case WM_CREATE: {
            auto* cs = reinterpret_cast<CREATESTRUCTW*>(lParam);
            state = reinterpret_cast<ProgressState*>(cs->lpCreateParams);
            state->hwnd = hwnd;
            SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(state));

            state->font = win::CreateUiFont(10, false);

            state->statusLabel = CreateWindowExW(
                0, L"STATIC", L"Подготовка к загрузке…",
                WS_CHILD | WS_VISIBLE, 20, 20, 420, 56, hwnd,
                reinterpret_cast<HMENU>(static_cast<INT_PTR>(kIdStatusText)),
                cs->hInstance, nullptr);
            SendMessageW(state->statusLabel, WM_SETFONT,
                         reinterpret_cast<WPARAM>(state->font), TRUE);

            HWND cancelBtn = CreateWindowExW(
                0, L"BUTTON", L"Отмена",
                WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_PUSHBUTTON,
                340, 86, 100, 30, hwnd,
                reinterpret_cast<HMENU>(static_cast<INT_PTR>(kIdCancelBtn)),
                cs->hInstance, nullptr);
            SendMessageW(cancelBtn, WM_SETFONT,
                         reinterpret_cast<WPARAM>(state->font), TRUE);

            win::ApplyDarkTitleBarIfSupported(hwnd);
            win::CenterWindowOnScreen(hwnd);

            state->worker = std::thread(RunBootstrapWorker, state);
            return 0;
        }

        case kMsgUpdateStatus: {
            auto* text = reinterpret_cast<std::wstring*>(lParam);
            if (text) {
                if (state && state->statusLabel) {
                    SetWindowTextW(state->statusLabel, text->c_str());
                }
                delete text;
            }
            return 0;
        }

        case kMsgInstallFinished:
            if (state) {
                state->finished.store(true);
            }
            DestroyWindow(hwnd);
            return 0;

        case WM_COMMAND:
            if (LOWORD(wParam) == kIdCancelBtn && state) {
                state->cancelRequested.store(true);
                EnableWindow(GetDlgItem(hwnd, kIdCancelBtn), FALSE);
                SetWindowTextW(state->statusLabel, L"Отмена операции…");
                return 0;
            }
            break;

        case WM_CLOSE:
            if (state && !state->finished.load()) {
                state->cancelRequested.store(true);
                SetWindowTextW(state->statusLabel, L"Дождитесь завершения текущей операции…");
                return 0;
            }
            DestroyWindow(hwnd);
            return 0;

        case WM_DESTROY:
            if (state && state->font) {
                DeleteObject(state->font);
                state->font = nullptr;
            }
            return 0;
    }

    return DefWindowProcW(hwnd, msg, wParam, lParam);
}

bool RegisterProgressClass(HINSTANCE instance) {
    static bool registered = false;
    if (registered) {
        return true;
    }
    WNDCLASSEXW wc = {};
    wc.cbSize = sizeof(wc);
    wc.lpfnWndProc = ProgressWndProc;
    wc.hInstance = instance;
    wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    wc.hbrBackground = reinterpret_cast<HBRUSH>(COLOR_BTNFACE + 1);
    wc.lpszClassName = kProgressClassName;
    if (RegisterClassExW(&wc) || GetLastError() == ERROR_CLASS_ALREADY_EXISTS) {
        registered = true;
        return true;
    }
    return false;
}

void ShowDeclinedAndExitNotice(HWND owner) {
    MessageBoxW(
        owner,
        L"Без компонента Microsoft Edge WebView2 Runtime вы не сможете пользоваться "
        L"приложением HNKNTA2 Hub.\n\nПрограмма будет закрыта.",
        L"HNKNTA2 Hub", MB_OK | MB_ICONINFORMATION);
}

}  // namespace

std::wstring GetInstalledWebView2Version() {
    LPWSTR versionStr = nullptr;
    const HRESULT hr = GetAvailableCoreWebView2BrowserVersionString(nullptr, &versionStr);
    if (SUCCEEDED(hr) && versionStr != nullptr) {
        std::wstring version(versionStr);
        CoTaskMemFree(versionStr);
        return version;
    }
    return {};
}

bool EnsureWebView2Runtime(HWND owner, const os::WindowsVersionInfo& osVer) {
    if (!GetInstalledWebView2Version().empty()) {
        return true;
    }

    std::wstring prompt;
    if (osVer.IsLegacyWindows()) {
        prompt =
            L"Вы используете " + osVer.DisplayName() +
            L".\n\n"
            L"Для запуска HNKNTA2 Hub требуется установить компонент "
            L"Microsoft Edge WebView2 Runtime 109 (последняя совместимая версия для "
            L"Windows 7 / 8 / 8.1).\n\n"
            L"Внимание по безопасности: Microsoft прекратила поддержку этой ОС и "
            L"выпуск обновлений безопасности для Chromium 109, поэтому в нём есть "
            L"известные незакрытые уязвимости.\n\n"
            L"Скачать и установить компонент автоматически сейчас?";
    } else {
        prompt =
            L"Для запуска HNKNTA2 Hub требуется компонент Microsoft Edge WebView2 Runtime.\n\n"
            L"Скачать и установить его автоматически с официального сайта Microsoft?";
    }

    const int answer = MessageBoxW(
        owner, prompt.c_str(),
        osVer.IsLegacyWindows()
            ? L"HNKNTA2 Hub — Требуется WebView2 109"
            : L"HNKNTA2 Hub — Требуется WebView2",
        MB_YESNO | (osVer.IsLegacyWindows() ? MB_ICONWARNING : MB_ICONQUESTION));

    if (answer != IDYES) {
        ShowDeclinedAndExitNotice(owner);
        return false;
    }

    HINSTANCE instance = GetModuleHandleW(nullptr);
    if (!RegisterProgressClass(instance)) {
        MessageBoxW(owner, L"Не удалось создать окно установки.",
                    L"HNKNTA2 Hub", MB_OK | MB_ICONERROR);
        return false;
    }

    ProgressState state;
    state.osVer = &osVer;

    HWND progress = CreateWindowExW(
        WS_EX_DLGMODALFRAME | WS_EX_TOPMOST,
        kProgressClassName,
        L"Установка WebView2 — HNKNTA2 Hub",
        WS_POPUP | WS_CAPTION | WS_SYSMENU | WS_VISIBLE,
        CW_USEDEFAULT, CW_USEDEFAULT, 470, 168,
        owner, nullptr, instance, &state);
    if (!progress) {
        MessageBoxW(owner, L"Не удалось открыть окно установки.",
                    L"HNKNTA2 Hub", MB_OK | MB_ICONERROR);
        return false;
    }

    MSG msg = {};
    while (!state.finished.load() && GetMessageW(&msg, nullptr, 0, 0) > 0) {
        if (!IsDialogMessageW(progress, &msg)) {
            TranslateMessage(&msg);
            DispatchMessageW(&msg);
        }
    }
    if (state.worker.joinable()) {
        state.worker.join();
    }

    if (state.result.success) {
        if (osVer.IsLegacyWindows()) {
            os::SaveAcceptedLegacyWarning();
        }
        return true;
    }

    if (state.result.canceled) {
        ShowDeclinedAndExitNotice(owner);
        return false;
    }

    std::wstring errText = L"Не удалось автоматически установить WebView2 Runtime.\n\n";
    errText += state.result.errorMessage;
    if (osVer.IsLegacyWindows() && state.result.tlsOrCertError) {
        errText +=
            L"\n\nДля Windows 7 SP1 могут потребоваться системные обновления:\n"
            L"• KB3140245 (поддержка TLS 1.2)\n"
            L"• KB3033929 (проверка подписей SHA-256)";
    }
    errText += L"\n\nОткрыть официальную страницу загрузки Microsoft в браузере?";

    const int openPage = MessageBoxW(
        owner, errText.c_str(), L"HNKNTA2 Hub — Ошибка установки",
        MB_YESNO | MB_ICONERROR);
    if (openPage == IDYES) {
        win::OpenExternalUrl(owner, kWebView2DownloadPageUrl);
    }
    return false;
}

}  // namespace hnknta2::bootstrap
