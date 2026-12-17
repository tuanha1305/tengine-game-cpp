#pragma once
// StringId: hash 64-bit cua chuoi; so sanh O(1). Dev build giu bang nguoc de debug.
#include <te/core/hash.h>

namespace te {

struct StringId {
    u64 value = 0;

    constexpr StringId() noexcept = default;
    constexpr explicit StringId(u64 v) noexcept : value(v) {}
    // Tao tu literal (constexpr). Khong dang ky bang nguoc.
    static constexpr StringId fromLiteral(const char* s) noexcept { return StringId(fnv1a64(s)); }
    // Tao luc chay va dang ky vao bang nguoc (dev build).
    TE_API static StringId fromString(const char* s);
    TE_API static StringId fromString(const char* s, usize len);

    // Tra ve chuoi goc neu da dang ky, nguoc lai "<unknown:hex>" trong buffer tinh.
    TE_API const char* debugString() const;

    constexpr bool isValid() const noexcept { return value != 0; }
    constexpr bool operator==(const StringId&) const noexcept = default;
};

inline constexpr StringId operator""_sid(const char* s, usize len) noexcept {
    return StringId(fnv1a64(s, len));
}

} // namespace te

#define TE_SID(str) (::te::StringId::fromLiteral(str))
