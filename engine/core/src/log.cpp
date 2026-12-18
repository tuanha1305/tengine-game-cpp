#include <te/core/log.h>

#include <atomic>
#include <cstdarg>
#include <cstdio>
#include <cstring>

#if defined(TE_PLATFORM_ANDROID)
#include <android/log.h>
#endif

namespace te {
namespace {

LogLevel g_level = LogLevel::Trace;
LogSink g_sink = nullptr;
void* g_sinkUser = nullptr;
char g_recent[kLogRecentLines][kLogRecentLineChars];
std::atomic<u64> g_lineCount{0};

void pushRecent(LogLevel level, const char* channel, const char* message) {
    const u64 n = g_lineCount.fetch_add(1, std::memory_order_relaxed);
    char* line = g_recent[n % kLogRecentLines];
    std::snprintf(line, kLogRecentLineChars, "[%s] [%s] %s", logLevelName(level), channel, message);
}

void defaultSink(LogLevel level, const char* channel, const char* message, void*) {
#if defined(TE_PLATFORM_ANDROID)
    int prio = ANDROID_LOG_INFO;
    switch (level) {
    case LogLevel::Trace: prio = ANDROID_LOG_VERBOSE; break;
    case LogLevel::Debug: prio = ANDROID_LOG_DEBUG; break;
    case LogLevel::Info: prio = ANDROID_LOG_INFO; break;
    case LogLevel::Warn: prio = ANDROID_LOG_WARN; break;
    case LogLevel::Error: prio = ANDROID_LOG_ERROR; break;
    case LogLevel::Fatal: prio = ANDROID_LOG_FATAL; break;
    case LogLevel::Off: return;
    }
    __android_log_print(prio, channel, "%s", message);
#else
    std::FILE* out = (level >= LogLevel::Warn) ? stderr : stdout;
    std::fprintf(out, "[%s] [%s] %s\n", logLevelName(level), channel, message);
    if (level >= LogLevel::Warn) {
        std::fflush(out);
    }
#endif
}

} // namespace

const char* logLevelName(LogLevel level) {
    switch (level) {
    case LogLevel::Trace: return "TRACE";
    case LogLevel::Debug: return "DEBUG";
    case LogLevel::Info: return "INFO";
    case LogLevel::Warn: return "WARN";
    case LogLevel::Error: return "ERROR";
    case LogLevel::Fatal: return "FATAL";
    case LogLevel::Off: return "OFF";
    }
    return "?";
}

void setLogLevel(LogLevel level) { g_level = level; }
LogLevel getLogLevel() { return g_level; }

void setLogSink(LogSink sink, void* user) {
    g_sink = sink;
    g_sinkUser = user;
}

void logMessage(LogLevel level, const char* channel, const char* fmt, ...) {
    if (level < g_level || level == LogLevel::Off) {
        return;
    }
    char buf[1024];
    va_list args;
    va_start(args, fmt);
    std::vsnprintf(buf, sizeof(buf), fmt, args);
    va_end(args);
    pushRecent(level, channel, buf);
    if (g_sink) {
        g_sink(level, channel, buf, g_sinkUser);
    } else {
        defaultSink(level, channel, buf, nullptr);
    }
}

u64 logLineCount() noexcept { return g_lineCount.load(std::memory_order_relaxed); }

usize copyRecentLog(char* out, usize cap) noexcept {
    if (!out || cap == 0) return 0;
    const u64 total = g_lineCount.load(std::memory_order_relaxed);
    const u64 first = total > kLogRecentLines ? total - kLogRecentLines : 0;
    usize w = 0;
    for (u64 i = first; i < total; ++i) {
        const char* line = g_recent[i % kLogRecentLines];
        const usize len = std::strlen(line);
        if (w + len + 2 > cap) break;
        std::memcpy(out + w, line, len);
        w += len;
        out[w++] = '\n';
    }
    out[w] = '\0';
    return w;
}

} // namespace te
