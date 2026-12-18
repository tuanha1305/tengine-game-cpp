#pragma once
#include "cook_types.h"

#include <mutex>

namespace te::cook {

// Cache cook tang dan (incremental): ket qua cook (blob texture da nen, mesh da toi uu) luu 1 file/key trong thu muc cache
// (mac dinh <output>/.cook_cache). Key = hash noi dung vao + tham so cook (+ kCookCacheVersion: tang khi thuat toan cook
// doi ma dinh dang asset khong doi). Lan cook sau chi mat thoi gian doc file. An toan nhieu thread.
inline constexpr u32 kCookCacheVersion = 1;

class CookCache {
public:
    struct Stats {
        u32 hits = 0, misses = 0, writes = 0, errors = 0;
        u64 hitBytes = 0;
    };
    // Tao thu muc; false = khong dung cache (loi tao thu muc).
    bool open(const std::string& dir);
    bool enabled() const { return m_enabled; }
    const std::string& dir() const { return m_dir; }
    // true = co trong cache, out = blob da luu.
    bool get(u64 key, Vector<u8>& out);
    void put(u64 key, Span<const u8> blob);
    Stats stats() const;

private:
    std::string pathFor(u64 key) const;
    std::string m_dir;
    bool m_enabled = false;
    mutable std::mutex m_mutex;
    Stats m_stats;
};

} // namespace te::cook
