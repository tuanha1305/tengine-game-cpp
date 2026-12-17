#include <te/resource/resource.h>

#include <te/core/assert.h>
#include <te/core/log.h>

namespace te::resource {

ResourceSystem::~ResourceSystem() {
    if (m_initialized) {
        shutdown();
    }
}

bool ResourceSystem::init(const ResourceConfig& cfg) {
    TE_ASSERT(!m_initialized);
    m_config = cfg;
#if !defined(TE_ALLOW_REFERENCE_ASSETS)
    // Build ship (TE_ALLOW_REFERENCE_ASSETS=OFF): khong bao gio nap asset tham chieu (docs/06 §0), bat ke config.
    m_config.allowReferenceAssets = false;
#endif
    m_initialized = true;
    TE_LOG_DEBUG("resource", "init (reference assets: %s)", m_config.allowReferenceAssets ? "cho phep" : "chan");
    return true;
}

void ResourceSystem::shutdown() {
    if (!m_initialized) {
        return;
    }
    m_registry.clear();
    m_paks.clear();
    m_initialized = false;
    TE_LOG_DEBUG("resource", "shutdown (%llu update, %u load, %llu byte)",
                 static_cast<unsigned long long>(m_stats.updates), m_stats.loads,
                 static_cast<unsigned long long>(m_stats.bytesLoaded));
}

void ResourceSystem::update(f32 dt) {
    TE_UNUSED(dt);
    ++m_stats.updates;
}

i32 ResourceSystem::mountPak(const char* path) {
    TE_ASSERT(m_initialized);
    PakFile pak;
    if (!pak.open(path, m_config.allowReferenceAssets)) {
        return -1;
    }
    m_paks.pushBack(std::move(pak));
    const u32 idx = static_cast<u32>(m_paks.size() - 1);
    registerPak(idx);
    TE_LOG_INFO("resource", "mount '%s': %u asset (sourceClass %u)", path, m_paks[idx].header().entryCount,
                m_paks[idx].header().sourceClass);
    return static_cast<i32>(idx);
}

i32 ResourceSystem::mountPakFromMemory(Span<const u8> bytes) {
    TE_ASSERT(m_initialized);
    PakFile pak;
    if (!pak.openFromMemory(bytes, m_config.allowReferenceAssets)) {
        return -1;
    }
    m_paks.pushBack(std::move(pak));
    const u32 idx = static_cast<u32>(m_paks.size() - 1);
    registerPak(idx);
    return static_cast<i32>(idx);
}

void ResourceSystem::registerPak(u32 pakIndex) {
    const Span<const PakEntry> entries = m_paks[pakIndex].entries();
    m_registry.reserve(m_registry.size() + static_cast<u32>(entries.size()));
    for (usize i = 0; i < entries.size(); ++i) {
        m_registry.insert(entries[i].id, Entry{pakIndex, static_cast<u32>(i)}); // pak sau ghi de
    }
    m_stats.paksMounted = static_cast<u32>(m_paks.size());
    m_stats.assetsRegistered = m_registry.size();
}

void ResourceSystem::fill(const Entry& e, AssetInfo& out) const noexcept {
    const PakFile& pak = m_paks[e.pak];
    const PakEntry& pe = pak.entries()[e.entry];
    out.id = pe.id;
    out.type = static_cast<AssetType>(pe.type);
    out.rawSize = pe.rawSize;
    out.path = pak.entryPath(pe);
}

bool ResourceSystem::findAsset(AssetId id, AssetInfo& out) const noexcept {
    const Entry* e = m_registry.find(id);
    if (!e) {
        return false;
    }
    fill(*e, out);
    return true;
}

bool ResourceSystem::loadBlob(AssetId id, Vector<u8>& out, AssetType expected) {
    const Entry* e = m_registry.find(id);
    if (!e) {
        TE_LOG_WARN("resource", "Khong co asset %016llx", static_cast<unsigned long long>(id));
        return false;
    }
    const PakFile& pak = m_paks[e->pak];
    const PakEntry& pe = pak.entries()[e->entry];
    if (expected != AssetType::Unknown && pe.type != static_cast<u16>(expected)) {
        TE_LOG_WARN("resource", "'%s': loai %s, can %s", pak.entryPath(pe),
                    assetTypeName(static_cast<AssetType>(pe.type)), assetTypeName(expected));
        return false;
    }
    if (!pak.read(pe, out)) {
        return false;
    }
    ++m_stats.loads;
    m_stats.bytesLoaded += pe.rawSize;
    return true;
}

} // namespace te::resource
