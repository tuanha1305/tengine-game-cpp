#pragma once
// Handle 32-bit: 20 bit index (1M object) + 12 bit generation (phat hien use-after-free).
#include <te/core/types.h>

namespace te {

template <typename Tag>
struct Handle {
    static constexpr u32 kIndexBits = 20;
    static constexpr u32 kGenBits = 12;
    static constexpr u32 kIndexMask = (1u << kIndexBits) - 1u;
    static constexpr u32 kGenMask = (1u << kGenBits) - 1u;
    static constexpr u32 kMaxIndex = kIndexMask; // index == kIndexMask dung lam invalid
    static constexpr u32 kInvalid = 0xFFFFFFFFu;

    u32 value = kInvalid;

    constexpr Handle() noexcept = default;
    constexpr explicit Handle(u32 raw) noexcept : value(raw) {}
    static constexpr Handle make(u32 index, u32 gen) noexcept {
        return Handle((index & kIndexMask) | ((gen & kGenMask) << kIndexBits));
    }
    static constexpr Handle invalid() noexcept { return Handle(); }

    constexpr u32 index() const noexcept { return value & kIndexMask; }
    constexpr u32 generation() const noexcept { return (value >> kIndexBits) & kGenMask; }
    constexpr bool isValid() const noexcept { return value != kInvalid; }
    constexpr explicit operator bool() const noexcept { return isValid(); }

    constexpr bool operator==(const Handle&) const noexcept = default;
};

} // namespace te
