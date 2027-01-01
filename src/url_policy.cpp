#include "url_policy.h"

#include <algorithm>
#include <cctype>
#include <cstdint>
#include <string>

namespace hnknta2 {
namespace {

char ToLowerAscii(unsigned char c) {
    if (c >= 'A' && c <= 'Z') {
        return static_cast<char>(c - 'A' + 'a');
    }
    return static_cast<char>(c);
}

std::string ToLowerString(std::string_view sv) {
    std::string out;
    out.reserve(sv.size());
    for (unsigned char c : sv) {
        out.push_back(ToLowerAscii(c));
    }
    return out;
}

bool HasControlOrWhitespace(std::string_view sv) {
    for (unsigned char c : sv) {
        if (c <= 0x20 || c == 0x7F) {
            return true;
        }
    }
    return false;
}

bool IsValidSchemeChar(unsigned char c, bool first) {
    if ((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z')) {
        return true;
    }
    if (!first) {
        return (c >= '0' && c <= '9') || c == '+' || c == '-' || c == '.';
    }
    return false;
}

bool IsAllDigits(std::string_view sv) {
    if (sv.empty()) {
        return false;
    }
    for (unsigned char c : sv) {
        if (c < '0' || c > '9') {
            return false;
        }
    }
    return true;
}

bool IsValidPort(std::string_view port) {
    if (!IsAllDigits(port) || port.size() > 5) {
        return false;
    }
    unsigned long value = 0;
    for (char c : port) {
        value = value * 10 + static_cast<unsigned long>(c - '0');
    }
    return value >= 1 && value <= 65535;
}

bool IsUnreservedByte(unsigned char c) {
    return (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') ||
           (c >= '0' && c <= '9') || c == '-' || c == '.' || c == '_' ||
           c == '~';
}

void AppendUtf8(std::string& out, uint32_t cp) {
    if (cp <= 0x7Fu) {
        out.push_back(static_cast<char>(cp));
    } else if (cp <= 0x7FFu) {
        out.push_back(static_cast<char>(0xC0u | (cp >> 6)));
        out.push_back(static_cast<char>(0x80u | (cp & 0x3Fu)));
    } else if (cp <= 0xFFFFu) {
        out.push_back(static_cast<char>(0xE0u | (cp >> 12)));
        out.push_back(static_cast<char>(0x80u | ((cp >> 6) & 0x3Fu)));
        out.push_back(static_cast<char>(0x80u | (cp & 0x3Fu)));
    } else if (cp <= 0x10FFFFu) {
        out.push_back(static_cast<char>(0xF0u | (cp >> 18)));
        out.push_back(static_cast<char>(0x80u | ((cp >> 12) & 0x3Fu)));
        out.push_back(static_cast<char>(0x80u | ((cp >> 6) & 0x3Fu)));
        out.push_back(static_cast<char>(0x80u | (cp & 0x3Fu)));
    }
}

void SkipJsonWs(std::string_view s, std::size_t& pos) {
    while (pos < s.size()) {
        const char c = s[pos];
        if (c == ' ' || c == '\t' || c == '\r' || c == '\n') {
            ++pos;
        } else {
            break;
        }
    }
}

bool ParseHex4(std::string_view s, std::size_t pos, uint32_t& out) {
    if (pos + 4 > s.size()) {
        return false;
    }
    uint32_t value = 0;
    for (int i = 0; i < 4; ++i) {
        const unsigned char c = static_cast<unsigned char>(s[pos + i]);
        value <<= 4;
        if (c >= '0' && c <= '9') {
            value |= static_cast<uint32_t>(c - '0');
        } else if (c >= 'a' && c <= 'f') {
            value |= static_cast<uint32_t>(10 + c - 'a');
        } else if (c >= 'A' && c <= 'F') {
            value |= static_cast<uint32_t>(10 + c - 'A');
        } else {
            return false;
        }
    }
    out = value;
    return true;
}

bool ParseJsonString(std::string_view s,
                     std::size_t& pos,
                     std::size_t maxBytes,
                     std::string& out) {
    if (pos >= s.size() || s[pos] != '"') {
        return false;
    }
    ++pos;
    out.clear();
    while (pos < s.size()) {
        const unsigned char c = static_cast<unsigned char>(s[pos++]);
        if (c == '"') {
            return true;
        }
        if (c < 0x20) {
            return false;
        }
        if (c != '\\') {
            if (out.size() + 1 > maxBytes) {
                return false;
            }
            out.push_back(static_cast<char>(c));
            continue;
        }
        if (pos >= s.size()) {
            return false;
        }
        const char esc = s[pos++];
        std::string tmp;
        switch (esc) {
            case '"':
                tmp.push_back('"');
                break;
            case '\\':
                tmp.push_back('\\');
                break;
            case '/':
                tmp.push_back('/');
                break;
            case 'b':
                tmp.push_back('\b');
                break;
            case 'f':
                tmp.push_back('\f');
                break;
            case 'n':
                tmp.push_back('\n');
                break;
            case 'r':
                tmp.push_back('\r');
                break;
            case 't':
                tmp.push_back('\t');
                break;
            case 'u': {
                uint32_t unit = 0;
                if (!ParseHex4(s, pos, unit)) {
                    return false;
                }
                pos += 4;
                uint32_t cp = unit;
                if (unit >= 0xD800u && unit <= 0xDBFFu) {
                    if (pos + 2 > s.size() || s[pos] != '\\' || s[pos + 1] != 'u') {
                        return false;
                    }
                    uint32_t low = 0;
                    if (!ParseHex4(s, pos + 2, low) || low < 0xDC00u || low > 0xDFFFu) {
                        return false;
                    }
                    pos += 6;
                    cp = 0x10000u + (((unit - 0xD800u) << 10) | (low - 0xDC00u));
                } else if (unit >= 0xDC00u && unit <= 0xDFFFu) {
                    return false;
                }
                AppendUtf8(tmp, cp);
                break;
            }
            default:
                return false;
        }
        if (out.size() + tmp.size() > maxBytes) {
            return false;
        }
        out.append(tmp);
    }
    return false;
}

bool SkipJsonValue(std::string_view s, std::size_t& pos) {
    SkipJsonWs(s, pos);
    if (pos >= s.size()) {
        return false;
    }
    const char c = s[pos];
    if (c == '"') {
        std::string dummy;
        return ParseJsonString(s, pos, 65536, dummy);
    }
    if (s.substr(pos, 4) == "true") {
        pos += 4;
        return true;
    }
    if (s.substr(pos, 5) == "false") {
        pos += 5;
        return true;
    }
    if (s.substr(pos, 4) == "null") {
        pos += 4;
        return true;
    }
    if (c == '-' || (c >= '0' && c <= '9')) {
        while (pos < s.size()) {
            const char ch = s[pos];
            if ((ch >= '0' && ch <= '9') || ch == '-' || ch == '+' || ch == '.' ||
                ch == 'e' || ch == 'E') {
                ++pos;
            } else {
                break;
            }
        }
        return true;
    }
    return false;
}

std::string TrimTrailingDot(std::string host) {
    while (!host.empty() && host.back() == '.') {
        host.pop_back();
    }
    return host;
}

}  // namespace

std::optional<ParsedUrl> ParseUrl(std::string_view rawUrl) {
    if (rawUrl.empty() || HasControlOrWhitespace(rawUrl)) {
        return std::nullopt;
    }

    const std::size_t colonPos = rawUrl.find(':');
    if (colonPos == std::string_view::npos || colonPos == 0) {
        return std::nullopt;
    }

    for (std::size_t i = 0; i < colonPos; ++i) {
        if (!IsValidSchemeChar(static_cast<unsigned char>(rawUrl[i]), i == 0)) {
            return std::nullopt;
        }
    }

    ParsedUrl parsed;
    parsed.scheme = ToLowerString(rawUrl.substr(0, colonPos));

    std::string_view rest = rawUrl.substr(colonPos + 1);

    const std::size_t hashPos = rest.find('#');
    if (hashPos != std::string_view::npos) {
        parsed.fragment = std::string(rest.substr(hashPos + 1));
        rest = rest.substr(0, hashPos);
    }

    const std::size_t queryPos = rest.find('?');
    if (queryPos != std::string_view::npos) {
        parsed.query = std::string(rest.substr(queryPos + 1));
        rest = rest.substr(0, queryPos);
    }

    if (rest.size() >= 2 && rest[0] == '/' && rest[1] == '/') {
        rest.remove_prefix(2);
        std::size_t authEnd = rest.find_first_of("/\\");
        std::string_view authority = rest.substr(0, authEnd);
        if (authEnd != std::string_view::npos) {
            // Backslashes in authority separator are rejected to avoid parser differentials.
            if (rest[authEnd] == '\\') {
                return std::nullopt;
            }
            parsed.path = std::string(rest.substr(authEnd));
        }

        if (authority.empty()) {
            return std::nullopt;
        }

        const std::size_t atPos = authority.rfind('@');
        if (atPos != std::string_view::npos) {
            parsed.hasUserInfo = true;
            authority = authority.substr(atPos + 1);
            if (authority.empty()) {
                return std::nullopt;
            }
        }

        if (authority.front() == '[') {
            const std::size_t closeBracket = authority.find(']');
            if (closeBracket == std::string_view::npos) {
                return std::nullopt;
            }
            parsed.host = ToLowerString(authority.substr(0, closeBracket + 1));
            std::string_view afterBracket = authority.substr(closeBracket + 1);
            if (!afterBracket.empty()) {
                if (afterBracket.front() != ':') {
                    return std::nullopt;
                }
                std::string_view port = afterBracket.substr(1);
                if (!IsValidPort(port)) {
                    return std::nullopt;
                }
                parsed.port = std::string(port);
            }
        } else {
            const std::size_t hostColon = authority.rfind(':');
            if (hostColon != std::string_view::npos) {
                std::string_view port = authority.substr(hostColon + 1);
                if (!IsValidPort(port)) {
                    return std::nullopt;
                }
                parsed.port = std::string(port);
                authority = authority.substr(0, hostColon);
            }
            if (authority.empty() || authority.find(':') != std::string_view::npos) {
                return std::nullopt;
            }
            parsed.host = ToLowerString(authority);
        }
    } else {
        parsed.path = std::string(rest);
    }

    return parsed;
}

bool IsAllowedAppHost(std::string_view host) {
    if (host.empty() || HasControlOrWhitespace(host)) {
        return false;
    }
    if (host.find('/') != std::string_view::npos ||
        host.find('\\') != std::string_view::npos ||
        host.find('@') != std::string_view::npos) {
        return false;
    }

    std::string normalized = TrimTrailingDot(ToLowerString(host));
    if (normalized == kAppDomain) {
        return true;
    }
    const std::string suffix = "." + std::string(kAppDomain);
    if (normalized.size() > suffix.size() &&
        normalized.compare(normalized.size() - suffix.size(), suffix.size(), suffix) == 0) {
        const std::string_view sub(normalized.data(), normalized.size() - suffix.size());
        if (sub.empty() || sub.front() == '.' || sub.back() == '.') {
            return false;
        }
        return true;
    }
    return false;
}

bool IsHttpsUrl(std::string_view rawUrl) {
    auto parsed = ParseUrl(rawUrl);
    return parsed.has_value() && parsed->scheme == "https" &&
           !parsed->host.empty() && !parsed->hasUserInfo;
}

bool IsInternalAppUrl(std::string_view rawUrl) {
    auto parsed = ParseUrl(rawUrl);
    if (!parsed.has_value()) {
        return false;
    }
    if (parsed->scheme != "https" || parsed->hasUserInfo) {
        return false;
    }
    if (!IsAllowedAppHost(parsed->host)) {
        return false;
    }
    return parsed->port.empty() || parsed->port == "443";
}

bool IsAllowedOrigin(std::string_view originUrl) {
    return IsInternalAppUrl(originUrl);
}

UrlAction ClassifyNavigationUrl(std::string_view rawUrl) {
    auto parsed = ParseUrl(rawUrl);
    if (!parsed.has_value()) {
        return UrlAction::Blocked;
    }

    if (parsed->scheme == "https") {
        if (parsed->host.empty() || parsed->hasUserInfo) {
            return UrlAction::Blocked;
        }
        if (IsAllowedAppHost(parsed->host) &&
            (parsed->port.empty() || parsed->port == "443")) {
            // Telegram links on t.me are already external hosts; check explicitly just in case.
            return UrlAction::Internal;
        }
        return UrlAction::External;
    }

    if (parsed->scheme == "http") {
        if (parsed->host.empty() || parsed->hasUserInfo) {
            return UrlAction::Blocked;
        }
        // Never allow cleartext HTTP inside the app window.
        return UrlAction::External;
    }

    if (parsed->scheme == "tg") {
        if (parsed->host.empty()) {
            return UrlAction::Blocked;
        }
        return UrlAction::External;
    }

    if (parsed->scheme == "mailto") {
        if (parsed->path.empty() || parsed->path.find('@') == std::string::npos) {
            return UrlAction::Blocked;
        }
        return UrlAction::External;
    }

    return UrlAction::Blocked;
}

bool IsAllowedExternalShareUrl(std::string_view rawUrl) {
    if (rawUrl.empty()) {
        return true;
    }
    auto parsed = ParseUrl(rawUrl);
    if (!parsed.has_value()) {
        return false;
    }
    if (parsed->scheme != "https" && parsed->scheme != "http") {
        return false;
    }
    return !parsed->host.empty() && !parsed->hasUserInfo;
}

std::string NormalizeUrlForCacheKey(std::string_view rawUrl) {
    auto parsed = ParseUrl(rawUrl);
    if (!parsed.has_value()) {
        return {};
    }
    std::string out = parsed->scheme + "://" + TrimTrailingDot(parsed->host);
    const bool isDefaultPort =
        (parsed->scheme == "https" && parsed->port == "443") ||
        (parsed->scheme == "http" && parsed->port == "80");
    if (!parsed->port.empty() && !isDefaultPort) {
        out.push_back(':');
        out.append(parsed->port);
    }
    if (parsed->path.empty()) {
        out.push_back('/');
    } else {
        out.append(parsed->path);
    }
    if (!parsed->query.empty()) {
        out.push_back('?');
        out.append(parsed->query);
    }
    return out;
}

std::string PercentEncodeUtf8(std::string_view input) {
    static constexpr char kHex[] = "0123456789ABCDEF";
    std::string out;
    out.reserve(input.size() * 3);
    for (unsigned char c : input) {
        if (IsUnreservedByte(c)) {
            out.push_back(static_cast<char>(c));
        } else {
            out.push_back('%');
            out.push_back(kHex[(c >> 4) & 0x0Fu]);
            out.push_back(kHex[c & 0x0Fu]);
        }
    }
    return out;
}

std::string BuildTelegramShareUrl(std::string_view title,
                                  std::string_view text,
                                  std::string_view url) {
    std::string message;
    if (!title.empty()) {
        message.append(title);
    }
    if (!text.empty()) {
        if (!message.empty()) {
            message.append("\n\n");
        }
        message.append(text);
    }

    const bool hasSafeUrl = !url.empty() && IsAllowedExternalShareUrl(url);
    std::string result = "https://t.me/share/url?url=";
    result.append(PercentEncodeUtf8(hasSafeUrl ? url : kAppHomeUrl));
    if (!message.empty()) {
        result.append("&text=");
        result.append(PercentEncodeUtf8(message));
    }
    return result;
}

std::optional<SharePayload> ParseShareMessageJson(std::string_view jsonUtf8) {
    if (jsonUtf8.empty() || jsonUtf8.size() > 32768) {
        return std::nullopt;
    }

    std::size_t pos = 0;
    SkipJsonWs(jsonUtf8, pos);
    if (pos >= jsonUtf8.size() || jsonUtf8[pos] != '{') {
        return std::nullopt;
    }
    ++pos;

    std::string type;
    SharePayload payload;
    bool first = true;

    while (true) {
        SkipJsonWs(jsonUtf8, pos);
        if (pos >= jsonUtf8.size()) {
            return std::nullopt;
        }
        if (jsonUtf8[pos] == '}') {
            ++pos;
            break;
        }
        if (!first) {
            if (jsonUtf8[pos] != ',') {
                return std::nullopt;
            }
            ++pos;
            SkipJsonWs(jsonUtf8, pos);
        }
        first = false;

        std::string key;
        if (!ParseJsonString(jsonUtf8, pos, 64, key)) {
            return std::nullopt;
        }
        SkipJsonWs(jsonUtf8, pos);
        if (pos >= jsonUtf8.size() || jsonUtf8[pos] != ':') {
            return std::nullopt;
        }
        ++pos;
        SkipJsonWs(jsonUtf8, pos);

        if (key == "type") {
            if (!ParseJsonString(jsonUtf8, pos, 32, type)) {
                return std::nullopt;
            }
        } else if (key == "title") {
            if (!ParseJsonString(jsonUtf8, pos, kMaxShareTitleBytes, payload.title)) {
                return std::nullopt;
            }
        } else if (key == "text") {
            if (!ParseJsonString(jsonUtf8, pos, kMaxShareTextBytes, payload.text)) {
                return std::nullopt;
            }
        } else if (key == "url") {
            if (!ParseJsonString(jsonUtf8, pos, kMaxShareUrlBytes, payload.url)) {
                return std::nullopt;
            }
        } else {
            if (!SkipJsonValue(jsonUtf8, pos)) {
                return std::nullopt;
            }
        }
    }

    SkipJsonWs(jsonUtf8, pos);
    if (pos != jsonUtf8.size()) {
        return std::nullopt;
    }
    if (type != "share") {
        return std::nullopt;
    }
    if (!IsAllowedExternalShareUrl(payload.url)) {
        return std::nullopt;
    }
    if (payload.title.empty() && payload.text.empty() && payload.url.empty()) {
        return std::nullopt;
    }
    return payload;
}

}  // namespace hnknta2
