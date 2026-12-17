#include <te/resource/resource.h>

#include <te/core/assert.h>
#include <te/core/log.h>

#include <new>
#include <utility>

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
    if (m_config.maxAsyncLoads == 0 || m_config.maxAsyncLoads > 0xFFFFu) {
        m_config.maxAsyncLoads = m_config.maxAsyncLoads == 0 ? 1u : 0xFFFFu;
    }
    m_slotCount = m_config.maxAsyncLoads;
    m_slots = static_cast<LoadSlot*>(
        systemAllocator().alloc(sizeof(LoadSlot) * m_slotCount, alignof(LoadSlot), MemTag::Resource));
    m_freeSlots.reserve(m_slotCount);
    for (u32 i = 0; i < m_slotCount; ++i) {
        new (m_slots + i) LoadSlot();
        m_slots[i].blob = Vector<u8>(systemAllocator(), MemTag::Resource);
        m_slots[i].scratch = Vector<u8>(systemAllocator(), MemTag::Resource);
        m_freeSlots.pushBack(m_slotCount - 1 - i); // cap phat tu slot 0
    }
    m_initialized = true;
    TE_LOG_DEBUG("resource", "init (reference assets: %s, async: %s, %u slot, pak %s)",
                 m_config.allowReferenceAssets ? "cho phep" : "chan", m_config.jobs ? "job" : "dong bo", m_slotCount,
                 pakOpenModeName(m_config.pakMode));
    return true;
}

void ResourceSystem::shutdown() {
    if (!m_initialized) {
        return;
    }
    waitLoads(); // job dang giai nen giu con tro vao pak -> phai xong truoc khi dong pak
    for (u32 i = 0; i < m_slotCount; ++i) {
        m_slots[i].~LoadSlot();
    }
    systemAllocator().free(m_slots, sizeof(LoadSlot) * m_slotCount, MemTag::Resource);
    m_slots = nullptr;
    m_slotCount = 0;
    m_freeSlots.clear();
    m_releasedSlots.clear();
    m_stats.asyncInFlight = 0;
    m_registry.clear();
    m_paks.clear();
    m_stats.pakResidentBytes = m_stats.pakMappedBytes = 0;
    m_initialized = false;
    TE_LOG_DEBUG("resource", "shutdown (%llu update, %u load, %llu byte)",
                 static_cast<unsigned long long>(m_stats.updates), m_stats.loads,
                 static_cast<unsigned long long>(m_stats.bytesLoaded));
}

void ResourceSystem::update(f32 dt) {
    TE_UNUSED(dt);
    ++m_stats.updates;
    reclaimReleased();
}

i32 ResourceSystem::mountPak(const char* path) {
    TE_ASSERT(m_initialized);
    PakFile pak;
    if (!pak.open(path, m_config.allowReferenceAssets, m_config.pakMode)) {
        return -1;
    }
    m_paks.pushBack(std::move(pak));
    const u32 idx = static_cast<u32>(m_paks.size() - 1);
    registerPak(idx);
    return static_cast<i32>(idx);
}

i32 ResourceSystem::mountPakFromFile(platform::FileHandle file, u64 offset, u64 size, const char* debugName) {
    TE_ASSERT(m_initialized);
    PakFile pak;
    if (!pak.openFromFile(file, offset, size, m_config.allowReferenceAssets, m_config.pakMode, debugName)) {
        return -1;
    }
    m_paks.pushBack(std::move(pak));
    const u32 idx = static_cast<u32>(m_paks.size() - 1);
    registerPak(idx);
    return static_cast<i32>(idx);
}

i32 ResourceSystem::mountPakFromMemory(Span<const u8> bytes, bool copy) {
    TE_ASSERT(m_initialized);
    PakFile pak;
    if (!pak.openFromMemory(bytes, m_config.allowReferenceAssets, copy)) {
        return -1;
    }
    m_paks.pushBack(std::move(pak));
    const u32 idx = static_cast<u32>(m_paks.size() - 1);
    registerPak(idx);
    return static_cast<i32>(idx);
}

void ResourceSystem::registerPak(u32 pakIndex) {
    const PakFile& pak = m_paks[pakIndex];
    const Span<const PakEntry> entries = pak.entries();
    m_registry.reserve(m_registry.size() + static_cast<u32>(entries.size()));
    for (usize i = 0; i < entries.size(); ++i) {
        m_registry.insert(entries[i].id, Entry{pakIndex, static_cast<u32>(i)}); // pak sau ghi de
    }
    m_stats.paksMounted = static_cast<u32>(m_paks.size());
    m_stats.assetsRegistered = m_registry.size();
    m_stats.pakResidentBytes += pak.residentBytes();
    m_stats.pakMappedBytes += pak.mappedBytes();
    TE_LOG_INFO("resource", "mount '%s': %u asset, %.1f MB, %s (sourceClass %u)", pak.path(), pak.header().entryCount,
                static_cast<double>(pak.fileSize()) / 1e6, pakOpenModeName(pak.mode()), pak.header().sourceClass);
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
    m_stats.bytesCompressed += pe.compressedSize;
    return true;
}

// ---------------------------------------------------------------------------
// Async
// ---------------------------------------------------------------------------
void ResourceSystem::loadJob(void* data, u32 index) {
    TE_UNUSED(index);
    LoadSlot* s = static_cast<LoadSlot*>(data);
    const bool ok = PakFile::decodeEntry(s->entry, s->src, s->scratch, s->blob, s->debugName);
    s->state.store(static_cast<u32>(ok ? LoadState::Done : LoadState::Failed), std::memory_order_release);
}

ResourceSystem::LoadSlot* ResourceSystem::slotOf(LoadHandle h) const noexcept {
    if (!h.isValid()) {
        return nullptr;
    }
    const u32 index = (h.value & 0xFFFFu) - 1u;
    const u32 gen = h.value >> 16;
    if (index >= m_slotCount) {
        return nullptr;
    }
    LoadSlot* s = m_slots + index;
    return (s->used && !s->released && s->gen == gen) ? s : nullptr;
}

void ResourceSystem::freeSlot(u32 index) {
    LoadSlot& s = m_slots[index];
    TE_ASSERT(s.used);
    s.used = false;
    s.released = false;
    s.gen = (s.gen + 1u) & 0xFFFFu;
    if (s.gen == 0) {
        s.gen = 1;
    }
    s.blob = Vector<u8>(systemAllocator(), MemTag::Resource); // tra bo nho (khong giu capacity)
    s.scratch = Vector<u8>(systemAllocator(), MemTag::Resource);
    s.src = PakEntrySource{};
    s.id = kInvalidAssetId;
    s.state.store(0, std::memory_order_relaxed);
    m_freeSlots.pushBack(index);
    --m_stats.asyncInFlight;
}

void ResourceSystem::reclaimReleased() {
    for (usize i = 0; i < m_releasedSlots.size();) {
        const u32 idx = m_releasedSlots[i];
        if (m_slots[idx].state.load(std::memory_order_acquire) != static_cast<u32>(LoadState::Loading)) {
            freeSlot(idx);
            m_releasedSlots[i] = m_releasedSlots[m_releasedSlots.size() - 1];
            m_releasedSlots.popBack();
        } else {
            ++i;
        }
    }
}

LoadRequestResult ResourceSystem::requestLoad(AssetId id, LoadHandle& out, AssetType expected) {
    TE_ASSERT(m_initialized);
    out = LoadHandle{};
    const Entry* e = m_registry.find(id);
    if (!e) {
        TE_LOG_WARN("resource", "Khong co asset %016llx", static_cast<unsigned long long>(id));
        return LoadRequestResult::NotFound;
    }
    const PakFile& pak = m_paks[e->pak];
    const PakEntry& pe = pak.entries()[e->entry];
    if (expected != AssetType::Unknown && pe.type != static_cast<u16>(expected)) {
        TE_LOG_WARN("resource", "'%s': loai %s, can %s", pak.entryPath(pe),
                    assetTypeName(static_cast<AssetType>(pe.type)), assetTypeName(expected));
        return LoadRequestResult::WrongType;
    }
    if (m_freeSlots.empty()) {
        reclaimReleased();
        if (m_freeSlots.empty()) {
            return LoadRequestResult::Busy;
        }
    }
    const u32 idx = m_freeSlots[m_freeSlots.size() - 1];
    m_freeSlots.popBack();
    LoadSlot& s = m_slots[idx];
    s.used = true;
    s.released = false;
    s.id = id;
    s.entry = pe;
    s.src = pak.entrySource(pe);
    s.debugName = pak.entryPath(pe);
    s.state.store(static_cast<u32>(LoadState::Loading), std::memory_order_release);
    ++m_stats.asyncRequests;
    ++m_stats.asyncInFlight;
    out.value = (s.gen << 16) | (idx + 1u);
    if (m_config.jobs) {
        m_config.jobs->run(&loadJob, &s, &m_loadCounter);
    } else {
        loadJob(&s, 0);
    }
    return LoadRequestResult::Ok;
}

LoadState ResourceSystem::loadState(LoadHandle h) const noexcept {
    const LoadSlot* s = slotOf(h);
    return s ? static_cast<LoadState>(s->state.load(std::memory_order_acquire)) : LoadState::Invalid;
}

bool ResourceSystem::takeBlob(LoadHandle h, Vector<u8>& out) {
    LoadSlot* s = slotOf(h);
    if (!s) {
        return false;
    }
    const LoadState st = static_cast<LoadState>(s->state.load(std::memory_order_acquire));
    if (st == LoadState::Loading) {
        return false;
    }
    const u32 idx = static_cast<u32>(s - m_slots);
    if (st == LoadState::Failed) {
        ++m_stats.asyncFailed;
        freeSlot(idx);
        return false;
    }
    out = std::move(s->blob);
    s->blob = Vector<u8>(systemAllocator(), MemTag::Resource);
    m_stats.bytesLoaded += s->entry.rawSize;
    m_stats.bytesCompressed += s->entry.compressedSize;
    freeSlot(idx);
    return true;
}

void ResourceSystem::releaseLoad(LoadHandle h) {
    LoadSlot* s = slotOf(h);
    if (!s) {
        return;
    }
    const u32 idx = static_cast<u32>(s - m_slots);
    if (s->state.load(std::memory_order_acquire) == static_cast<u32>(LoadState::Loading)) {
        s->released = true; // worker con ghi vao blob: giu slot, tra sau
        m_releasedSlots.pushBack(idx);
        return;
    }
    freeSlot(idx);
}

void ResourceSystem::waitLoads() {
    if (m_config.jobs) {
        m_config.jobs->wait(m_loadCounter);
    }
    reclaimReleased();
}

} // namespace te::resource
