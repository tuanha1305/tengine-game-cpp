#include <te/core/assert.h>
#include <te/core/log.h>

#include <cstdarg>
#include <cstdio>

namespace te {
namespace {
AssertHandler g_handler = nullptr;
void* g_handlerUser = nullptr;
} // namespace

void setAssertHandler(AssertHandler handler, void* user) {
    g_handler = handler;
    g_handlerUser = user;
}

namespace detail {
void assertFailed(const char* expr, const char* file, int line, const char* fmt, ...) {
    char msg[512];
    msg[0] = '\0';
    if (fmt && fmt[0]) {
        va_list args;
        va_start(args, fmt);
        std::vsnprintf(msg, sizeof(msg), fmt, args);
        va_end(args);
    }
    logMessage(LogLevel::Fatal, "assert", "%s:%d: assertion failed: %s%s%s", file, line, expr,
               msg[0] ? " - " : "", msg);
    if (g_handler && g_handler(expr, file, line, msg, g_handlerUser)) {
        return;
    }
    TE_DEBUGBREAK();
}
} // namespace detail
} // namespace te
