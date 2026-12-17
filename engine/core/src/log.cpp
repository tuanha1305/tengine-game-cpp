#include <te/core/log.h>

#include <cstdarg>
#include <cstdio>

#if defined(TE_PLATFORM_ANDROID)
#include <android/log.h>
#endif

namespace te {
namespace {

LogLevel g_level = LogLevel::Trace;
LogSink g_sink = nullptr;
void* g_sinkUser = nullptr;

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
    if (g_sink) {
        g_sink(level, channel, buf, g_sinkUser);
    } else {
        defaultSink(level, channel, buf, nullptr);
    }
}

} // namespace te
