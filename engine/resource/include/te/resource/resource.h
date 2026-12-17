#pragma once
// Module resource: AssetRegistry, VFS/pak, loader, source class (docs/02 §4.5).
// Phase 1 lat 1: mount nhieu pak, tra cuu AssetId, nap blob dong bo. Async/job + budget/LRU: lat sau.
#include <te/core/containers/hash_map.h>
#include <te/core/containers/vector.h>
#include <te/core/types.h>
#include <te/resource/asset_format.h>
#include <te/resource/pak.h>

namespace te::resource {

struct ResourceConfig {
    // Cho phep mount pak Reference (docs/06 §0). Mac dinh: chi build debug/dev. Build Release: luon false.
    bool allowReferenceAssets = true;
};

struct ResourceStats {
    u64 updates = 0;
    u32 paksMounted = 0;
    u32 assetsRegistered = 0;
    u64 bytesLoaded = 0; // raw (sau giai nen)
    u32 loads = 0;
};

struct AssetInfo {
    AssetId id = kInvalidAssetId;
    AssetType type = AssetType::Unknown;
    u32 rawSize = 0;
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

    // Mount pak tu file; asset trung id voi pak truoc -> pak sau thang (cache/patch > apk). Tra ve index pak.
    TE_API i32 mountPak(const char* path);
    TE_API i32 mountPakFromMemory(Span<const u8> bytes);
    TE_API u32 pakCount() const noexcept { return static_cast<u32>(m_paks.size()); }
    TE_API const PakFile& pak(u32 index) const noexcept { return m_paks[index]; }

    TE_API bool findAsset(AssetId id, AssetInfo& out) const noexcept;
    bool hasAsset(AssetId id) const noexcept { return m_registry.contains(id); }
    // Nap blob (giai nen) dong bo. type = AssetType::Unknown de khong kiem tra loai.
    TE_API bool loadBlob(AssetId id, Vector<u8>& out, AssetType expected = AssetType::Unknown);
    bool loadBlob(const char* logicalPath, Vector<u8>& out, AssetType expected = AssetType::Unknown) {
        return loadBlob(makeAssetId(logicalPath), out, expected);
    }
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
    void registerPak(u32 pakIndex);
    void fill(const Entry& e, AssetInfo& out) const noexcept;

    ResourceConfig m_config;
    ResourceStats m_stats;
    Vector<PakFile> m_paks;
    HashMap<AssetId, Entry> m_registry;
    bool m_initialized = false;
};

} // namespace te::resource
