#include <te/platform/platform.h>

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>

#include <io.h>
#include <psapi.h>

namespace te::platform {

DeviceInfo queryDeviceInfo() {
    DeviceInfo info;
    info.platformName = "windows";
    info.isDesktop = true;
    SYSTEM_INFO si;
    GetSystemInfo(&si);
    info.logicalCores = si.dwNumberOfProcessors;
    MEMORYSTATUSEX ms;
    ms.dwLength = sizeof(ms);
    if (GlobalMemoryStatusEx(&ms)) {
        info.totalRamBytes = ms.ullTotalPhys;
    }
    return info;
}

void setCurrentThreadName(const char* name) {
    // SetThreadDescription co tu Windows 10 1607; load dong de khong phu thuoc SDK.
    using Fn = HRESULT(WINAPI*)(HANDLE, PCWSTR);
    static Fn fn = reinterpret_cast<Fn>(
        reinterpret_cast<void*>(GetProcAddress(GetModuleHandleW(L"kernel32.dll"), "SetThreadDescription")));
    if (!fn || !name) {
        return;
    }
    wchar_t wbuf[64];
    const int n = MultiByteToWideChar(CP_UTF8, 0, name, -1, wbuf, 64);
    if (n > 0) {
        fn(GetCurrentThread(), wbuf);
    }
}

void sleepMs(u32 ms) { Sleep(ms); }

u64 queryAvailableMemoryBytes() {
    MEMORYSTATUSEX ms;
    ms.dwLength = sizeof(ms);
    return GlobalMemoryStatusEx(&ms) ? ms.ullAvailPhys : 0;
}

u64 queryProcessResidentBytes() {
    PROCESS_MEMORY_COUNTERS pmc;
    pmc.cb = sizeof(pmc);
    return K32GetProcessMemoryInfo(GetCurrentProcess(), &pmc, sizeof(pmc)) ? pmc.WorkingSetSize : 0;
}

usize fileMappingGranularity() {
    SYSTEM_INFO si;
    GetSystemInfo(&si);
    return si.dwAllocationGranularity ? si.dwAllocationGranularity : 65536u;
}

namespace {
bool fileSizeOf(HANDLE h, u64& sizeOut) {
    LARGE_INTEGER li;
    if (!GetFileSizeEx(h, &li)) {
        return false;
    }
    sizeOut = static_cast<u64>(li.QuadPart);
    return true;
}
} // namespace

bool openFileRead(const char* path, FileHandle& out, u64& sizeOut) {
    out = FileHandle{};
    wchar_t wpath[1024];
    if (!path || MultiByteToWideChar(CP_UTF8, 0, path, -1, wpath, 1024) <= 0) {
        return false;
    }
    HANDLE h = CreateFileW(wpath, GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING,
                           FILE_ATTRIBUTE_NORMAL | FILE_FLAG_RANDOM_ACCESS, nullptr);
    if (h == INVALID_HANDLE_VALUE) {
        return false;
    }
    if (!fileSizeOf(h, sizeOut)) {
        CloseHandle(h);
        return false;
    }
    out.os = h;
    return true;
}

bool fileFromPosixFd(int fd, FileHandle& out, u64& sizeOut) {
    out = FileHandle{};
    if (fd < 0) {
        return false;
    }
    const intptr_t raw = _get_osfhandle(fd);
    if (raw == -1) {
        return false;
    }
    HANDLE dup = nullptr;
    if (!DuplicateHandle(GetCurrentProcess(), reinterpret_cast<HANDLE>(raw), GetCurrentProcess(), &dup, 0, FALSE,
                         DUPLICATE_SAME_ACCESS)) {
        return false;
    }
    _close(fd); // ta so huu fd
    if (!fileSizeOf(dup, sizeOut)) {
        CloseHandle(dup);
        return false;
    }
    out.os = dup;
    return true;
}

void closeFile(FileHandle& f) {
    if (f.os) {
        CloseHandle(static_cast<HANDLE>(f.os));
        f.os = nullptr;
    }
}

bool readFileAt(FileHandle f, u64 offset, void* dst, usize size) {
    if (!f.os) {
        return false;
    }
    u8* p = static_cast<u8*>(dst);
    while (size > 0) {
        OVERLAPPED ov{};
        ov.Offset = static_cast<DWORD>(offset & 0xFFFFFFFFu);
        ov.OffsetHigh = static_cast<DWORD>(offset >> 32);
        const DWORD want = size > 0x40000000u ? 0x40000000u : static_cast<DWORD>(size);
        DWORD got = 0;
        if (!ReadFile(static_cast<HANDLE>(f.os), p, want, &got, &ov) || got == 0) {
            return false;
        }
        p += got;
        offset += got;
        size -= got;
    }
    return true;
}

bool mapFileRead(FileHandle f, u64 offset, usize size, FileMapping& out) {
    out = FileMapping{};
    if (!f.os || size == 0) {
        return false;
    }
    HANDLE m = CreateFileMappingW(static_cast<HANDLE>(f.os), nullptr, PAGE_READONLY, 0, 0, nullptr);
    if (!m) {
        return false;
    }
    const u64 gran = fileMappingGranularity();
    const u64 base = offset & ~(gran - 1);
    const usize delta = static_cast<usize>(offset - base);
    const usize mapSize = size + delta;
    void* view = MapViewOfFile(m, FILE_MAP_READ, static_cast<DWORD>(base >> 32), static_cast<DWORD>(base & 0xFFFFFFFFu),
                               mapSize);
    if (!view) {
        CloseHandle(m);
        return false;
    }
    out.osBase = view;
    out.osSize = mapSize;
    out.osMapping = m;
    out.data = static_cast<const u8*>(view) + delta;
    out.size = size;
    return true;
}

void releaseMappedPages(const void* p, usize size) {
    if (!p || !size) {
        return;
    }
    // VirtualUnlock tren vung chua lock: tra loi ERROR_NOT_LOCKED nhung van bo trang khoi working set (tai lieu MS).
    const usize gran = 4096;
    const uintptr_t start = reinterpret_cast<uintptr_t>(p) & ~(gran - 1);
    const uintptr_t end = (reinterpret_cast<uintptr_t>(p) + size + gran - 1) & ~(gran - 1);
    VirtualUnlock(reinterpret_cast<void*>(start), end - start);
}

void unmapFile(FileMapping& m) {
    if (m.osBase) {
        UnmapViewOfFile(m.osBase);
    }
    if (m.osMapping) {
        CloseHandle(static_cast<HANDLE>(m.osMapping));
    }
    m = FileMapping{};
}

} // namespace te::platform
