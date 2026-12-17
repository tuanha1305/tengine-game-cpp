#pragma once
// Kieu co ban & macro dung chung toan engine. Khong include gi nang hon <cstdint>.
#include <cstddef>
#include <cstdint>

namespace te {

using u8 = std::uint8_t;
using u16 = std::uint16_t;
using u32 = std::uint32_t;
using u64 = std::uint64_t;
using i8 = std::int8_t;
using i16 = std::int16_t;
using i32 = std::int32_t;
using i64 = std::int64_t;
using f32 = float;
using f64 = double;
using usize = std::size_t;
using isize = std::ptrdiff_t;

inline constexpr usize kCacheLineSize = 64;

template <typename T>
constexpr T alignUp(T value, T alignment) noexcept {
    return static_cast<T>((value + alignment - 1) & ~(alignment - 1));
}
template <typename T>
constexpr bool isAligned(T value, T alignment) noexcept {
    return (value & (alignment - 1)) == 0;
}
constexpr bool isPow2(u64 v) noexcept { return v != 0 && (v & (v - 1)) == 0; }

} // namespace te

// ---------------------------------------------------------------------------
// Compiler / platform macros
// ---------------------------------------------------------------------------
#if defined(_MSC_VER) && !defined(__clang__)
#define TE_COMPILER_MSVC 1
#define TE_FORCEINLINE __forceinline
#define TE_NOINLINE __declspec(noinline)
#define TE_DEBUGBREAK() __debugbreak()
#define TE_PRINTF_LIKE(fmtIndex, firstArg)
#elif defined(__clang__) || defined(__GNUC__)
#define TE_COMPILER_GCC_LIKE 1
#define TE_FORCEINLINE inline __attribute__((always_inline))
#define TE_NOINLINE __attribute__((noinline))
#define TE_DEBUGBREAK() __builtin_trap()
#if defined(__MINGW32__)
// MinGW: kiem tra theo gnu_printf de nhan %zu/%lld (UCRT runtime ho tro).
#define TE_PRINTF_LIKE(fmtIndex, firstArg) __attribute__((format(gnu_printf, fmtIndex, firstArg)))
#else
#define TE_PRINTF_LIKE(fmtIndex, firstArg) __attribute__((format(printf, fmtIndex, firstArg)))
#endif
#else
#error "Compiler khong duoc ho tro"
#endif

#if defined(__GNUC__) || defined(__clang__)
#define TE_LIKELY(x) __builtin_expect(!!(x), 1)
#define TE_UNLIKELY(x) __builtin_expect(!!(x), 0)
#else
#define TE_LIKELY(x) (x)
#define TE_UNLIKELY(x) (x)
#endif

// Static lib hien tai; de san cho shared lib tren desktop tool.
#define TE_API

#define TE_UNUSED(x) (void)(x)
#define TE_ARRAY_COUNT(a) (sizeof(a) / sizeof((a)[0]))
#define TE_STRINGIFY_IMPL(x) #x
#define TE_STRINGIFY(x) TE_STRINGIFY_IMPL(x)
#define TE_CONCAT_IMPL(a, b) a##b
#define TE_CONCAT(a, b) TE_CONCAT_IMPL(a, b)

#define TE_NONCOPYABLE(T)                                                                                      \
    T(const T&) = delete;                                                                                      \
    T& operator=(const T&) = delete
#define TE_NONMOVABLE(T)                                                                                       \
    T(T&&) = delete;                                                                                           \
    T& operator=(T&&) = delete
