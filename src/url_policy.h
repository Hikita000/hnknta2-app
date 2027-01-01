#pragma once

#include <cstddef>
#include <optional>
#include <string>
#include <string_view>

namespace hnknta2 {

inline constexpr std::string_view kAppHomeUrl = "https://nikita2.pp.ua/";
inline constexpr std::string_view kAppDomain = "nikita2.pp.ua";

inline constexpr std::size_t kMaxShareTitleBytes = 512;
inline constexpr std::size_t kMaxShareTextBytes = 8192;
inline constexpr std::size_t kMaxShareUrlBytes = 2048;

struct ParsedUrl {
    std::string scheme;   // lowercased
    bool hasUserInfo = false;
    std::string host;     // lowercased, brackets kept for IPv6
    std::string port;     // digits only, empty if omitted
    std::string path;
    std::string query;
    std::string fragment;
};

enum class UrlAction {
    Internal,
    External,
    Blocked,
};

struct SharePayload {
    std::string title;
    std::string text;
    std::string url;
};

std::optional<ParsedUrl> ParseUrl(std::string_view rawUrl);

bool IsAllowedAppHost(std::string_view host);
bool IsInternalAppUrl(std::string_view rawUrl);
bool IsAllowedOrigin(std::string_view originUrl);
UrlAction ClassifyNavigationUrl(std::string_view rawUrl);
bool IsAllowedExternalShareUrl(std::string_view rawUrl);
bool IsHttpsUrl(std::string_view rawUrl);

std::string NormalizeUrlForCacheKey(std::string_view rawUrl);
std::string PercentEncodeUtf8(std::string_view input);
std::string BuildTelegramShareUrl(std::string_view title,
                                  std::string_view text,
                                  std::string_view url);

std::optional<SharePayload> ParseShareMessageJson(std::string_view jsonUtf8);

}  // namespace hnknta2
