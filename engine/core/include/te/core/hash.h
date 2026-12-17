#pragma once
#include <te/core/types.h>

namespace te {

// FNV-1a 64-bit: constexpr, du tot cho StringId/asset id. Se them xxHash cho du lieu lon.
inline constexpr u64 kFnvOffset64 = 14695981039346656037ull;
inline constexpr u64 kFnvPrime64 = 1099511628211ull;

constexpr u64 fnv1a64(const char* data, usize len, u64 seed = kFnvOffset64) noexcept {
    u64 h = seed;
    for (usize i = 0; i < len; ++i) {
        h ^= static_cast<u8>(data[i]);
        h *= kFnvPrime64;
    }
    return h;
}
constexpr usize cstrLen(const char* s) noexcept {
    usize n = 0;
    while (s[n] != '\0') {
        ++n;
    }
    return n;
}
constexpr u64 fnv1a64(const char* cstr) noexcept { return fnv1a64(cstr, cstrLen(cstr)); }

inline u64 hashBytes(const void* data, usize len, u64 seed = kFnvOffset64) noexcept {
    return fnv1a64(static_cast<const char*>(data), len, seed);
}

// Tron hash (boost::hash_combine bien the 64-bit).
constexpr u64 hashCombine(u64 seed, u64 v) noexcept {
    return seed ^ (v + 0x9e3779b97f4a7c15ull + (seed << 6) + (seed >> 2));
}

// Hash so nguyen (splitmix64 finalizer) cho hash map.
constexpr u64 hashU64(u64 x) noexcept {
    x += 0x9e3779b97f4a7c15ull;
    x = (x ^ (x >> 30)) * 0xbf58476d1ce4e5b9ull;
    x = (x ^ (x >> 27)) * 0x94d049bb133111ebull;
    return x ^ (x >> 31);
}

} // namespace te
