// Dung cho Linux, macOS (desktop) va lam nen cho Android/iOS.
#include <te/platform/platform.h>

#include <pthread.h>
#include <time.h>
#include <unistd.h>

#if defined(__APPLE__)
#include <sys/sysctl.h>
#endif

namespace te::platform {

DeviceInfo queryDeviceInfo() {
    DeviceInfo info;
#if defined(TE_PLATFORM_ANDROID)
    info.platformName = "android";
#elif defined(TE_PLATFORM_IOS)
    info.platformName = "ios";
#elif defined(TE_PLATFORM_MACOS)
    info.platformName = "macos";
    info.isDesktop = true;
#else
    info.platformName = "linux";
    info.isDesktop = true;
#endif
    const long n = sysconf(_SC_NPROCESSORS_ONLN);
    info.logicalCores = n > 0 ? static_cast<u32>(n) : 1u;
#if defined(__APPLE__)
    u64 mem = 0;
    usize len = sizeof(mem);
    int mib[2] = {CTL_HW, HW_MEMSIZE};
    if (sysctl(mib, 2, &mem, &len, nullptr, 0) == 0) {
        info.totalRamBytes = mem;
    }
#else
    const long pages = sysconf(_SC_PHYS_PAGES);
    const long pageSize = sysconf(_SC_PAGE_SIZE);
    if (pages > 0 && pageSize > 0) {
        info.totalRamBytes = static_cast<u64>(pages) * static_cast<u64>(pageSize);
    }
#endif
    return info;
}

void setCurrentThreadName(const char* name) {
    if (!name) {
        return;
    }
#if defined(__APPLE__)
    pthread_setname_np(name);
#else
    char buf[16];
    usize i = 0;
    for (; i < 15 && name[i]; ++i) {
        buf[i] = name[i];
    }
    buf[i] = '\0';
    pthread_setname_np(pthread_self(), buf);
#endif
}

void sleepMs(u32 ms) {
    timespec ts;
    ts.tv_sec = static_cast<time_t>(ms / 1000u);
    ts.tv_nsec = static_cast<long>(ms % 1000u) * 1000000L;
    nanosleep(&ts, nullptr);
}

u64 queryAvailableMemoryBytes() {
#if defined(__APPLE__) || defined(TE_PLATFORM_ANDROID)
    return 0; // TODO: os_proc_available_memory (iOS) / Memory Advice API (Android)
#else
    const long pages = sysconf(_SC_AVPHYS_PAGES);
    const long pageSize = sysconf(_SC_PAGE_SIZE);
    return (pages > 0 && pageSize > 0) ? static_cast<u64>(pages) * static_cast<u64>(pageSize) : 0;
#endif
}

} // namespace te::platform
