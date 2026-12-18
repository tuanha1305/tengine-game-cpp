#pragma once
#include <te/core/types.h>

namespace te {

// Dong ho don dieu (monotonic), nanosecond.
TE_API u64 nowNs() noexcept;
inline f64 nowSeconds() noexcept { return static_cast<f64>(nowNs()) * 1e-9; }
inline f64 nsToMs(u64 ns) noexcept { return static_cast<f64>(ns) * 1e-6; }
// Thoi gian CPU cua thread hien tai (nanosecond), khong tinh luc bi he dieu hanh gianh CPU; 0 neu nen tang khong ho tro
// (Windows: GetThreadTimes qua tho, QueryThreadCycleTime ra chu ky -> tra 0, nguoi goi dung wall-clock).
TE_API u64 threadCpuNs() noexcept;

struct Stopwatch {
    u64 start = nowNs();
    void reset() noexcept { start = nowNs(); }
    u64 elapsedNs() const noexcept { return nowNs() - start; }
    f64 elapsedMs() const noexcept { return nsToMs(elapsedNs()); }
    f32 elapsedSeconds() const noexcept { return static_cast<f32>(static_cast<f64>(elapsedNs()) * 1e-9); }
};

// Frame timing: dt da clamp + fixed-step accumulator (docs/02 §3).
struct FrameClock {
    f32 fixedStep = 1.0f / 20.0f; // 20 Hz khop tick server
    f32 maxDelta = 0.25f;         // tranh spiral of death sau pause
    f32 delta = 0.0f;
    f32 alpha = 0.0f; // noi suy giua 2 fixed tick
    f64 elapsed = 0.0;
    u64 frameIndex = 0;
    u64 lastNs = 0;
    f32 accumulator = 0.0f;

    void start() noexcept { lastNs = nowNs(); }
    // Goi dau frame; tra ve so fixed step can chay.
    u32 tick() noexcept {
        const u64 now = nowNs();
        f32 dt = lastNs ? static_cast<f32>(static_cast<f64>(now - lastNs) * 1e-9) : 0.0f;
        lastNs = now;
        if (dt > maxDelta) {
            dt = maxDelta;
        }
        delta = dt;
        elapsed += static_cast<f64>(dt);
        ++frameIndex;
        accumulator += dt;
        u32 steps = 0;
        while (accumulator >= fixedStep) {
            accumulator -= fixedStep;
            ++steps;
        }
        alpha = accumulator / fixedStep;
        return steps;
    }
};

} // namespace te
