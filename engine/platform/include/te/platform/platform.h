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
// Ghi an toan cho file dang duoc doc/map (hot-reload): ghi "<path>.tmp" roi thay the (rename; Win32: xoa + doi ten,
// handle dang mo van doc ban cu). Nguoi doc thay file "doi" tron ven, khong bao gio thay nua chung.
TE_API bool writeFileAtomic(const char* path, Span<const u8> data);
// Doi ten from -> to, ghi de to neu co (to dang mo: Win32 can file mo voi share delete, xem openFileRead).
TE_API bool replaceFile(const char* from, const char* to);
TE_API bool fileExists(const char* path);
// Kich thuoc + thoi diem sua (don vi tuy he, chi de so sanh thay doi). false neu khong co file.
TE_API bool fileInfo(const char* path, u64& sizeOut, u64& mtimeOut);

// Bo nho thuc (resident/working set) cua process. 0 = khong biet.
TE_API u64 queryProcessResidentBytes();

// Trang thai nhiet cua may (Android PowerManager/AThermal API 30+; iOS ProcessInfo.thermalState; desktop = Unknown).
// Governor (renderer/quality.h) ha ty le do phan giai theo muc nay.
enum class ThermalStatus : u8 { Unknown = 0, None, Light, Moderate, Severe, Critical, Emergency, Shutdown };
TE_API ThermalStatus queryThermalStatus();
TE_API const char* thermalStatusName(ThermalStatus s) noexcept;
// Do hat cua offset khi map file (Windows 64 KB, POSIX = trang).
TE_API usize fileMappingGranularity();

// File chi doc, truy cap ngau nhien theo offset (pread) hoac map vao bo nho: nen cho pak.
// readFileAt tu nhieu thread cung luc tren 1 handle la an toan (moi lan doc tu mang offset rieng).
struct FileHandle {
    void* os = nullptr; // Win32 HANDLE / POSIX (fd + 1)
    bool isValid() const noexcept { return os != nullptr; }
};
TE_API bool openFileRead(const char* path, FileHandle& out, u64& sizeOut);
// Boc fd POSIX co san (vd AAsset_openFileDescriptor64); closeFile se close() fd nay. sizeOut = kich thuoc ca file.
TE_API bool fileFromPosixFd(int fd, FileHandle& out, u64& sizeOut);
TE_API void closeFile(FileHandle& f);
// Doc dung size byte tai offset. false neu loi/het file.
TE_API bool readFileAt(FileHandle f, u64 offset, void* dst, usize size);

// Vung file map chi doc [offset, offset + size). offset khong can can hang (lo ben trong).
// Trang chi nap khi cham toi va he dieu hanh co the tha (file-backed, sach) -> khong tinh vao heap.
struct FileMapping {
    const u8* data = nullptr;
    usize size = 0;
    void* osBase = nullptr; // noi bo
    usize osSize = 0;
    void* osMapping = nullptr;
    bool isValid() const noexcept { return data != nullptr; }
};
TE_API bool mapFileRead(FileHandle f, u64 offset, usize size, FileMapping& out);
TE_API void unmapFile(FileMapping& m);
// Goi y OS tha cac trang [p, p + size) cua vung map khoi working set/RSS (du lieu van doc lai duoc, se fault tu
// page cache). Dung sau khi giai nen xong 1 entry de pak map khong tich luy RSS.
TE_API void releaseMappedPages(const void* p, usize size);

} // namespace te::platform
