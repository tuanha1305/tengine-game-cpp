#pragma once
// Crash report toi gian (docs/02 §4.1 log/assert, roadmap Phase 3): bat loi khong phuc hoi (Windows SEH unhandled
// exception; POSIX SIGSEGV/SIGBUS/SIGFPE/SIGILL/SIGABRT/SIGTRAP tren sigaltstack) -> ghi 1 file text: ly do, dia chi,
// backtrace (module+offset, symbolize offline bang addr2line/ndk-stack/WinDbg), breadcrumb, 128 dong log gan nhat, thong
// tin may; roi tra handler mac dinh de OS xu ly (minidump/tombstone van co). Lan chay sau app doc file bang
// takePendingReport() va gui qua analytics (analytics.h) hoac dich vu ngoai (Crashlytics/Sentry) — engine khong tu upload.
// Khong cap phat trong handler; buffer tinh.
#include <te/core/containers/vector.h>
#include <te/core/types.h>

namespace te::crash {

struct CrashConfig {
    const char* reportPath = "te_crash.txt"; // file ghi report (ghi de). Android: <internalDataPath>/te_crash.txt
    const char* appVersion = "";             // ghi vao header
    const char* buildId = "";                // commit/CI id
};

// Cai handler (1 lan; goi lai = doi cau hinh). false = khong cai duoc (sigaltstack loi).
TE_API bool install(const CrashConfig& cfg);
TE_API void uninstall();
TE_API bool installed() noexcept;

// Breadcrumb: dong ngan (<= 63 ky tu) ghi kem report, vong 16 muc (vd "zone 008_SZ", "frame 1200").
TE_API void breadcrumb(const char* fmt, ...) TE_PRINTF_LIKE(1, 2);

// Ghi report ngay (khong crash): assert release, loi khong phuc hoi, test. Tra ve so byte da ghi (0 = loi/chua install).
TE_API usize writeReport(const char* reason);

// Report cua lan chay truoc tai path (hoac path da install neu nullptr): doc vao out roi xoa file. false = khong co.
TE_API bool takePendingReport(const char* path, Vector<u8>& out);

// Backtrace cua thread hien tai: dia chi tra ve, bo skip khung dau. Tra ve so khung.
TE_API u32 captureBacktrace(void** frames, u32 maxFrames, u32 skip = 0) noexcept;
// Dinh dang 1 khung: "<module>+0x<offset> [<symbol>]" (symbol neu co). Tra ve so ky tu.
TE_API usize formatFrame(void* addr, char* out, usize cap) noexcept;

} // namespace te::crash
