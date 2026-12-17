#pragma once
#include <te/core/types.h>

namespace te {

enum class LogLevel : u8 { Trace = 0, Debug, Info, Warn, Error, Fatal, Off };

TE_API const char* logLevelName(LogLevel level);
TE_API void setLogLevel(LogLevel level);
TE_API LogLevel getLogLevel();

// Sink nhan message da format. Mac dinh: stdout/stderr (desktop), logcat (Android), NSLog (iOS).
using LogSink = void (*)(LogLevel level, const char* channel, const char* message, void* user);
TE_API void setLogSink(LogSink sink, void* user);

TE_API void logMessage(LogLevel level, const char* channel, const char* fmt, ...) TE_PRINTF_LIKE(3, 4);

} // namespace te

#define TE_LOG(level, channel, ...) ::te::logMessage(level, channel, __VA_ARGS__)
#define TE_LOG_TRACE(channel, ...) TE_LOG(::te::LogLevel::Trace, channel, __VA_ARGS__)
#define TE_LOG_DEBUG(channel, ...) TE_LOG(::te::LogLevel::Debug, channel, __VA_ARGS__)
#define TE_LOG_INFO(channel, ...) TE_LOG(::te::LogLevel::Info, channel, __VA_ARGS__)
#define TE_LOG_WARN(channel, ...) TE_LOG(::te::LogLevel::Warn, channel, __VA_ARGS__)
#define TE_LOG_ERROR(channel, ...) TE_LOG(::te::LogLevel::Error, channel, __VA_ARGS__)
#define TE_LOG_FATAL(channel, ...) TE_LOG(::te::LogLevel::Fatal, channel, __VA_ARGS__)
