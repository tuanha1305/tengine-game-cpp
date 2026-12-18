#include <te/core/crash.h>

#include <te/core/log.h>
#include <te/core/time.h>

#include <atomic>
#include <cstdarg>
#include <cstdio>
#include <cstring>
#include <ctime>

#if defined(TE_PLATFORM_WINDOWS)
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <dbghelp.h>
#include <io.h>
#include <fcntl.h>
#include <sys/stat.h>
#else
#include <dlfcn.h>
#include <fcntl.h>
#include <signal.h>
#include <unistd.h>
#if defined(TE_PLATFORM_ANDROID)
#include <unwind.h>
#else
#include <execinfo.h>
#endif
#endif

namespace te::crash {
namespace {

constexpr u32 kCrumbs = 16;
constexpr u32 kCrumbChars = 64;
constexpr u32 kMaxFrames = 48;

char g_path[512] = "te_crash.txt";
char g_version[64] = "";
char g_buildId[64] = "";
bool g_installed = false;
std::atomic<int> g_inHandler{0};
char g_crumbs[kCrumbs][kCrumbChars];
std::atomic<u32> g_crumbCount{0};
u64 g_startMs = 0;
// Buffer report tinh (khong cap phat trong handler)
char g_report[32768];
char g_log[kLogRecentLines * kLogRecentLineChars + 64];

#if defined(TE_PLATFORM_WINDOWS)
LPTOP_LEVEL_EXCEPTION_FILTER g_prevFilter = nullptr;
#else
struct sigaction g_prev[8];
const int kSignals[] = {SIGSEGV, SIGBUS, SIGFPE, SIGILL, SIGABRT, SIGTRAP};
alignas(16) char g_altStack[64 * 1024];
#endif

usize appendf(char* buf, usize cap, usize pos, const char* fmt, ...) TE_PRINTF_LIKE(4, 5);
usize appendf(char* buf, usize cap, usize pos, const char* fmt, ...) {
    if (pos >= cap) return pos;
    va_list args;
    va_start(args, fmt);
    const int n = std::vsnprintf(buf + pos, cap - pos, fmt, args);
    va_end(args);
    if (n < 0) return pos;
    const usize np = pos + static_cast<usize>(n);
    return np >= cap ? cap - 1 : np;
}

u64 nowMs() {
    return static_cast<u64>(std::time(nullptr)) * 1000ull;
}

// Viet toan bo buffer bang syscall (async-signal-safe), ghi de file
bool writeFileRaw(const char* path, const char* data, usize len) {
#if defined(TE_PLATFORM_WINDOWS)
    const int fd = _open(path, _O_WRONLY | _O_CREAT | _O_TRUNC | _O_BINARY, _S_IREAD | _S_IWRITE);
    if (fd < 0) return false;
    usize off = 0;
    while (off < len) {
        const int n = _write(fd, data + off, static_cast<unsigned>(len - off));
        if (n <= 0) break;
        off += static_cast<usize>(n);
    }
    _close(fd);
    return off == len;
#else
    const int fd = ::open(path, O_WRONLY | O_CREAT | O_TRUNC, 0644);
    if (fd < 0) return false;
    usize off = 0;
    while (off < len) {
        const ssize_t n = ::write(fd, data + off, len - off);
        if (n <= 0) break;
        off += static_cast<usize>(n);
    }
    ::close(fd);
    return off == len;
#endif
}

usize buildReport(const char* reason, void* faultAddr, void** frames, u32 frameCount) {
    usize p = 0;
    const u64 up = g_startMs ? nowMs() - g_startMs : 0;
    p = appendf(g_report, sizeof(g_report), p, "TEngine crash report v1\ntime: %llu\nuptime_ms: %llu\nversion: %s\nbuild: %s\n",
                static_cast<unsigned long long>(nowMs()), static_cast<unsigned long long>(up), g_version, g_buildId);
#if defined(TE_PLATFORM_WINDOWS)
    p = appendf(g_report, sizeof(g_report), p, "platform: windows\n");
#elif defined(TE_PLATFORM_ANDROID)
    p = appendf(g_report, sizeof(g_report), p, "platform: android\n");
#elif defined(TE_PLATFORM_IOS)
    p = appendf(g_report, sizeof(g_report), p, "platform: ios\n");
#elif defined(TE_PLATFORM_MACOS)
    p = appendf(g_report, sizeof(g_report), p, "platform: macos\n");
#else
    p = appendf(g_report, sizeof(g_report), p, "platform: linux\n");
#endif
    p = appendf(g_report, sizeof(g_report), p, "reason: %s\nfault_addr: %p\n", reason ? reason : "?", faultAddr);
    const u32 cc = g_crumbCount.load(std::memory_order_relaxed);
    p = appendf(g_report, sizeof(g_report), p, "breadcrumbs (%u):\n", cc < kCrumbs ? cc : kCrumbs);
    const u32 firstCrumb = cc > kCrumbs ? cc - kCrumbs : 0;
    for (u32 i = firstCrumb; i < cc; ++i) {
        p = appendf(g_report, sizeof(g_report), p, "  %s\n", g_crumbs[i % kCrumbs]);
    }
    p = appendf(g_report, sizeof(g_report), p, "backtrace (%u):\n", frameCount);
    for (u32 i = 0; i < frameCount; ++i) {
        char line[320];
        formatFrame(frames[i], line, sizeof(line));
        p = appendf(g_report, sizeof(g_report), p, "  #%02u %s\n", i, line);
    }
    const usize logLen = copyRecentLog(g_log, sizeof(g_log));
    p = appendf(g_report, sizeof(g_report), p, "log (%llu dong, %u gan nhat):\n", static_cast<unsigned long long>(logLineCount()),
                static_cast<u32>(logLineCount() < kLogRecentLines ? logLineCount() : kLogRecentLines));
    if (p + logLen + 1 < sizeof(g_report)) {
        std::memcpy(g_report + p, g_log, logLen);
        p += logLen;
        g_report[p] = '\0';
    }
    return p;
}

usize reportNow(const char* reason, void* faultAddr, u32 skipFrames) {
    void* frames[kMaxFrames];
    const u32 n = captureBacktrace(frames, kMaxFrames, skipFrames);
    const usize len = buildReport(reason, faultAddr, frames, n);
    return writeFileRaw(g_path, g_report, len) ? len : 0;
}

#if defined(TE_PLATFORM_WINDOWS)
const char* exceptionName(DWORD code) {
    switch (code) {
    case EXCEPTION_ACCESS_VIOLATION: return "ACCESS_VIOLATION";
    case EXCEPTION_STACK_OVERFLOW: return "STACK_OVERFLOW";
    case EXCEPTION_ILLEGAL_INSTRUCTION: return "ILLEGAL_INSTRUCTION";
    case EXCEPTION_INT_DIVIDE_BY_ZERO: return "INT_DIVIDE_BY_ZERO";
    case EXCEPTION_FLT_DIVIDE_BY_ZERO: return "FLT_DIVIDE_BY_ZERO";
    case EXCEPTION_BREAKPOINT: return "BREAKPOINT";
    case EXCEPTION_ARRAY_BOUNDS_EXCEEDED: return "ARRAY_BOUNDS";
    case EXCEPTION_PRIV_INSTRUCTION: return "PRIV_INSTRUCTION";
    case EXCEPTION_IN_PAGE_ERROR: return "IN_PAGE_ERROR";
    default: return "EXCEPTION";
    }
}

LONG WINAPI onException(EXCEPTION_POINTERS* ep) {
    if (g_inHandler.exchange(1) != 0) return EXCEPTION_CONTINUE_SEARCH;
    char reason[128];
    const DWORD code = ep && ep->ExceptionRecord ? ep->ExceptionRecord->ExceptionCode : 0;
    void* addr = ep && ep->ExceptionRecord ? ep->ExceptionRecord->ExceptionAddress : nullptr;
    std::snprintf(reason, sizeof(reason), "%s (0x%08lx)", exceptionName(code), static_cast<unsigned long>(code));
    reportNow(reason, addr, 0);
    g_inHandler.store(0);
    return g_prevFilter ? g_prevFilter(ep) : EXCEPTION_CONTINUE_SEARCH;
}
#else
const char* signalName(int sig) {
    switch (sig) {
    case SIGSEGV: return "SIGSEGV";
    case SIGBUS: return "SIGBUS";
    case SIGFPE: return "SIGFPE";
    case SIGILL: return "SIGILL";
    case SIGABRT: return "SIGABRT";
    case SIGTRAP: return "SIGTRAP";
    default: return "SIGNAL";
    }
}

void onSignal(int sig, siginfo_t* info, void*) {
    if (g_inHandler.exchange(1) == 0) {
        char reason[128];
        std::snprintf(reason, sizeof(reason), "%s (code %d)", signalName(sig), info ? info->si_code : 0);
        reportNow(reason, info ? info->si_addr : nullptr, 2);
    }
    // tra handler cu / mac dinh roi phat lai de OS lam tombstone/core dump
    for (usize i = 0; i < sizeof(kSignals) / sizeof(kSignals[0]); ++i) {
        if (kSignals[i] == sig) {
            sigaction(sig, &g_prev[i], nullptr);
            break;
        }
    }
    raise(sig);
}

#if defined(TE_PLATFORM_ANDROID)
struct UnwindState {
    void** frames;
    u32 max, count, skip;
};
_Unwind_Reason_Code unwindCb(_Unwind_Context* ctx, void* arg) {
    UnwindState* st = static_cast<UnwindState*>(arg);
    const uintptr_t pc = _Unwind_GetIP(ctx);
    if (pc) {
        if (st->skip > 0) {
            --st->skip;
        } else if (st->count < st->max) {
            st->frames[st->count++] = reinterpret_cast<void*>(pc);
        } else {
            return _URC_END_OF_STACK;
        }
    }
    return _URC_NO_REASON;
}
#endif
#endif

} // namespace

bool install(const CrashConfig& cfg) {
    std::snprintf(g_path, sizeof(g_path), "%s", cfg.reportPath ? cfg.reportPath : "te_crash.txt");
    std::snprintf(g_version, sizeof(g_version), "%s", cfg.appVersion ? cfg.appVersion : "");
    std::snprintf(g_buildId, sizeof(g_buildId), "%s", cfg.buildId ? cfg.buildId : "");
    if (g_startMs == 0) g_startMs = nowMs();
    if (g_installed) return true;
#if defined(TE_PLATFORM_WINDOWS)
    g_prevFilter = SetUnhandledExceptionFilter(&onException);
#else
    stack_t ss;
    ss.ss_sp = g_altStack;
    ss.ss_size = sizeof(g_altStack);
    ss.ss_flags = 0;
    if (sigaltstack(&ss, nullptr) != 0) {
        TE_LOG_WARN("crash", "sigaltstack loi");
        return false;
    }
    for (usize i = 0; i < sizeof(kSignals) / sizeof(kSignals[0]); ++i) {
        struct sigaction sa;
        std::memset(&sa, 0, sizeof(sa));
        sa.sa_sigaction = &onSignal;
        sigemptyset(&sa.sa_mask);
        sa.sa_flags = SA_SIGINFO | SA_ONSTACK;
        sigaction(kSignals[i], &sa, &g_prev[i]);
    }
#endif
    g_installed = true;
    TE_LOG_DEBUG("crash", "handler cai, report -> %s", g_path);
    return true;
}

void uninstall() {
    if (!g_installed) return;
#if defined(TE_PLATFORM_WINDOWS)
    SetUnhandledExceptionFilter(g_prevFilter);
    g_prevFilter = nullptr;
#else
    for (usize i = 0; i < sizeof(kSignals) / sizeof(kSignals[0]); ++i) {
        sigaction(kSignals[i], &g_prev[i], nullptr);
    }
#endif
    g_installed = false;
}

bool installed() noexcept { return g_installed; }

void breadcrumb(const char* fmt, ...) {
    const u32 n = g_crumbCount.fetch_add(1, std::memory_order_relaxed);
    char* dst = g_crumbs[n % kCrumbs];
    va_list args;
    va_start(args, fmt);
    std::vsnprintf(dst, kCrumbChars, fmt, args);
    va_end(args);
}

usize writeReport(const char* reason) {
    if (g_startMs == 0) g_startMs = nowMs();
    return reportNow(reason, nullptr, 1);
}

bool takePendingReport(const char* path, Vector<u8>& out) {
    const char* p = path ? path : g_path;
    std::FILE* f = std::fopen(p, "rb");
    if (!f) return false;
    std::fseek(f, 0, SEEK_END);
    const long sz = std::ftell(f);
    std::fseek(f, 0, SEEK_SET);
    out.resize(sz > 0 ? static_cast<usize>(sz) : 0);
    if (sz > 0 && std::fread(out.data(), 1, static_cast<usize>(sz), f) != static_cast<usize>(sz)) {
        out.clear();
    }
    std::fclose(f);
    std::remove(p);
    return !out.empty();
}

u32 captureBacktrace(void** frames, u32 maxFrames, u32 skip) noexcept {
    if (!frames || maxFrames == 0) return 0;
#if defined(TE_PLATFORM_WINDOWS)
    const USHORT n = CaptureStackBackTrace(static_cast<DWORD>(skip + 1), static_cast<DWORD>(maxFrames), frames, nullptr);
    return static_cast<u32>(n);
#elif defined(TE_PLATFORM_ANDROID)
    UnwindState st{frames, maxFrames, 0, skip + 1};
    _Unwind_Backtrace(&unwindCb, &st);
    return st.count;
#else
    void* tmp[kMaxFrames + 8];
    const u32 cap = maxFrames + skip + 1 < kMaxFrames + 8 ? maxFrames + skip + 1 : kMaxFrames + 8;
    const int n = backtrace(tmp, static_cast<int>(cap));
    u32 out = 0;
    for (u32 i = skip + 1; i < static_cast<u32>(n > 0 ? n : 0) && out < maxFrames; ++i) frames[out++] = tmp[i];
    return out;
#endif
}

usize formatFrame(void* addr, char* out, usize cap) noexcept {
    if (!out || cap == 0) return 0;
#if defined(TE_PLATFORM_WINDOWS)
    HMODULE mod = nullptr;
    char name[MAX_PATH] = "?";
    if (GetModuleHandleExA(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                           static_cast<LPCSTR>(addr), &mod) && mod) {
        GetModuleFileNameA(mod, name, sizeof(name));
    }
    const char* base = std::strrchr(name, '\\');
    base = base ? base + 1 : name;
    const auto off = reinterpret_cast<uintptr_t>(addr) - reinterpret_cast<uintptr_t>(mod);
    const int n = std::snprintf(out, cap, "%s+0x%llx (%p)", base, static_cast<unsigned long long>(off), addr);
    return n > 0 ? static_cast<usize>(n) : 0;
#else
    Dl_info info;
    if (dladdr(addr, &info) && info.dli_fname) {
        const char* base = std::strrchr(info.dli_fname, '/');
        base = base ? base + 1 : info.dli_fname;
        const auto off = reinterpret_cast<uintptr_t>(addr) - reinterpret_cast<uintptr_t>(info.dli_fbase);
        const int n = info.dli_sname
                          ? std::snprintf(out, cap, "%s+0x%llx [%s+0x%llx]", base, static_cast<unsigned long long>(off), info.dli_sname,
                                          static_cast<unsigned long long>(reinterpret_cast<uintptr_t>(addr) - reinterpret_cast<uintptr_t>(info.dli_saddr)))
                          : std::snprintf(out, cap, "%s+0x%llx", base, static_cast<unsigned long long>(off));
        return n > 0 ? static_cast<usize>(n) : 0;
    }
    const int n = std::snprintf(out, cap, "%p", addr);
    return n > 0 ? static_cast<usize>(n) : 0;
#endif
}

} // namespace te::crash
