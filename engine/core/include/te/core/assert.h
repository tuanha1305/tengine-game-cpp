#pragma once
#include <te/core/types.h>

namespace te::detail {
// In thong bao + goi assert handler. Khong tu dong break; macro lam viec do.
TE_API void assertFailed(const char* expr, const char* file, int line, const char* fmt, ...)
    TE_PRINTF_LIKE(4, 5);
} // namespace te::detail

namespace te {
// Handler tuy chinh (vd: gui crash report). Tra ve true = tiep tuc chay, false = break.
using AssertHandler = bool (*)(const char* expr, const char* file, int line, const char* message, void* user);
TE_API void setAssertHandler(AssertHandler handler, void* user);
} // namespace te

#if defined(TE_ENABLE_ASSERTS) && TE_ENABLE_ASSERTS
#define TE_ASSERT(expr, ...)                                                                                   \
    do {                                                                                                       \
        if (TE_UNLIKELY(!(expr))) {                                                                            \
            ::te::detail::assertFailed(#expr, __FILE__, __LINE__, "" __VA_ARGS__);                             \
        }                                                                                                      \
    } while (0)
#else
#define TE_ASSERT(expr, ...)                                                                                   \
    do {                                                                                                       \
        (void)sizeof(expr);                                                                                    \
    } while (0)
#endif

// Luon danh gia bieu thuc (co side effect), chi bao loi khi bat assert.
#define TE_VERIFY(expr, ...)                                                                                   \
    do {                                                                                                       \
        if (TE_UNLIKELY(!(expr))) {                                                                            \
            ::te::detail::assertFailed(#expr, __FILE__, __LINE__, "" __VA_ARGS__);                             \
        }                                                                                                      \
    } while (0)

#define TE_UNREACHABLE()                                                                                       \
    do {                                                                                                       \
        ::te::detail::assertFailed("unreachable", __FILE__, __LINE__, "");                                     \
        TE_DEBUGBREAK();                                                                                       \
    } while (0)
