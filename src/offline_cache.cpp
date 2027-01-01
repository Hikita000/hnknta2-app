#include "offline_cache.h"

#include "url_policy.h"

#include <algorithm>
#include <array>
#include <chrono>
#include <fstream>
#include <sstream>

namespace hnknta2 {
namespace {

constexpr std::string_view kMetaMagic = "HNKNTA2-CACHE-V1";

std::string ToLowerAscii(std::string_view sv) {
    std::string out;
    out.reserve(sv.size());
    for (unsigned char c : sv) {
        if (c >= 'A' && c <= 'Z') {
            out.push_back(static_cast<char>(c - 'A' + 'a'));
        } else {
            out.push_back(static_cast<char>(c));
        }
    }
    return out;
}

std::string TrimAscii(std::string_view sv) {
    std::size_t start = 0;
    while (start < sv.size() && (sv[start] == ' ' || sv[start] == '\t' ||
                                 sv[start] == '\r' || sv[start] == '\n')) {
        ++start;
    }
    std::size_t end = sv.size();
    while (end > start && (sv[end - 1] == ' ' || sv[end - 1] == '\t' ||
                           sv[end - 1] == '\r' || sv[end - 1] == '\n')) {
        --end;
    }
    return std::string(sv.substr(start, end - start));
}

std::string SanitizeSingleLine(std::string_view sv) {
    std::string out;
    out.reserve(sv.size());
    for (unsigned char c : sv) {
        if (c == '\r' || c == '\n' || c == '\0') {
            continue;
        }
        out.push_back(static_cast<char>(c));
    }
    return out;
}

std::uint64_t CurrentUnixSeconds() {
    using namespace std::chrono;
    return static_cast<std::uint64_t>(
        duration_cast<seconds>(system_clock::now().time_since_epoch()).count());
}

inline std::uint32_t RotR(std::uint32_t x, unsigned int n) {
    return (x >> n) | (x << (32u - n));
}

std::array<std::uint8_t, 32> Sha256Digest(const std::uint8_t* data, std::size_t len) {
    static constexpr std::array<std::uint32_t, 64> k = {
        0x428a2f98u, 0x71374491u, 0xb5c0fbcfu, 0xe9b5dba5u, 0x3956c25bu, 0x59f111f1u,
        0x923f82a4u, 0xab1c5ed5u, 0xd807aa98u, 0x12835b01u, 0x243185beu, 0x550c7dc3u,
        0x72be5d74u, 0x80deb1feu, 0x9bdc06a7u, 0xc19bf174u, 0xe49b69c1u, 0xefbe4786u,
        0x0fc19dc6u, 0x240ca1ccu, 0x2de92c6fu, 0x4a7484aau, 0x5cb0a9dcu, 0x76f988dau,
        0x983e5152u, 0xa831c66du, 0xb00327c8u, 0xbf597fc7u, 0xc6e00bf3u, 0xd5a79147u,
        0x06ca6351u, 0x14292967u, 0x27b70a85u, 0x2e1b2138u, 0x4d2c6dfcu, 0x53380d13u,
        0x650a7354u, 0x766a0abbu, 0x81c2c92eu, 0x92722c85u, 0xa2bfe8a1u, 0xa81a664bu,
        0xc24b8b70u, 0xc76c51a3u, 0xd192e819u, 0xd6990624u, 0xf40e3585u, 0x106aa070u,
        0x19a4c116u, 0x1e376c08u, 0x2748774cu, 0x34b0bcb5u, 0x391c0cb3u, 0x4ed8aa4au,
        0x5b9cca4fu, 0x682e6ff3u, 0x748f82eeu, 0x78a5636fu, 0x84c87814u, 0x8cc70208u,
        0x90befffau, 0xa4506cebu, 0xbef9a3f7u, 0xc67178f2u};

    std::uint32_t h[8] = {0x6a09e667u, 0xbb67ae85u, 0x3c6ef372u, 0xa54ff53au,
                          0x510e527fu, 0x9b05688cu, 0x1f83d9abu, 0x5be0cd19u};

    std::vector<std::uint8_t> padded(data, data + len);
    padded.push_back(0x80u);
    while ((padded.size() % 64u) != 56u) {
        padded.push_back(0x00u);
    }
    const std::uint64_t bitLen = static_cast<std::uint64_t>(len) * 8u;
    for (int i = 7; i >= 0; --i) {
        padded.push_back(static_cast<std::uint8_t>((bitLen >> (i * 8)) & 0xFFu));
    }

    std::array<std::uint32_t, 64> w{};
    for (std::size_t offset = 0; offset < padded.size(); offset += 64u) {
        for (std::size_t i = 0; i < 16u; ++i) {
            w[i] = (static_cast<std::uint32_t>(padded[offset + i * 4]) << 24) |
                   (static_cast<std::uint32_t>(padded[offset + i * 4 + 1]) << 16) |
                   (static_cast<std::uint32_t>(padded[offset + i * 4 + 2]) << 8) |
                   static_cast<std::uint32_t>(padded[offset + i * 4 + 3]);
        }
        for (std::size_t i = 16u; i < 64u; ++i) {
            const std::uint32_t s0 = RotR(w[i - 15], 7) ^ RotR(w[i - 15], 18) ^ (w[i - 15] >> 3);
            const std::uint32_t s1 = RotR(w[i - 2], 17) ^ RotR(w[i - 2], 19) ^ (w[i - 2] >> 10);
            w[i] = w[i - 16] + s0 + w[i - 7] + s1;
        }

        std::uint32_t a = h[0], b = h[1], c = h[2], d = h[3];
        std::uint32_t e = h[4], f = h[5], g = h[6], hh = h[7];

        for (std::size_t i = 0; i < 64u; ++i) {
            const std::uint32_t s1 = RotR(e, 6) ^ RotR(e, 11) ^ RotR(e, 25);
            const std::uint32_t ch = (e & f) ^ ((~e) & g);
            const std::uint32_t temp1 = hh + s1 + ch + k[i] + w[i];
            const std::uint32_t s0 = RotR(a, 2) ^ RotR(a, 13) ^ RotR(a, 22);
            const std::uint32_t maj = (a & b) ^ (a & c) ^ (b & c);
            const std::uint32_t temp2 = s0 + maj;

            hh = g;
            g = f;
            f = e;
            e = d + temp1;
            d = c;
            c = b;
            b = a;
            a = temp1 + temp2;
        }

        h[0] += a;
        h[1] += b;
        h[2] += c;
        h[3] += d;
        h[4] += e;
        h[5] += f;
        h[6] += g;
        h[7] += hh;
    }

    std::array<std::uint8_t, 32> digest{};
    for (std::size_t i = 0; i < 8u; ++i) {
        digest[i * 4] = static_cast<std::uint8_t>((h[i] >> 24) & 0xFFu);
        digest[i * 4 + 1] = static_cast<std::uint8_t>((h[i] >> 16) & 0xFFu);
        digest[i * 4 + 2] = static_cast<std::uint8_t>((h[i] >> 8) & 0xFFu);
        digest[i * 4 + 3] = static_cast<std::uint8_t>(h[i] & 0xFFu);
    }
    return digest;
}

bool AtomicReplaceFile(const std::filesystem::path& tempPath,
                       const std::filesystem::path& finalPath) {
    std::error_code ec;
    std::filesystem::rename(tempPath, finalPath, ec);
    if (!ec) {
        return true;
    }
    // On Windows rename fails if destination already exists.
    std::filesystem::remove(finalPath, ec);
    ec.clear();
    std::filesystem::rename(tempPath, finalPath, ec);
    if (ec) {
        std::filesystem::remove(tempPath, ec);
        return false;
    }
    return true;
}

}  // namespace

std::string Sha256Hex(std::string_view input) {
    static constexpr char kHex[] = "0123456789abcdef";
    const auto digest = Sha256Digest(
        reinterpret_cast<const std::uint8_t*>(input.data()), input.size());
    std::string hex;
    hex.reserve(64);
    for (std::uint8_t b : digest) {
        hex.push_back(kHex[(b >> 4) & 0x0Fu]);
        hex.push_back(kHex[b & 0x0Fu]);
    }
    return hex;
}

bool CacheControlForbidsStore(std::string_view cacheControlHeader) {
    if (cacheControlHeader.empty()) {
        return false;
    }
    std::size_t start = 0;
    while (start < cacheControlHeader.size()) {
        const std::size_t comma = cacheControlHeader.find(',', start);
        const std::string_view rawToken =
            comma == std::string_view::npos
                ? cacheControlHeader.substr(start)
                : cacheControlHeader.substr(start, comma - start);
        std::string token = ToLowerAscii(TrimAscii(rawToken));
        const std::size_t eq = token.find('=');
        if (eq != std::string::npos) {
            token = TrimAscii(token.substr(0, eq));
        }
        if (token == "no-store") {
            return true;
        }
        if (comma == std::string_view::npos) {
            break;
        }
        start = comma + 1;
    }
    return false;
}

bool ShouldCacheResponse(std::string_view url,
                         int statusCode,
                         std::string_view method,
                         std::string_view cacheControlHeader,
                         std::size_t bodySize,
                         std::size_t maxEntryBytes) {
    if (ToLowerAscii(method) != "get") {
        return false;
    }
    if (statusCode != 200) {
        return false;
    }
    if (!IsInternalAppUrl(url)) {
        return false;
    }
    if (bodySize == 0 || bodySize > maxEntryBytes) {
        return false;
    }
    if (CacheControlForbidsStore(cacheControlHeader)) {
        return false;
    }
    return true;
}

OfflineCache::OfflineCache(std::filesystem::path cacheDir,
                           std::size_t maxTotalBytes,
                           std::size_t maxEntryBytes)
    : cacheDir_(std::move(cacheDir)),
      maxTotalBytes_(maxTotalBytes),
      maxEntryBytes_(maxEntryBytes) {}

std::filesystem::path OfflineCache::BodyPath(const std::string& key) const {
    return cacheDir_ / (key + ".bin");
}

std::filesystem::path OfflineCache::MetaPath(const std::string& key) const {
    return cacheDir_ / (key + ".meta");
}

bool OfflineCache::Put(std::string_view url,
                       std::string_view contentType,
                       const std::vector<std::uint8_t>& body,
                       std::uint64_t timestampSec) {
    if (!IsInternalAppUrl(url)) {
        return false;
    }
    if (body.empty() || body.size() > maxEntryBytes_ || body.size() > maxTotalBytes_) {
        return false;
    }

    const std::string normalizedUrl = NormalizeUrlForCacheKey(url);
    if (normalizedUrl.empty()) {
        return false;
    }

    std::error_code ec;
    std::filesystem::create_directories(cacheDir_, ec);
    if (ec) {
        return false;
    }

    const std::string key = Sha256Hex(normalizedUrl);
    const std::uint64_t ts = timestampSec == 0 ? CurrentUnixSeconds() : timestampSec;
    const std::string safeType = SanitizeSingleLine(
        contentType.empty() ? std::string_view("application/octet-stream") : contentType);

    const std::filesystem::path bodyTmp = cacheDir_ / (key + ".bin.tmp");
    const std::filesystem::path metaTmp = cacheDir_ / (key + ".meta.tmp");

    {
        std::ofstream bodyOut(bodyTmp, std::ios::binary | std::ios::trunc);
        if (!bodyOut) {
            return false;
        }
        bodyOut.write(reinterpret_cast<const char*>(body.data()),
                      static_cast<std::streamsize>(body.size()));
        if (!bodyOut) {
            std::filesystem::remove(bodyTmp, ec);
            return false;
        }
    }

    {
        std::ofstream metaOut(metaTmp, std::ios::binary | std::ios::trunc);
        if (!metaOut) {
            std::filesystem::remove(bodyTmp, ec);
            return false;
        }
        metaOut << kMetaMagic << '\n'
                << normalizedUrl << '\n'
                << safeType << '\n'
                << body.size() << '\n'
                << ts << '\n';
        if (!metaOut) {
            std::filesystem::remove(bodyTmp, ec);
            std::filesystem::remove(metaTmp, ec);
            return false;
        }
    }

    if (!AtomicReplaceFile(bodyTmp, BodyPath(key))) {
        std::filesystem::remove(metaTmp, ec);
        return false;
    }
    if (!AtomicReplaceFile(metaTmp, MetaPath(key))) {
        std::filesystem::remove(BodyPath(key), ec);
        return false;
    }

    EnforceLimit();
    return true;
}

std::optional<OfflineCache::IndexItem> OfflineCache::ReadMeta(
    const std::filesystem::path& metaPath) const {
    std::ifstream in(metaPath, std::ios::binary);
    if (!in) {
        return std::nullopt;
    }

    std::string magic, url, contentType, sizeStr, tsStr;
    if (!std::getline(in, magic) || !std::getline(in, url) ||
        !std::getline(in, contentType) || !std::getline(in, sizeStr) ||
        !std::getline(in, tsStr)) {
        return std::nullopt;
    }

    magic = TrimAscii(magic);
    url = TrimAscii(url);
    contentType = TrimAscii(contentType);
    if (magic != kMetaMagic || url.empty() || contentType.empty()) {
        return std::nullopt;
    }

    std::size_t size = 0;
    std::uint64_t ts = 0;
    try {
        size = static_cast<std::size_t>(std::stoull(sizeStr));
        ts = std::stoull(tsStr);
    } catch (...) {
        return std::nullopt;
    }

    IndexItem item;
    item.key = metaPath.stem().string();
    item.url = std::move(url);
    item.contentType = std::move(contentType);
    item.size = size;
    item.timestampSec = ts;
    return item;
}

std::optional<CacheEntry> OfflineCache::Get(std::string_view url) const {
    if (!IsInternalAppUrl(url)) {
        return std::nullopt;
    }
    const std::string normalizedUrl = NormalizeUrlForCacheKey(url);
    if (normalizedUrl.empty()) {
        return std::nullopt;
    }

    const std::string key = Sha256Hex(normalizedUrl);
    const auto meta = ReadMeta(MetaPath(key));
    if (!meta.has_value() || meta->url != normalizedUrl) {
        return std::nullopt;
    }
    if (meta->size == 0 || meta->size > maxEntryBytes_) {
        return std::nullopt;
    }

    std::error_code ec;
    const auto fileSize = std::filesystem::file_size(BodyPath(key), ec);
    if (ec || fileSize != meta->size) {
        return std::nullopt;
    }

    std::ifstream in(BodyPath(key), std::ios::binary);
    if (!in) {
        return std::nullopt;
    }

    CacheEntry entry;
    entry.url = meta->url;
    entry.contentType = meta->contentType;
    entry.body.resize(meta->size);
    in.read(reinterpret_cast<char*>(entry.body.data()),
            static_cast<std::streamsize>(meta->size));
    if (!in) {
        return std::nullopt;
    }
    return entry;
}

std::vector<OfflineCache::IndexItem> OfflineCache::ListEntries() const {
    std::vector<IndexItem> items;
    std::error_code ec;
    if (!std::filesystem::exists(cacheDir_, ec)) {
        return items;
    }
    for (const auto& entry : std::filesystem::directory_iterator(cacheDir_, ec)) {
        if (!entry.is_regular_file(ec)) {
            continue;
        }
        if (entry.path().extension() != ".meta") {
            continue;
        }
        auto meta = ReadMeta(entry.path());
        if (meta.has_value()) {
            items.push_back(std::move(*meta));
        }
    }
    return items;
}

std::size_t OfflineCache::TotalStoredBytes() const {
    std::size_t total = 0;
    for (const auto& item : ListEntries()) {
        total += item.size;
    }
    return total;
}

std::size_t OfflineCache::EntryCount() const {
    return ListEntries().size();
}

void OfflineCache::Clear() {
    std::error_code ec;
    if (!std::filesystem::exists(cacheDir_, ec)) {
        return;
    }
    for (const auto& entry : std::filesystem::directory_iterator(cacheDir_, ec)) {
        std::filesystem::remove(entry.path(), ec);
    }
}

void OfflineCache::EnforceLimit() {
    auto items = ListEntries();
    std::size_t total = 0;
    for (const auto& item : items) {
        total += item.size;
    }
    if (total <= maxTotalBytes_) {
        return;
    }

    std::sort(items.begin(), items.end(), [](const IndexItem& a, const IndexItem& b) {
        if (a.timestampSec != b.timestampSec) {
            return a.timestampSec < b.timestampSec;
        }
        return a.key < b.key;
    });

    std::error_code ec;
    for (const auto& item : items) {
        if (total <= maxTotalBytes_) {
            break;
        }
        std::filesystem::remove(BodyPath(item.key), ec);
        std::filesystem::remove(MetaPath(item.key), ec);
        if (item.size <= total) {
            total -= item.size;
        } else {
            total = 0;
        }
    }
}

}  // namespace hnknta2
