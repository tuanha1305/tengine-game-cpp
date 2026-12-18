// core: log ring buffer (copyRecentLog), crash report (writeReport/takePendingReport/breadcrumb/backtrace), analytics
// (sink, JSON Lines file sink, formatJson).
#include <te/core/analytics.h>
#include <te/core/crash.h>
#include <te/core/log.h>
#include <te/platform/platform.h>

#include <doctest/doctest.h>

#include <cstdio>
#include <cstring>

using namespace te;

TEST_CASE("core: log ring buffer - giu kLogRecentLines dong gan nhat") {
    const LogLevel savedLevel = getLogLevel(); // tests/main.cpp dat Warn -> Info bi loc truoc khi vao ring
    setLogLevel(LogLevel::Info);
    const u64 before = logLineCount();
    for (u32 i = 0; i < kLogRecentLines + 20; ++i) {
        TE_LOG_INFO("ringtest", "dong so %u", i);
    }
    setLogLevel(savedLevel);
    CHECK(logLineCount() == before + kLogRecentLines + 20);
    static char buf[kLogRecentLines * kLogRecentLineChars + 64];
    const usize n = copyRecentLog(buf, sizeof(buf));
    CHECK(n > 0);
    CHECK(std::strstr(buf, "dong so 19") == nullptr);  // da bi quay vong
    CHECK(std::strstr(buf, "dong so 20") != nullptr);  // dong cu nhat con lai
    CHECK(std::strstr(buf, "[INFO] [ringtest] dong so 147") != nullptr);
    // cat theo cap nho
    char small[64];
    const usize m = copyRecentLog(small, sizeof(small));
    CHECK(m < sizeof(small));
    CHECK(small[m] == '\0');
}

TEST_CASE("core: crash - backtrace, breadcrumb, writeReport roi takePendingReport") {
    char path[512];
    std::snprintf(path, sizeof(path), "%s/te_crash_test.txt", TE_TEST_BINARY_DIR);
    std::remove(path);
    void* frames[16];
    const u32 nf = crash::captureBacktrace(frames, 16, 0);
    CHECK(nf >= 1);
    char line[256];
    CHECK(crash::formatFrame(frames[0], line, sizeof(line)) > 0);
    crash::CrashConfig cfg;
    cfg.reportPath = path;
    cfg.appVersion = "0.1.0-test";
    cfg.buildId = "abc123";
    REQUIRE(crash::install(cfg));
    CHECK(crash::installed());
    crash::breadcrumb("zone %s", "008_SZ");
    crash::breadcrumb("frame %u", 42u);
    TE_LOG_WARN("crashtest", "dong log truoc report");
    const usize written = crash::writeReport("test reason");
    CHECK(written > 0);
    CHECK(platform::fileExists(path));
    Vector<u8> rep;
    REQUIRE(crash::takePendingReport(path, rep));
    rep.pushBack(0);
    const char* txt = reinterpret_cast<const char*>(rep.data());
    CHECK(std::strstr(txt, "TEngine crash report v1") == txt);
    CHECK(std::strstr(txt, "version: 0.1.0-test") != nullptr);
    CHECK(std::strstr(txt, "build: abc123") != nullptr);
    CHECK(std::strstr(txt, "reason: test reason") != nullptr);
    CHECK(std::strstr(txt, "  zone 008_SZ") != nullptr);
    CHECK(std::strstr(txt, "  frame 42") != nullptr);
    CHECK(std::strstr(txt, "backtrace (") != nullptr);
    CHECK(std::strstr(txt, "  #00 ") != nullptr);
    CHECK(std::strstr(txt, "[WARN] [crashtest] dong log truoc report") != nullptr);
    CHECK_FALSE(platform::fileExists(path));      // da xoa
    CHECK_FALSE(crash::takePendingReport(path, rep)); // khong con
    crash::uninstall();
    CHECK_FALSE(crash::installed());
}

namespace {
struct Captured {
    char lastEvent[64] = {};
    u32 calls = 0;
    i64 lastInt = 0;
    static void sink(const char* event, Span<const analytics::Field> fields, void* user) {
        Captured* c = static_cast<Captured*>(user);
        std::snprintf(c->lastEvent, sizeof(c->lastEvent), "%s", event);
        ++c->calls;
        for (usize i = 0; i < fields.size(); ++i) {
            if (fields[i].kind == analytics::Field::Kind::Int) c->lastInt = fields[i].i;
        }
    }
};
} // namespace

TEST_CASE("core: analytics - sink, formatJson, file sink JSON Lines") {
    using namespace analytics;
    Captured c;
    setSink(&Captured::sink, &c);
    setSessionId(77);
    const u64 before = eventCount();
    const Field f[] = {fieldInt("frames", 600), fieldFloat("ms", 27.25), fieldStr("zone", "008_SZ \"a\"")};
    emit("frame_stats", Span<const Field>(f, 3));
    CHECK(eventCount() == before + 1);
    CHECK(c.calls == 1);
    CHECK(std::strcmp(c.lastEvent, "frame_stats") == 0);
    CHECK(c.lastInt == 600);
    char json[512];
    const usize n = formatJson("frame_stats", Span<const Field>(f, 3), 77, 1700000000123ull, json, sizeof(json));
    CHECK(n > 0);
    CHECK(std::strcmp(json, "{\"t\":1700000000123,\"session\":77,\"event\":\"frame_stats\",\"frames\":600,\"ms\":27.25,\"zone\":\"008_SZ \\\"a\\\"\"}") == 0);
    // cat khi cap nho: khong tran, co NUL
    char tiny[24];
    const usize t = formatJson("frame_stats", Span<const Field>(f, 3), 77, 1, tiny, sizeof(tiny));
    CHECK(t == sizeof(tiny) - 1);
    CHECK(tiny[t] == '\0');
    // file sink
    char path[512];
    std::snprintf(path, sizeof(path), "%s/te_analytics_test.jsonl", TE_TEST_BINARY_DIR);
    std::remove(path);
    REQUIRE(setFileSink(path));
    emit("session_start");
    emit("zone_load", Span<const Field>(f, 1));
    setFileSink(nullptr);
    Vector<u8> bytes;
    REQUIRE(platform::readFile(path, bytes));
    bytes.pushBack(0);
    const char* txt = reinterpret_cast<const char*>(bytes.data());
    CHECK(std::strstr(txt, "\"event\":\"session_start\"}\n") != nullptr);
    CHECK(std::strstr(txt, "\"event\":\"zone_load\",\"frames\":600}\n") != nullptr);
    u32 lines = 0;
    for (const char* p = txt; *p; ++p) lines += *p == '\n' ? 1u : 0u;
    CHECK(lines == 2);
    std::remove(path);
    setSink(nullptr, nullptr);
}
