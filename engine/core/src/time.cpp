#include <te/core/time.h>

#include <chrono>
#if !defined(_WIN32)
#include <time.h>
#endif

namespace te {

u64 nowNs() noexcept {
    using namespace std::chrono;
    return static_cast<u64>(duration_cast<nanoseconds>(steady_clock::now().time_since_epoch()).count());
}

u64 threadCpuNs() noexcept {
#if defined(_WIN32)
    return 0;
#else
    timespec ts{};
    if (clock_gettime(CLOCK_THREAD_CPUTIME_ID, &ts) != 0) return 0;
    return static_cast<u64>(ts.tv_sec) * 1000000000ull + static_cast<u64>(ts.tv_nsec);
#endif
}

} // namespace te
