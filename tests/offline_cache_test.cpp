#include "offline_cache.h"

#include <chrono>
#include <cstdint>
#include <filesystem>
#include <iostream>
#include <string>
#include <vector>

namespace {

int g_failures = 0;

void Expect(bool cond, const char* expr, int line) {
    if (!cond) {
        std::cerr << "FAIL line " << line << ": " << expr << "\n";
        ++g_failures;
    }
}

#define EXPECT(expr) Expect((expr), #expr, __LINE__)

std::vector<std::uint8_t> ToBytes(const std::string& s) {
    return std::vector<std::uint8_t>(s.begin(), s.end());
}

std::string FromBytes(const std::vector<std::uint8_t>& b) {
    return std::string(b.begin(), b.end());
}

struct TempDir {
    std::filesystem::path path;
    TempDir() {
        const auto stamp = std::chrono::steady_clock::now().time_since_epoch().count();
        path = std::filesystem::temp_directory_path() /
               ("hnknta2_cache_test_" + std::to_string(stamp));
        std::error_code ec;
        std::filesystem::remove_all(path, ec);
        std::filesystem::create_directories(path, ec);
    }
    ~TempDir() {
        std::error_code ec;
        std::filesystem::remove_all(path, ec);
    }
};

void TestSha256() {
    // Known NIST test vectors.
    EXPECT(hnknta2::Sha256Hex("") ==
           "e3b0c44298fc1c149afbf4c8996fb92427ae41e4649b934ca495991b7852b855");
    EXPECT(hnknta2::Sha256Hex("abc") ==
           "ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad");
}

void TestCachePolicy() {
    EXPECT(!hnknta2::CacheControlForbidsStore(""));
    EXPECT(!hnknta2::CacheControlForbidsStore("public, max-age=3600"));
    EXPECT(!hnknta2::CacheControlForbidsStore("no-cache, must-revalidate"));
    EXPECT(hnknta2::CacheControlForbidsStore("no-store"));
    EXPECT(hnknta2::CacheControlForbidsStore("private, NO-STORE, max-age=0"));

    EXPECT(hnknta2::ShouldCacheResponse("https://nikita2.pp.ua/", 200, "GET",
                                        "public, max-age=60", 1024));
    EXPECT(!hnknta2::ShouldCacheResponse("https://nikita2.pp.ua/", 200, "POST",
                                         "", 1024));
    EXPECT(!hnknta2::ShouldCacheResponse("https://nikita2.pp.ua/", 404, "GET",
                                         "", 1024));
    EXPECT(!hnknta2::ShouldCacheResponse("https://nikita2.pp.ua/", 200, "GET",
                                         "no-store", 1024));
    EXPECT(!hnknta2::ShouldCacheResponse("https://evil.com/", 200, "GET", "", 1024));
    EXPECT(!hnknta2::ShouldCacheResponse("http://nikita2.pp.ua/", 200, "GET", "", 1024));
    EXPECT(!hnknta2::ShouldCacheResponse("https://nikita2.pp.ua/", 200, "GET", "", 0));
    EXPECT(!hnknta2::ShouldCacheResponse("https://nikita2.pp.ua/", 200, "GET", "",
                                         hnknta2::kDefaultMaxCacheEntryBytes + 1));
}

void TestPutGetOverwriteAndNormalization() {
    TempDir tmp;
    hnknta2::OfflineCache cache(tmp.path, 1024, 512);

    EXPECT(cache.Put("https://nikita2.pp.ua/index.html#section",
                     "text/html; charset=utf-8", ToBytes("<h1>v1</h1>"), 100));
    auto hit1 = cache.Get("HTTPS://NIKITA2.PP.UA:443/index.html");
    EXPECT(hit1.has_value());
    EXPECT(hit1->contentType == "text/html; charset=utf-8");
    EXPECT(FromBytes(hit1->body) == "<h1>v1</h1>");

    // Overwrite same normalized URL.
    EXPECT(cache.Put("https://nikita2.pp.ua/index.html",
                     "text/html", ToBytes("<h1>v2</h1>"), 200));
    auto hit2 = cache.Get("https://nikita2.pp.ua/index.html");
    EXPECT(hit2.has_value() && FromBytes(hit2->body) == "<h1>v2</h1>");
    EXPECT(cache.EntryCount() == 1);

    // Reject external URLs, traversal-like schemes, and oversized entries.
    EXPECT(!cache.Put("https://evil.com/a", "text/plain", ToBytes("x"), 300));
    EXPECT(!cache.Put("https://nikita2.pp.ua/big", "text/plain",
                      std::vector<std::uint8_t>(600, 'a'), 300));
    EXPECT(!cache.Get("https://evil.com/a").has_value());
}

void TestEviction() {
    TempDir tmp;
    hnknta2::OfflineCache cache(tmp.path, 250, 200);

    EXPECT(cache.Put("https://nikita2.pp.ua/1", "text/plain",
                     std::vector<std::uint8_t>(100, '1'), 10));
    EXPECT(cache.Put("https://nikita2.pp.ua/2", "text/plain",
                     std::vector<std::uint8_t>(100, '2'), 20));
    // Adding third 100-byte entry pushes total to 300 > 250, so oldest (/1) is evicted.
    EXPECT(cache.Put("https://nikita2.pp.ua/3", "text/plain",
                     std::vector<std::uint8_t>(100, '3'), 30));

    EXPECT(!cache.Get("https://nikita2.pp.ua/1").has_value());
    EXPECT(cache.Get("https://nikita2.pp.ua/2").has_value());
    EXPECT(cache.Get("https://nikita2.pp.ua/3").has_value());
    EXPECT(cache.TotalStoredBytes() == 200);

    cache.Clear();
    EXPECT(cache.EntryCount() == 0);
}

void TestContentTypeSanitization() {
    TempDir tmp;
    hnknta2::OfflineCache cache(tmp.path, 1024, 512);
    EXPECT(cache.Put("https://nikita2.pp.ua/hdr", "text/plain\r\nX-Evil: 1",
                     ToBytes("ok"), 100));
    auto hit = cache.Get("https://nikita2.pp.ua/hdr");
    EXPECT(hit.has_value());
    EXPECT(hit->contentType.find('\r') == std::string::npos);
    EXPECT(hit->contentType.find('\n') == std::string::npos);
}

}  // namespace

int main() {
    TestSha256();
    TestCachePolicy();
    TestPutGetOverwriteAndNormalization();
    TestEviction();
    TestContentTypeSanitization();

    if (g_failures != 0) {
        std::cerr << g_failures << " test failure(s)\n";
        return 1;
    }
    std::cout << "offline_cache_test: ALL PASSED\n";
    return 0;
}
