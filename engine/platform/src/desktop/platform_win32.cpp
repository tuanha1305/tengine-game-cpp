#include <te/platform/platform.h>

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>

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

} // namespace te::platform
