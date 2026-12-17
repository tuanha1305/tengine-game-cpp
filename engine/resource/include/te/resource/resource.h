#pragma once
// Module resource: AssetRegistry, VFS/pak, loader, source class (docs/02 §4.5).
// Phase 1: mount nhieu pak, tra cuu AssetId, nap blob dong bo (loadBlob) hoac async theo job
// (requestLoad -> worker giai nen zstd -> takeBlob tren main thread). Pak mo mmap (mac dinh) hoac stream pread:
// RAM chi giu table; byte nen chi cham tren worker luc giai nen. Refcount/budget/LRU nam o cache GPU cua renderer.
#include <te/core/containers/hash_map.h>
#include <te/core/containers/vector.h>
#include <te/core/jobs/job_system.h>
#include <te/core/types.h>
#include <te/resource/asset_format.h>
#include <te/resource/manifest.h>
#include <te/resource/pak.h>

#include <atomic>

namespace te::resource {

struct ResourceConfig {
    // Cho phep mount pak Reference (docs/06 §0). Mac dinh: chi build debug/dev. Build Release: luon false.
    bool allowReferenceAssets = true;
    // Job system cho requestLoad (giai nen tren worker). nullptr -> requestLoad hoan tat ngay tren thread goi.
    JobSystem* jobs = nullptr;
    // So yeu cau async dang song toi da (slot co dinh, khong cap phat khi chay). Vuot -> LoadRequestResult::Busy.
    u32 maxAsyncLoads = 256;
    // Cach mo pak tu file (mountPak/mountPakFromFile): Auto = mmap, fallback stream.
    PakOpenMode pakMode = PakOpenMode::Auto;
    // Hot-reload (dev, chi build TE_ENABLE_HOTRELOAD): update() poll file pak mo tu duong dan (va manifest) moi
    // hotReloadIntervalSec; file doi (size/mtime on dinh qua 2 lan poll, khong con job doc) -> mo lai, so hash tung
    // entry, asset doi/them/bo ghi vao nhat ky doi (changesSince) de renderer nap lai.
    bool hotReload = false;
    f32 hotReloadIntervalSec = 0.5f;
};

struct ResourceStats {
    u64 updates = 0;
    u32 paksMounted = 0;
    u32 assetsRegistered = 0;
    u64 bytesLoaded = 0; // raw (sau giai nen), ca dong bo lan async
    u32 loads = 0;       // loadBlob dong bo
    u32 asyncRequests = 0;
    u32 asyncInFlight = 0; // slot dang chiem (dang giai nen hoac cho takeBlob)
    u32 asyncFailed = 0;
    u64 pakResidentBytes = 0; // pak copy trong RAM (Memory)
    u64 pakMappedBytes = 0;   // pak map (ao; trang thuc do OS quyet)
    u64 bytesCompressed = 0;  // byte nen da doc/giai (ca dong bo lan async)
    u32 pakMounts = 0, pakUnmounts = 0;
    u32 hotReloads = 0;      // lan pak duoc mo lai
    u32 hotReloadAssets = 0; // asset doi/them/bo cong don
};

// Yeu cau nap async. Handle 0 = khong hop le.
struct LoadHandle {
    u32 value = 0;
    bool isValid() const noexcept { return value != 0; }
    bool operator==(const LoadHandle&) const noexcept = default;
};
enum class LoadState : u8 { Invalid = 0, Loading, Done, Failed };
enum class LoadRequestResult : u8 { Ok = 0, NotFound, WrongType, Busy };

struct AssetInfo {
    AssetId id = kInvalidAssetId;
    AssetType type = AssetType::Unknown;
    u32 rawSize = 0;
    u32 pak = 0;           // index pak dang mount
    const char* path = ""; // debug (song cung pak)
};

class ResourceSystem {
public:
    ResourceSystem() = default;
    ~ResourceSystem();
    TE_NONCOPYABLE(ResourceSystem);

    TE_API bool init(const ResourceConfig& cfg);
    TE_API void shutdown();
    TE_API void update(f32 dt);
    bool isInitialized() const noexcept { return m_initialized; }
    const ResourceStats& stats() const noexcept { return m_stats; }
    static const char* moduleName() noexcept { return "resource"; }

    // Mount pak tu file; asset trung id voi pak truoc -> pak sau thang (cache/patch > apk). Tra ve index pak
    // (slot; giu nguyen khi unmount pak khac, slot trong duoc dung lai).
    TE_API i32 mountPak(const char* path);
    // Pak trong file da mo (vd APK assets: AAsset_openFileDescriptor64 -> fileFromPosixFd). ResourceSystem so huu file.
    TE_API i32 mountPakFromFile(platform::FileHandle file, u64 offset, u64 size, const char* debugName);
    // copy=false: muon bytes (phai song den shutdown).
    TE_API i32 mountPakFromMemory(Span<const u8> bytes, bool copy = true);
    // Go pak: asset cua no bien khoi registry (pak truoc do co cung id lai thay). Con yeu cau async dang doc tu pak
    // -> hoan den update() sau khi xong, tra ve false (van se go). true = da go ngay.
    TE_API bool unmountPak(u32 index);
    // So slot pak (ke ca slot da go: pak(i).isOpen() = false).
    TE_API u32 pakCount() const noexcept { return static_cast<u32>(m_paks.size()); }
    TE_API const PakFile& pak(u32 index) const noexcept { return m_paks[index]; }
    u32 paksMounted() const noexcept { return m_stats.paksMounted; }

    // --- Manifest (bo pak theo zone, xem manifest.h) ---
    // Doc manifest; pak tim trong cung thu muc. Khong mount gi.
    TE_API bool loadManifest(const char* path);
    TE_API bool loadManifestFromMemory(Span<const u8> bytes, const char* pakDir);
    // Cach mo pak cua manifest khi khong phai file thuong (vd trong APK): tra ve file + [offset, size); ResourceSystem
    // so huu file. nullptr -> mo "<pakDir>/<ten pak>".
    using PakOpener = bool (*)(void* user, const char* pakName, platform::FileHandle& file, u64& offset, u64& size);
    void setPakOpener(PakOpener fn, void* user) noexcept {
        m_pakOpener = fn;
        m_pakOpenerUser = user;
    }
    bool hasManifest() const noexcept { return m_manifest.valid(); }
    const ManifestView& manifest() const noexcept { return m_manifest; }
    // Mount cac pak ma scene (zone) can (pak rieng + pak chung), kiem tra hash khop manifest; pak da mount thi
    // chi tang dem nguoi dung. false: scene khong co trong manifest / pak loi (pak da mount van giu).
    TE_API bool mountScenePaks(AssetId sceneId);
    // Giam dem; pak khong con zone nao dung -> unmountPak (co the hoan). false: scene khong mount qua manifest.
    TE_API bool unmountScenePaks(AssetId sceneId);
    // Asset co trong manifest (du chua mount)? out: pak manifest chua no.
    TE_API bool findManifestAsset(AssetId id, ManifestAsset& out) const noexcept;

    // --- Hot-reload: nhat ky asset doi (id doi noi dung, them, hoac bo) ---
    // changeSerial tang moi asset doi; changesSince(serialDaXem) tra ve cac id tu do (nhat ky cat bot khi dai:
    // serial cu hon dau nhat ky -> tra ve ca nhat ky con lai). Goi reloadPak de ep mo lai pak slot (test/tool).
    u64 changeSerial() const noexcept { return m_changeBase + m_changeLog.size(); }
    TE_API Span<const AssetId> changesSince(u64 serial) const noexcept;
    TE_API bool reloadPak(u32 index);

    TE_API bool findAsset(AssetId id, AssetInfo& out) const noexcept;
    bool hasAsset(AssetId id) const noexcept { return m_registry.contains(id); }
    // Nap blob (giai nen) dong bo. type = AssetType::Unknown de khong kiem tra loai.
    TE_API bool loadBlob(AssetId id, Vector<u8>& out, AssetType expected = AssetType::Unknown);
    bool loadBlob(const char* logicalPath, Vector<u8>& out, AssetType expected = AssetType::Unknown) {
        return loadBlob(makeAssetId(logicalPath), out, expected);
    }

    // --- Nap async ---
    // Dua yeu cau vao job system (giai nen tren worker). Ok -> out hop le; NotFound/WrongType -> that bai ngay
    // (khong chiem slot); Busy -> het slot, goi lai frame sau. Khong co JobSystem: giai nen ngay, state = Done/Failed.
    TE_API LoadRequestResult requestLoad(AssetId id, LoadHandle& out, AssetType expected = AssetType::Unknown);
    TE_API LoadState loadState(LoadHandle h) const noexcept;
    // Done -> chuyen blob sang out, tra slot, true. Failed -> tra slot, false. Loading -> false, slot giu nguyen.
    TE_API bool takeBlob(LoadHandle h, Vector<u8>& out);
    // Bo yeu cau (ket qua bi huy). Dang giai nen thi slot tu tra lai khi job xong.
    TE_API void releaseLoad(LoadHandle h);
    // Cho moi job giai nen dang chay xong (thread goi cung chay job). Khong thay doi trang thai slot.
    TE_API void waitLoads();
    u32 asyncInFlight() const noexcept { return m_stats.asyncInFlight; }
    JobSystem* jobs() const noexcept { return m_config.jobs; }
    // Duyet registry: f(const AssetInfo&)
    template <typename F>
    void forEachAsset(F&& f) const {
        m_registry.forEach([&](const AssetId&, const Entry& e) {
            AssetInfo info;
            fill(e, info);
            f(static_cast<const AssetInfo&>(info));
        });
    }

private:
    struct Entry {
        u32 pak;
        u32 entry;
    };
    // Dau van file de poll hot-reload: size + mtime + contentHash trong header (mtime NTFS co the tho ~15 ms, 2 lan ghi
    // lien tiep cung kich thuoc se trung -> hash header quyet dinh).
    struct FileStamp {
        u64 size = 0, mtime = 0, hash = 0;
        bool operator==(const FileStamp&) const noexcept = default;
    };
    static bool readStamp(const char* path, bool manifest, FileStamp& out);
    struct PakMeta {
        u32 serial = 0;      // thu tu mount (registry: serial lon thang)
        u32 inFlight = 0;    // slot async dang doc tu pak nay
        i32 manifestPak = -1; // index trong manifest (-1: mount tay)
        bool pendingUnmount = false;
        bool fromPath = false; // mo tu duong dan (pak.path()) -> hot-reload theo doi duoc
        FileStamp stamp; // luc mount/reload
        FileStamp seen;  // lan poll truoc (doi phai on dinh 2 lan)
        bool pendingReload = false;
    };
    struct LoadSlot {
        std::atomic<u32> state{0}; // LoadState; worker ghi Done/Failed (release), main doc (acquire)
        u32 gen = 1;
        AssetId id = kInvalidAssetId;
        u32 pak = 0;
        PakEntry entry{};
        PakEntrySource src;       // nguon byte nen (on dinh khi pak con mount)
        const char* debugName = "";
        bool used = false;
        bool released = false;    // caller da bo; tra slot khi job xong
        Vector<u8> blob;
        Vector<u8> scratch;       // byte nen khi stream
    };
    static void loadJob(void* data, u32 index);
    i32 addPak(PakFile&& pak, i32 manifestPak, bool fromPath);
    void registerPak(u32 pakIndex);
    void rebuildRegistry();
    void doUnmount(u32 index);
    void pollHotReload();
    void noteChange(AssetId id);
    bool reloadManifestFile();
    void fill(const Entry& e, AssetInfo& out) const noexcept;
    LoadSlot* slotOf(LoadHandle h) const noexcept;
    void freeSlot(u32 index);
    void reclaimReleased();

    ResourceConfig m_config;
    ResourceStats m_stats;
    Vector<PakFile> m_paks;
    Vector<PakMeta> m_pakMeta;
    u32 m_mountSerial = 0;
    HashMap<AssetId, Entry> m_registry;
    // manifest
    Vector<u8> m_manifestBytes;
    ManifestView m_manifest;
    char m_manifestDir[512] = {};
    HashMap<AssetId, u32> m_manifestAssets; // id -> index manifest.assets()
    Vector<i32> m_manifestSlot;             // pak manifest -> slot (-1 chua mount)
    Vector<u32> m_manifestUsers;            // so zone dang dung pak manifest
    Vector<AssetId> m_mountedScenes;        // scene da mountScenePaks (dem trung lap)
    PakOpener m_pakOpener = nullptr;
    void* m_pakOpenerUser = nullptr;
    char m_manifestPath[512] = {};
    FileStamp m_manifestStamp, m_manifestSeen;
    // hot-reload
    f32 m_hotTimer = 0.0f;
    Vector<AssetId> m_changeLog;
    u64 m_changeBase = 0;
    LoadSlot* m_slots = nullptr;
    u32 m_slotCount = 0;
    Vector<u32> m_freeSlots;
    Vector<u32> m_releasedSlots;
    JobCounter m_loadCounter;
    bool m_initialized = false;
};

} // namespace te::resource
