#include "url_policy.h"

#include <cstdlib>
#include <iostream>
#include <string>

namespace {

int g_failures = 0;

void Expect(bool cond, const char* expr, int line) {
    if (!cond) {
        std::cerr << "FAIL line " << line << ": " << expr << "\n";
        ++g_failures;
    }
}

#define EXPECT(expr) Expect((expr), #expr, __LINE__)

void TestHostValidation() {
    EXPECT(hnknta2::IsAllowedAppHost("nikita2.pp.ua"));
    EXPECT(hnknta2::IsAllowedAppHost("NIKITA2.PP.UA"));
    EXPECT(hnknta2::IsAllowedAppHost("nikita2.pp.ua."));
    EXPECT(hnknta2::IsAllowedAppHost("sub.nikita2.pp.ua"));
    EXPECT(hnknta2::IsAllowedAppHost("a.b.nikita2.pp.ua"));

    EXPECT(!hnknta2::IsAllowedAppHost(""));
    EXPECT(!hnknta2::IsAllowedAppHost("notnikita2.pp.ua"));
    EXPECT(!hnknta2::IsAllowedAppHost("nikita2.pp.ua.evil.com"));
    EXPECT(!hnknta2::IsAllowedAppHost(".nikita2.pp.ua"));
    EXPECT(!hnknta2::IsAllowedAppHost("evil.com"));
    EXPECT(!hnknta2::IsAllowedAppHost("nikita2.pp.ua@evil.com"));
    EXPECT(!hnknta2::IsAllowedAppHost("nikita2.pp.ua/evil"));
    EXPECT(!hnknta2::IsAllowedAppHost("nikita2.pp.ua\\evil"));
}

void TestInternalAndNavigationUrls() {
    EXPECT(hnknta2::IsInternalAppUrl("https://nikita2.pp.ua/"));
    EXPECT(hnknta2::IsInternalAppUrl("https://nikita2.pp.ua:443/page?a=1#frag"));
    EXPECT(hnknta2::IsInternalAppUrl("https://sub.nikita2.pp.ua/app.js"));

    // Classic contains() bypasses and downgrade attacks must never be Internal.
    EXPECT(!hnknta2::IsInternalAppUrl("https://evil.com/?nikita2.pp.ua"));
    EXPECT(!hnknta2::IsInternalAppUrl("https://evil.com/nikita2.pp.ua"));
    EXPECT(!hnknta2::IsInternalAppUrl("https://nikita2.pp.ua@evil.com/"));
    EXPECT(!hnknta2::IsInternalAppUrl("https://nikita2.pp.ua\\@evil.com/"));
    EXPECT(!hnknta2::IsInternalAppUrl("http://nikita2.pp.ua/"));
    EXPECT(!hnknta2::IsInternalAppUrl("https://nikita2.pp.ua:8443/"));
    EXPECT(!hnknta2::IsInternalAppUrl("file:///C:/Windows/System32/cmd.exe"));
    EXPECT(!hnknta2::IsInternalAppUrl("javascript:alert(1)"));

    EXPECT(hnknta2::ClassifyNavigationUrl("https://nikita2.pp.ua/news") ==
           hnknta2::UrlAction::Internal);
    EXPECT(hnknta2::ClassifyNavigationUrl("https://t.me/channel") ==
           hnknta2::UrlAction::External);
    EXPECT(hnknta2::ClassifyNavigationUrl("tg://resolve?domain=channel") ==
           hnknta2::UrlAction::External);
    EXPECT(hnknta2::ClassifyNavigationUrl("http://example.com/") ==
           hnknta2::UrlAction::External);
    EXPECT(hnknta2::ClassifyNavigationUrl("http://nikita2.pp.ua/") ==
           hnknta2::UrlAction::External);
    EXPECT(hnknta2::ClassifyNavigationUrl("mailto:test@example.com") ==
           hnknta2::UrlAction::External);
    EXPECT(hnknta2::ClassifyNavigationUrl("https://evil.com/?nikita2.pp.ua") ==
           hnknta2::UrlAction::External);

    // Dangerous schemes must be Blocked.
    EXPECT(hnknta2::ClassifyNavigationUrl("file:///C:/test.exe") ==
           hnknta2::UrlAction::Blocked);
    EXPECT(hnknta2::ClassifyNavigationUrl("javascript:void(0)") ==
           hnknta2::UrlAction::Blocked);
    EXPECT(hnknta2::ClassifyNavigationUrl("ms-msdt:/id PCWDiagnostic") ==
           hnknta2::UrlAction::Blocked);
    EXPECT(hnknta2::ClassifyNavigationUrl("data:text/html,<script>") ==
           hnknta2::UrlAction::Blocked);
    EXPECT(hnknta2::ClassifyNavigationUrl("cmd://run") ==
           hnknta2::UrlAction::Blocked);
    EXPECT(hnknta2::ClassifyNavigationUrl("mailto:not-an-email") ==
           hnknta2::UrlAction::Blocked);
    EXPECT(hnknta2::ClassifyNavigationUrl("tg://") ==
           hnknta2::UrlAction::Blocked);
    EXPECT(hnknta2::ClassifyNavigationUrl("https://user:pass@evil.com/") ==
           hnknta2::UrlAction::Blocked);
    EXPECT(hnknta2::ClassifyNavigationUrl("https://evil.com/\r\nInjected") ==
           hnknta2::UrlAction::Blocked);
}

void TestOriginAndNormalization() {
    EXPECT(hnknta2::IsAllowedOrigin("https://nikita2.pp.ua"));
    EXPECT(hnknta2::IsAllowedOrigin("https://nikita2.pp.ua/some/page"));
    EXPECT(!hnknta2::IsAllowedOrigin("http://nikita2.pp.ua"));
    EXPECT(!hnknta2::IsAllowedOrigin("https://evil.com"));
    EXPECT(!hnknta2::IsAllowedOrigin("https://evil.com/?https://nikita2.pp.ua"));

    EXPECT(hnknta2::NormalizeUrlForCacheKey("HTTPS://NIKITA2.PP.UA:443") ==
           "https://nikita2.pp.ua/");
    EXPECT(hnknta2::NormalizeUrlForCacheKey("https://nikita2.pp.ua/a?b=1#top") ==
           "https://nikita2.pp.ua/a?b=1");
    EXPECT(hnknta2::NormalizeUrlForCacheKey("https://nikita2.pp.ua./a") ==
           "https://nikita2.pp.ua/a");
}

void TestTelegramShareAndPercentEncoding() {
    EXPECT(hnknta2::PercentEncodeUtf8("a b&c=1") == "a%20b%26c%3D1");
    const std::string tg = hnknta2::BuildTelegramShareUrl(
        "Title", "Привет мир", "https://nikita2.pp.ua/post?id=5");
    EXPECT(tg.rfind("https://t.me/share/url?url=", 0) == 0);
    EXPECT(tg.find("https%3A%2F%2Fnikita2.pp.ua%2Fpost%3Fid%3D5") != std::string::npos);
    EXPECT(tg.find("&text=Title%0A%0A") != std::string::npos);

    // Unsafe share URL falls back to kAppHomeUrl.
    const std::string safeTg = hnknta2::BuildTelegramShareUrl(
        "T", "B", "javascript:alert(1)");
    EXPECT(safeTg.find("javascript") == std::string::npos);
    EXPECT(safeTg.find("https%3A%2F%2Fnikita2.pp.ua%2F") != std::string::npos);
}

void TestParseShareMessageJson() {
    auto ok = hnknta2::ParseShareMessageJson(
        R"({"type":"share","title":"Заголовок","text":"Строка 1\nСтрока 2 \"ok\"","url":"https://nikita2.pp.ua/1"})");
    EXPECT(ok.has_value());
    EXPECT(ok->title == "Заголовок");
    EXPECT(ok->text == "Строка 1\nСтрока 2 \"ok\"");
    EXPECT(ok->url == "https://nikita2.pp.ua/1");

    // Unicode escape and surrogate pair.
    auto uni = hnknta2::ParseShareMessageJson(
        R"({"type":"share","title":"\u041F\u0440\u0438\u0432\u0435\u0442 \uD83D\uDE00","text":"","url":""})");
    EXPECT(uni.has_value());
    EXPECT(uni->title == "Привет \xF0\x9F\x98\x80");

    // Reject non-share, dangerous URL, empty payload, malformed JSON, trailing garbage.
    EXPECT(!hnknta2::ParseShareMessageJson(R"({"type":"other","title":"a"})").has_value());
    EXPECT(!hnknta2::ParseShareMessageJson(R"({"type":"share","title":"a","url":"file:///c:/a"})").has_value());
    EXPECT(!hnknta2::ParseShareMessageJson(R"({"type":"share","title":"","text":"","url":""})").has_value());
    EXPECT(!hnknta2::ParseShareMessageJson(R"({"type":"share","title":"a"} trailing)").has_value());
    EXPECT(!hnknta2::ParseShareMessageJson(R"({"type":"share","title":"unterminated)").has_value());
    const char* loneSurrogateJson = R"({"type":"share","title":"\uD800"})";
    EXPECT(!hnknta2::ParseShareMessageJson(loneSurrogateJson).has_value());

    // Oversized title must be rejected.
    std::string hugeTitle(hnknta2::kMaxShareTitleBytes + 1, 'a');
    EXPECT(!hnknta2::ParseShareMessageJson(
                std::string(R"({"type":"share","title":")") + hugeTitle + R"("})")
                .has_value());

    // Unknown primitive field skipped cleanly.
    auto extra = hnknta2::ParseShareMessageJson(
        R"({"type":"share","extra":123,"flag":true,"title":"ok"})");
    EXPECT(extra.has_value() && extra->title == "ok");
}

}  // namespace

int main() {
    TestHostValidation();
    TestInternalAndNavigationUrls();
    TestOriginAndNormalization();
    TestTelegramShareAndPercentEncoding();
    TestParseShareMessageJson();

    if (g_failures != 0) {
        std::cerr << g_failures << " test failure(s)\n";
        return 1;
    }
    std::cout << "url_policy_test: ALL PASSED\n";
    return 0;
}
