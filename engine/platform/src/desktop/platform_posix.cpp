// Dung cho Linux, macOS (desktop) va lam nen cho Android/iOS.
#include <te/platform/platform.h>

#include <errno.h>
#include <fcntl.h>
#include <pthread.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

#include <cstdio>
#if defined(TE_PLATFORM_ANDROID)
#include <dlfcn.h>
#endif

#if defined(__APPLE__)
#include <mach/mach.h>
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

ThermalStatus queryThermalStatus() {
#if defined(TE_PLATFORM_ANDROID)
    // AThermal (NDK API 30+): minSdk 26 -> tim dong qua dlopen de khong phu thuoc link; may cu tra ve Unknown.
    using AcquireFn = void* (*)();
    using StatusFn = int (*)(void*);
    static void* mgr = nullptr;
    static StatusFn getStatus = nullptr;
    static bool tried = false;
    if (!tried) {
        tried = true;
        if (void* lib = dlopen("libandroid.so", RTLD_NOW | RTLD_NOLOAD)) {
            const AcquireFn acquire = reinterpret_cast<AcquireFn>(dlsym(lib, "AThermal_acquireManager"));
            getStatus = reinterpret_cast<StatusFn>(dlsym(lib, "AThermal_getCurrentThermalStatus"));
            if (acquire && getStatus) mgr = acquire();
        }
    }
    if (!mgr || !getStatus) return ThermalStatus::Unknown;
    const int st = getStatus(mgr); // ATHERMAL_STATUS_NONE 0 .. SHUTDOWN 6; -1 = loi
    return st < 0 || st > 6 ? ThermalStatus::Unknown : static_cast<ThermalStatus>(static_cast<int>(ThermalStatus::None) + st);
#else
    return ThermalStatus::Unknown;
#endif
}

u64 queryProcessResidentBytes() {
#if defined(__APPLE__)
    mach_task_basic_info info;
    mach_msg_type_number_t count = MACH_TASK_BASIC_INFO_COUNT;
    if (task_info(mach_task_self(), MACH_TASK_BASIC_INFO, reinterpret_cast<task_info_t>(&info), &count) !=
        KERN_SUCCESS) {
        return 0;
    }
    return info.resident_size;
#else
    std::FILE* f = std::fopen("/proc/self/statm", "r");
    if (!f) {
        return 0;
    }
    unsigned long total = 0, resident = 0;
    const int n = std::fscanf(f, "%lu %lu", &total, &resident);
    std::fclose(f);
    const long pageSize = sysconf(_SC_PAGE_SIZE);
    return (n == 2 && pageSize > 0) ? static_cast<u64>(resident) * static_cast<u64>(pageSize) : 0;
#endif
}

usize fileMappingGranularity() {
    const long p = sysconf(_SC_PAGE_SIZE);
    return p > 0 ? static_cast<usize>(p) : 4096u;
}

namespace {
bool fdSize(int fd, u64& sizeOut) {
    struct stat st;
    if (fstat(fd, &st) != 0) {
        return false;
    }
    sizeOut = static_cast<u64>(st.st_size);
    return true;
}
} // namespace

bool replaceFile(const char* from, const char* to) {
    return from && to && std::rename(from, to) == 0; // std:: (libc++ macOS khong co ::rename qua <cstdio>)
}

bool fileInfo(const char* path, u64& sizeOut, u64& mtimeOut) {
    struct stat st;
    if (!path || ::stat(path, &st) != 0) {
        return false;
    }
    sizeOut = static_cast<u64>(st.st_size);
#if defined(__APPLE__)
    mtimeOut = static_cast<u64>(st.st_mtimespec.tv_sec) * 1000000000ull + static_cast<u64>(st.st_mtimespec.tv_nsec);
#else
    mtimeOut = static_cast<u64>(st.st_mtim.tv_sec) * 1000000000ull + static_cast<u64>(st.st_mtim.tv_nsec);
#endif
    return true;
}

bool openFileRead(const char* path, FileHandle& out, u64& sizeOut) {
    out = FileHandle{};
    if (!path) {
        return false;
    }
    const int fd = ::open(path, O_RDONLY | O_CLOEXEC);
    if (fd < 0) {
        return false;
    }
    if (!fdSize(fd, sizeOut)) {
        ::close(fd);
        return false;
    }
    out.os = reinterpret_cast<void*>(static_cast<intptr_t>(fd) + 1);
    return true;
}

bool fileFromPosixFd(int fd, FileHandle& out, u64& sizeOut) {
    out = FileHandle{};
    if (fd < 0 || !fdSize(fd, sizeOut)) {
        return false;
    }
    out.os = reinterpret_cast<void*>(static_cast<intptr_t>(fd) + 1);
    return true;
}

void closeFile(FileHandle& f) {
    if (f.os) {
        ::close(static_cast<int>(reinterpret_cast<intptr_t>(f.os) - 1));
        f.os = nullptr;
    }
}

bool readFileAt(FileHandle f, u64 offset, void* dst, usize size) {
    if (!f.os) {
        return false;
    }
    const int fd = static_cast<int>(reinterpret_cast<intptr_t>(f.os) - 1);
    u8* p = static_cast<u8*>(dst);
    while (size > 0) {
        const ssize_t got = ::pread(fd, p, size, static_cast<off_t>(offset));
        if (got < 0) {
            if (errno == EINTR) {
                continue;
            }
            return false;
        }
        if (got == 0) {
            return false;
        }
        p += got;
        offset += static_cast<u64>(got);
        size -= static_cast<usize>(got);
    }
    return true;
}

bool mapFileRead(FileHandle f, u64 offset, usize size, FileMapping& out) {
    out = FileMapping{};
    if (!f.os || size == 0) {
        return false;
    }
    const int fd = static_cast<int>(reinterpret_cast<intptr_t>(f.os) - 1);
    const u64 gran = fileMappingGranularity();
    const u64 base = offset & ~(gran - 1);
    const usize delta = static_cast<usize>(offset - base);
    const usize mapSize = size + delta;
    void* view = ::mmap(nullptr, mapSize, PROT_READ, MAP_PRIVATE, fd, static_cast<off_t>(base));
    if (view == MAP_FAILED) {
        return false;
    }
#if defined(MADV_RANDOM)
    ::madvise(view, mapSize, MADV_RANDOM); // giai nen theo entry, khong doc tuan tu
#endif
    out.osBase = view;
    out.osSize = mapSize;
    out.data = static_cast<const u8*>(view) + delta;
    out.size = size;
    return true;
}

void releaseMappedPages(const void* p, usize size) {
    if (!p || !size) {
        return;
    }
    const usize gran = fileMappingGranularity();
    const uintptr_t start = reinterpret_cast<uintptr_t>(p) & ~(gran - 1);
    const uintptr_t end = (reinterpret_cast<uintptr_t>(p) + size + gran - 1) & ~(gran - 1);
    ::madvise(reinterpret_cast<void*>(start), end - start, MADV_DONTNEED);
}

void unmapFile(FileMapping& m) {
    if (m.osBase) {
        ::munmap(m.osBase, m.osSize);
    }
    m = FileMapping{};
}

} // namespace te::platform
