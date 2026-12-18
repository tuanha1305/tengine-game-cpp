#include "cook_cache.h"

#include <te/core/hash.h>
#include <te/core/log.h>
#include <te/platform/platform.h>

#include <cstring>
#include <filesystem>

namespace te::cook {

namespace {

struct CacheHeader {
    u32 magic = 0x31434354; // 'TCC1'
    u32 version = kCookCacheVersion;
    u64 key = 0;
    u64 size = 0;
    u64 hash = 0; // hash blob (phat hien file hong/ghi do)
};

} // namespace

bool CookCache::open(const std::string& dir) {
    std::error_code ec;
    std::filesystem::create_directories(dir, ec);
    if (ec && !std::filesystem::is_directory(dir, ec)) {
        TE_LOG_WARN("cooker", "cache: khong tao duoc thu muc '%s' -> tat cache", dir.c_str());
        m_enabled = false;
        return false;
    }
    m_dir = dir;
    m_enabled = true;
    return true;
}

std::string CookCache::pathFor(u64 key) const {
    return m_dir + "/" + hex16(key) + ".tcc";
}

bool CookCache::get(u64 key, Vector<u8>& out) {
    if (!m_enabled) return false;
    const std::string path = pathFor(key);
    Vector<u8> file;
    if (!platform::fileExists(path.c_str()) || !platform::readFile(path.c_str(), file) || file.size() < sizeof(CacheHeader)) {
        std::lock_guard<std::mutex> lock(m_mutex);
        ++m_stats.misses;
        return false;
    }
    CacheHeader h;
    std::memcpy(&h, file.data(), sizeof(h));
    const CacheHeader ref;
    if (h.magic != ref.magic || h.version != kCookCacheVersion || h.key != key || h.size != file.size() - sizeof(CacheHeader) ||
        h.hash != hashBytes(file.data() + sizeof(CacheHeader), static_cast<usize>(h.size))) {
        TE_LOG_WARN("cooker", "cache: file hong/khac phien ban '%s' (%llu byte) -> cook lai", path.c_str(),
                    static_cast<unsigned long long>(file.size()));
        std::lock_guard<std::mutex> lock(m_mutex);
        ++m_stats.misses;
        ++m_stats.errors;
        return false;
    }
    out.resize(static_cast<usize>(h.size));
    if (h.size) std::memcpy(out.data(), file.data() + sizeof(CacheHeader), static_cast<usize>(h.size));
    std::lock_guard<std::mutex> lock(m_mutex);
    ++m_stats.hits;
    m_stats.hitBytes += h.size;
    return true;
}

void CookCache::put(u64 key, Span<const u8> blob) {
    if (!m_enabled) return;
    const std::string path = pathFor(key);
    if (platform::fileExists(path.c_str())) return; // thread khac (primitive trung) vua ghi
    CacheHeader h;
    h.key = key;
    h.size = blob.size();
    h.hash = hashBytes(blob.data(), blob.size());
    Vector<u8> file;
    file.resize(sizeof(h) + blob.size());
    std::memcpy(file.data(), &h, sizeof(h));
    if (!blob.empty()) std::memcpy(file.data() + sizeof(h), blob.data(), blob.size());
    const bool ok = platform::writeFileAtomic(path.c_str(), file.span());
    std::lock_guard<std::mutex> lock(m_mutex);
    if (ok) ++m_stats.writes;
    else if (!platform::fileExists(path.c_str())) { // rename thua cuoc voi thread khac -> khong phai loi
        ++m_stats.errors;
        TE_LOG_WARN("cooker", "cache: khong ghi duoc '%s' (%llu byte)", path.c_str(), static_cast<unsigned long long>(file.size()));
    }
}

CookCache::Stats CookCache::stats() const {
    std::lock_guard<std::mutex> lock(m_mutex);
    return m_stats;
}

} // namespace te::cook
