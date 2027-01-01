#pragma once

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace hnknta2 {

inline constexpr std::size_t kDefaultMaxCacheEntryBytes = 4u * 1024u * 1024u;
inline constexpr std::size_t kDefaultMaxCacheTotalBytes = 50u * 1024u * 1024u;

struct CacheEntry {
    std::string url;
    std::string contentType;
    std::vector<std::uint8_t> body;
};

std::string Sha256Hex(std::string_view input);

bool CacheControlForbidsStore(std::string_view cacheControlHeader);

bool ShouldCacheResponse(std::string_view url,
                         int statusCode,
                         std::string_view method,
                         std::string_view cacheControlHeader,
                         std::size_t bodySize,
                         std::size_t maxEntryBytes = kDefaultMaxCacheEntryBytes);

class OfflineCache {
public:
    explicit OfflineCache(std::filesystem::path cacheDir,
                          std::size_t maxTotalBytes = kDefaultMaxCacheTotalBytes,
                          std::size_t maxEntryBytes = kDefaultMaxCacheEntryBytes);

    bool Put(std::string_view url,
             std::string_view contentType,
             const std::vector<std::uint8_t>& body,
             std::uint64_t timestampSec = 0);

    std::optional<CacheEntry> Get(std::string_view url) const;

    std::size_t TotalStoredBytes() const;
    std::size_t EntryCount() const;
    void Clear();

private:
    struct IndexItem {
        std::string key;
        std::string url;
        std::string contentType;
        std::size_t size = 0;
        std::uint64_t timestampSec = 0;
    };

    std::filesystem::path BodyPath(const std::string& key) const;
    std::filesystem::path MetaPath(const std::string& key) const;
    std::optional<IndexItem> ReadMeta(const std::filesystem::path& metaPath) const;
    std::vector<IndexItem> ListEntries() const;
    void EnforceLimit();

    std::filesystem::path cacheDir_;
    std::size_t maxTotalBytes_;
    std::size_t maxEntryBytes_;
};

}  // namespace hnknta2
