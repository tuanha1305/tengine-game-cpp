#pragma once
// Lop platform mong: thong tin thiet bi, thread, thoi gian, file co ban.
// Lifecycle/window/input/AGDK se them o Phase 0 (docs/02 §4.2).
#include <te/core/containers/vector.h>
#include <te/core/types.h>

namespace te::platform {

struct DeviceInfo {
    const char* platformName = "unknown"; // "windows", "android", "ios", ...
    u32 logicalCores = 1;
    u64 totalRamBytes = 0;
    bool isDesktop = false;
};

TE_API DeviceInfo queryDeviceInfo();
TE_API void setCurrentThreadName(const char* name);
TE_API void sleepMs(u32 ms);

// Bo nho kha dung uoc luong cho process (Android: Memory Advice / iOS: os_proc_available_memory). 0 = khong biet.
TE_API u64 queryAvailableMemoryBytes();

// Doc toan bo file vao vector (dong bo; chi dung cho tool/test, runtime dung resource/ async loader).
TE_API bool readFile(const char* path, Vector<u8>& out);
TE_API bool writeFile(const char* path, Span<const u8> data);
TE_API bool fileExists(const char* path);

} // namespace te::platform
