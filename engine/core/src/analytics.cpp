#include <te/core/analytics.h>

#include <te/core/log.h>

#include <chrono>
#include <cstdarg>
#include <cstdio>
#include <cstring>

namespace te::analytics {
namespace {
Sink g_sink = nullptr;
void* g_user = nullptr;
std::FILE* g_file = nullptr;
u64 g_session = 0;
u64 g_count = 0;

u64 epochMs() {
    using namespace std::chrono;
    return static_cast<u64>(duration_cast<milliseconds>(system_clock::now().time_since_epoch()).count());
}

usize putEscaped(const char* s, char* out, usize cap, usize p) {
    for (; *s && p + 2 < cap; ++s) {
        const char c = *s;
        if (c == '"' || c == '\\') {
            out[p++] = '\\';
            out[p++] = c;
        } else if (c == '\n') {
            out[p++] = '\\';
            out[p++] = 'n';
        } else if (static_cast<unsigned char>(c) < 0x20) {
            out[p++] = ' ';
        } else {
            out[p++] = c;
        }
    }
    return p;
}

usize putf(char* out, usize cap, usize p, const char* fmt, ...) TE_PRINTF_LIKE(4, 5);
usize putf(char* out, usize cap, usize p, const char* fmt, ...) {
    if (p >= cap) return p;
    va_list args;
    va_start(args, fmt);
    const int n = std::vsnprintf(out + p, cap - p, fmt, args);
    va_end(args);
    if (n < 0) return p;
    const usize np = p + static_cast<usize>(n);
    return np >= cap ? cap - 1 : np;
}
} // namespace

void setSink(Sink sink, void* user) noexcept {
    g_sink = sink;
    g_user = user;
}

bool setFileSink(const char* path) {
    if (g_file) {
        std::fclose(g_file);
        g_file = nullptr;
    }
    if (!path || !path[0]) return true;
    g_file = std::fopen(path, "ab");
    if (!g_file) {
        TE_LOG_WARN("analytics", "khong mo duoc '%s'", path);
        return false;
    }
    return true;
}

void setSessionId(u64 id) noexcept { g_session = id; }
u64 sessionId() noexcept { return g_session; }
u64 eventCount() noexcept { return g_count; }

usize formatJson(const char* event, Span<const Field> fields, u64 session, u64 timeMs, char* out, usize cap) noexcept {
    if (!out || cap == 0) return 0;
    usize p = 0;
    p = putf(out, cap, p, "{\"t\":%llu,\"session\":%llu,\"event\":\"", static_cast<unsigned long long>(timeMs),
             static_cast<unsigned long long>(session));
    p = putEscaped(event ? event : "", out, cap, p);
    p = putf(out, cap, p, "\"");
    for (usize i = 0; i < fields.size(); ++i) {
        const Field& f = fields[i];
        p = putf(out, cap, p, ",\"");
        p = putEscaped(f.key ? f.key : "", out, cap, p);
        switch (f.kind) {
        case Field::Kind::Int: p = putf(out, cap, p, "\":%lld", static_cast<long long>(f.i)); break;
        case Field::Kind::Float: p = putf(out, cap, p, "\":%.4g", f.f); break;
        case Field::Kind::Str:
            p = putf(out, cap, p, "\":\"");
            p = putEscaped(f.s ? f.s : "", out, cap, p);
            p = putf(out, cap, p, "\"");
            break;
        }
    }
    p = putf(out, cap, p, "}");
    if (p < cap) out[p] = '\0';
    return p;
}

void emit(const char* event, Span<const Field> fields) {
    ++g_count;
    if (g_sink) g_sink(event, fields, g_user);
    if (g_file) {
        char line[1024];
        const usize n = formatJson(event, fields, g_session, epochMs(), line, sizeof(line));
        std::fwrite(line, 1, n, g_file);
        std::fputc('\n', g_file);
        std::fflush(g_file);
    }
    if (!g_sink && !g_file) {
        TE_LOG_DEBUG("analytics", "%s (%u truong, chua co sink)", event ? event : "?", static_cast<u32>(fields.size()));
    }
}

} // namespace te::analytics
