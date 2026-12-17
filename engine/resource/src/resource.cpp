#include <te/resource/resource.h>

#include <te/core/assert.h>
#include <te/core/log.h>
#include <te/platform/platform.h>

#include <cstdio>
#include <cstring>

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
    m_pakMeta.clear();
    m_manifestBytes = Vector<u8>();
    m_manifest = ManifestView();
    m_manifestAssets.clear();
    m_manifestSlot.clear();
    m_manifestUsers.clear();
    m_mountedScenes.clear();
    m_changeLog.clear();
    m_changeBase = 0;
    m_manifestPath[0] = '\0';
    m_stats.pakResidentBytes = m_stats.pakMappedBytes = 0;
    m_stats.paksMounted = 0;
    m_initialized = false;
    TE_LOG_DEBUG("resource", "shutdown (%llu update, %u load, %llu byte)",
                 static_cast<unsigned long long>(m_stats.updates), m_stats.loads,
                 static_cast<unsigned long long>(m_stats.bytesLoaded));
}

void ResourceSystem::update(f32 dt) {
    ++m_stats.updates;
    reclaimReleased();
    for (usize i = 0; i < m_pakMeta.size(); ++i) {
        if (m_pakMeta[i].pendingUnmount && m_pakMeta[i].inFlight == 0) {
            doUnmount(static_cast<u32>(i));
        }
    }
#if defined(TE_ENABLE_HOTRELOAD)
    if (m_config.hotReload) {
        m_hotTimer += dt;
        if (m_hotTimer >= m_config.hotReloadIntervalSec) {
            m_hotTimer = 0.0f;
            pollHotReload();
        }
    }
#else
    TE_UNUSED(dt);
#endif
}

// ---------------------------------------------------------------------------
// Hot-reload
// ---------------------------------------------------------------------------
Span<const AssetId> ResourceSystem::changesSince(u64 serial) const noexcept {
    const u64 end = m_changeBase + m_changeLog.size();
    if (serial >= end) {
        return Span<const AssetId>();
    }
    const u64 from = serial > m_changeBase ? serial - m_changeBase : 0;
    return Span<const AssetId>(m_changeLog.data() + from, static_cast<usize>(m_changeLog.size() - from));
}

void ResourceSystem::noteChange(AssetId id) {
    if (m_changeLog.size() >= 4096) { // cat nua dau; nguoi xem qua cham se nhan ca phan con lai
        const usize drop = m_changeLog.size() / 2;
        for (usize i = drop; i < m_changeLog.size(); ++i) {
            m_changeLog[i - drop] = m_changeLog[i];
        }
        m_changeLog.resize(m_changeLog.size() - drop);
        m_changeBase += drop;
    }
    m_changeLog.pushBack(id);
    ++m_stats.hotReloadAssets;
}

bool ResourceSystem::reloadPak(u32 index) {
    if (index >= m_paks.size() || !m_paks[index].isOpen() || !m_pakMeta[index].fromPath) {
        return false;
    }
    PakMeta& meta = m_pakMeta[index];
    if (meta.inFlight > 0) {
        meta.pendingReload = true;
        return false;
    }
    PakFile& old = m_paks[index];
    char path[260];
    std::strncpy(path, old.path(), sizeof(path) - 1);
    path[sizeof(path) - 1] = '\0';
    PakFile fresh;
    if (!fresh.open(path, m_config.allowReferenceAssets, m_config.pakMode)) {
        TE_LOG_WARN("resource", "hot-reload '%s': khong mo lai duoc, giu ban cu", path);
        meta.pendingReload = false;
        return false;
    }
    if (meta.manifestPak >= 0 && m_manifest.valid() && static_cast<u32>(meta.manifestPak) < m_manifest.header->pakCount) {
        const ManifestPak& info = m_manifest.paks()[static_cast<u32>(meta.manifestPak)];
        if (fresh.header().contentHash != info.contentHash) {
            TE_LOG_WARN("resource", "hot-reload '%s': hash khac manifest (manifest cu?), van nap", path);
        }
    }
    // so hash tung entry
    u32 changed = 0;
    const Span<const PakEntry> ne = fresh.entries();
    for (usize i = 0; i < ne.size(); ++i) {
        const PakEntry* oe = old.find(ne[i].id);
        if (!oe || oe->contentHash != ne[i].contentHash || oe->rawSize != ne[i].rawSize) {
            noteChange(ne[i].id);
            ++changed;
        }
    }
    const Span<const PakEntry> oe = old.entries();
    for (usize i = 0; i < oe.size(); ++i) {
        if (!fresh.find(oe[i].id)) {
            noteChange(oe[i].id);
            ++changed;
        }
    }
    m_stats.pakResidentBytes -= old.residentBytes();
    m_stats.pakMappedBytes -= old.mappedBytes();
    old = std::move(fresh);
    m_stats.pakResidentBytes += old.residentBytes();
    m_stats.pakMappedBytes += old.mappedBytes();
    readStamp(path, false, meta.stamp);
    meta.seen = meta.stamp;
    meta.pendingReload = false;
    ++m_stats.hotReloads;
    rebuildRegistry();
    TE_LOG_INFO("resource", "hot-reload '%s': %u asset, %u doi/them/bo", path, old.header().entryCount, changed);
    return true;
}

bool ResourceSystem::reloadManifestFile() {
    Vector<u8> bytes;
    if (!platform::readFile(m_manifestPath, bytes)) {
        return false;
    }
    const ManifestView v = ManifestView::parse(bytes.span());
    if (!v.valid()) {
        TE_LOG_WARN("resource", "hot-reload manifest '%s': hong, giu ban cu", m_manifestPath);
        return false;
    }
    // giu slot/users theo ten pak
    Vector<i32> newSlot;
    Vector<u32> newUsers;
    newSlot.resize(v.header->pakCount);
    newUsers.resize(v.header->pakCount);
    for (usize i = 0; i < m_pakMeta.size(); ++i) {
        if (m_pakMeta[i].manifestPak >= 0) {
            m_pakMeta[i].manifestPak = -1; // gan lai theo ten ben duoi
        }
    }
    for (u32 p = 0; p < v.header->pakCount; ++p) {
        newSlot[p] = -1;
        newUsers[p] = 0;
        for (u32 q = 0; q < m_manifest.header->pakCount; ++q) {
            if (std::strcmp(v.pakName(p), m_manifest.pakName(q)) == 0) {
                newSlot[p] = m_manifestSlot[q];
                newUsers[p] = m_manifestUsers[q];
                if (newSlot[p] >= 0) {
                    m_pakMeta[static_cast<u32>(newSlot[p])].manifestPak = static_cast<i32>(p);
                }
                break;
            }
        }
    }
    m_manifestBytes = std::move(bytes);
    m_manifest = ManifestView::parse(m_manifestBytes.span());
    m_manifestSlot = std::move(newSlot);
    m_manifestUsers = std::move(newUsers);
    m_manifestAssets.clear();
    const Span<const ManifestAsset> assets = m_manifest.assets();
    for (usize i = 0; i < assets.size(); ++i) {
        m_manifestAssets.insert(assets[i].id, static_cast<u32>(i));
    }
    readStamp(m_manifestPath, true, m_manifestStamp);
    m_manifestSeen = m_manifestStamp;
    TE_LOG_INFO("resource", "hot-reload manifest '%s': %u pak, %u asset", m_manifestPath, m_manifest.header->pakCount,
                m_manifest.header->assetCount);
    return true;
}

bool ResourceSystem::readStamp(const char* path, bool manifest, FileStamp& out) {
    out = FileStamp{};
    if (!platform::fileInfo(path, out.size, out.mtime)) {
        return false;
    }
    platform::FileHandle fh;
    u64 fsize = 0;
    if (!platform::openFileRead(path, fh, fsize)) {
        return true; // dang ghi do? size/mtime van dung de so
    }
    if (manifest) {
        ManifestHeader h;
        if (fsize >= sizeof(h) && platform::readFileAt(fh, 0, &h, sizeof(h)) && h.magic == kManifestMagic) {
            out.hash = h.contentHash;
        }
    } else {
        PakHeader h;
        if (fsize >= sizeof(h) && platform::readFileAt(fh, 0, &h, sizeof(h)) && h.magic == kPakMagic) {
            out.hash = h.contentHash;
        }
    }
    platform::closeFile(fh);
    return true;
}

void ResourceSystem::pollHotReload() {
    FileStamp st;
    if (m_manifestPath[0] && readStamp(m_manifestPath, true, st) && !(st == m_manifestStamp)) {
        if (st == m_manifestSeen) {
            reloadManifestFile(); // on dinh 2 lan poll
        } else {
            m_manifestSeen = st;
        }
    }
    for (u32 i = 0; i < m_paks.size(); ++i) {
        PakMeta& meta = m_pakMeta[i];
        if (!m_paks[i].isOpen() || !meta.fromPath || meta.pendingUnmount) {
            continue;
        }
        if (meta.pendingReload) {
            reloadPak(i); // cho het job doc
            continue;
        }
        if (!readStamp(m_paks[i].path(), false, st) || st == meta.stamp) {
            continue;
        }
        if (st == meta.seen) {
            reloadPak(i); // doi va on dinh qua 2 lan poll (cooker ghi xong)
        } else {
            meta.seen = st;
        }
    }
}

i32 ResourceSystem::addPak(PakFile&& pak, i32 manifestPak, bool fromPath) {
    u32 idx = static_cast<u32>(m_paks.size());
    for (u32 i = 0; i < m_paks.size(); ++i) {
        if (!m_paks[i].isOpen() && !m_pakMeta[i].pendingUnmount) {
            idx = i; // dung lai slot trong
            break;
        }
    }
    if (idx == m_paks.size()) {
        m_paks.pushBack(std::move(pak));
        m_pakMeta.pushBack(PakMeta{});
    } else {
        m_paks[idx] = std::move(pak);
    }
    PakMeta& meta = m_pakMeta[idx];
    meta = PakMeta{};
    meta.serial = ++m_mountSerial;
    meta.manifestPak = manifestPak;
    if (fromPath) {
        meta.fromPath = readStamp(m_paks[idx].path(), false, meta.stamp);
        meta.seen = meta.stamp;
    }
    ++m_stats.pakMounts;
    registerPak(idx);
    return static_cast<i32>(idx);
}

i32 ResourceSystem::mountPak(const char* path) {
    TE_ASSERT(m_initialized);
    PakFile pak;
    if (!pak.open(path, m_config.allowReferenceAssets, m_config.pakMode)) {
        return -1;
    }
    return addPak(std::move(pak), -1, true);
}

i32 ResourceSystem::mountPakFromFile(platform::FileHandle file, u64 offset, u64 size, const char* debugName) {
    TE_ASSERT(m_initialized);
    PakFile pak;
    if (!pak.openFromFile(file, offset, size, m_config.allowReferenceAssets, m_config.pakMode, debugName)) {
        return -1;
    }
    return addPak(std::move(pak), -1, false);
}

i32 ResourceSystem::mountPakFromMemory(Span<const u8> bytes, bool copy) {
    TE_ASSERT(m_initialized);
    PakFile pak;
    if (!pak.openFromMemory(bytes, m_config.allowReferenceAssets, copy)) {
        return -1;
    }
    return addPak(std::move(pak), -1, false);
}

void ResourceSystem::registerPak(u32 pakIndex) {
    const PakFile& pak = m_paks[pakIndex];
    const Span<const PakEntry> entries = pak.entries();
    m_registry.reserve(m_registry.size() + static_cast<u32>(entries.size()));
    for (usize i = 0; i < entries.size(); ++i) {
        m_registry.insert(entries[i].id, Entry{pakIndex, static_cast<u32>(i)}); // pak sau ghi de
    }
    u32 mounted = 0;
    for (usize i = 0; i < m_paks.size(); ++i) {
        mounted += m_paks[i].isOpen() ? 1u : 0u;
    }
    m_stats.paksMounted = mounted;
    m_stats.assetsRegistered = m_registry.size();
    m_stats.pakResidentBytes += pak.residentBytes();
    m_stats.pakMappedBytes += pak.mappedBytes();
    TE_LOG_INFO("resource", "mount '%s': %u asset, %.1f MB, %s (sourceClass %u) -> slot %u", pak.path(),
                pak.header().entryCount, static_cast<double>(pak.fileSize()) / 1e6, pakOpenModeName(pak.mode()),
                pak.header().sourceClass, pakIndex);
}

// Dung lai registry tu cac pak dang mo theo thu tu mount (pak sau thang) - goi khi go pak.
void ResourceSystem::rebuildRegistry() {
    m_registry.clear();
    Vector<u32> order;
    for (u32 i = 0; i < m_paks.size(); ++i) {
        if (m_paks[i].isOpen()) {
            order.pushBack(i);
        }
    }
    for (usize a = 0; a < order.size(); ++a) { // insertion sort theo serial (it pak)
        for (usize b = a; b > 0 && m_pakMeta[order[b - 1]].serial > m_pakMeta[order[b]].serial; --b) {
            const u32 t = order[b - 1];
            order[b - 1] = order[b];
            order[b] = t;
        }
    }
    for (usize k = 0; k < order.size(); ++k) {
        const u32 pi = order[k];
        const Span<const PakEntry> entries = m_paks[pi].entries();
        for (usize i = 0; i < entries.size(); ++i) {
            m_registry.insert(entries[i].id, Entry{pi, static_cast<u32>(i)});
        }
    }
    m_stats.paksMounted = static_cast<u32>(order.size());
    m_stats.assetsRegistered = m_registry.size();
}

void ResourceSystem::doUnmount(u32 index) {
    PakFile& pak = m_paks[index];
    PakMeta& meta = m_pakMeta[index];
    TE_ASSERT(meta.inFlight == 0);
    TE_LOG_INFO("resource", "unmount '%s' (slot %u)", pak.path(), index);
    m_stats.pakResidentBytes -= pak.residentBytes();
    m_stats.pakMappedBytes -= pak.mappedBytes();
    if (meta.manifestPak >= 0 && static_cast<usize>(meta.manifestPak) < m_manifestSlot.size()) {
        m_manifestSlot[static_cast<usize>(meta.manifestPak)] = -1;
    }
    pak.close();
    meta.pendingUnmount = false;
    ++m_stats.pakUnmounts;
    rebuildRegistry();
}

bool ResourceSystem::unmountPak(u32 index) {
    TE_ASSERT(m_initialized);
    if (index >= m_paks.size() || !m_paks[index].isOpen()) {
        return false;
    }
    PakMeta& meta = m_pakMeta[index];
    if (meta.inFlight > 0) {
        meta.pendingUnmount = true; // go o update() khi job doc xong
        return false;
    }
    doUnmount(index);
    return true;
}

// ---------------------------------------------------------------------------
// Manifest
// ---------------------------------------------------------------------------
bool ResourceSystem::loadManifest(const char* path) {
    Vector<u8> bytes;
    if (!platform::readFile(path, bytes)) {
        TE_LOG_ERROR("resource", "Khong doc duoc manifest '%s'", path);
        return false;
    }
    char dir[512];
    std::strncpy(dir, path, sizeof(dir) - 1);
    dir[sizeof(dir) - 1] = '\0';
    char* slash = nullptr;
    for (char* c = dir; *c; ++c) {
        if (*c == '/' || *c == '\\') slash = c;
    }
    if (slash) {
        *slash = '\0';
    } else {
        std::strcpy(dir, ".");
    }
    if (!loadManifestFromMemory(bytes.span(), dir)) {
        return false;
    }
    std::strncpy(m_manifestPath, path, sizeof(m_manifestPath) - 1);
    readStamp(m_manifestPath, true, m_manifestStamp);
    m_manifestSeen = m_manifestStamp;
    return true;
}

bool ResourceSystem::loadManifestFromMemory(Span<const u8> bytes, const char* pakDir) {
    TE_ASSERT(m_initialized);
    Vector<u8> copy;
    copy.resize(bytes.size());
    if (!bytes.empty()) {
        std::memcpy(copy.data(), bytes.data(), bytes.size());
    }
    const ManifestView v = ManifestView::parse(copy.span());
    if (!v.valid()) {
        TE_LOG_ERROR("resource", "manifest hong");
        return false;
    }
    if (v.header->sourceClass == static_cast<u8>(SourceClass::Reference) && !m_config.allowReferenceAssets) {
        TE_LOG_ERROR("resource", "manifest chua asset Reference, bi tu choi trong build nay (docs/06 §0)");
        return false;
    }
    m_manifestBytes = std::move(copy);
    m_manifest = ManifestView::parse(m_manifestBytes.span());
    std::strncpy(m_manifestDir, pakDir ? pakDir : ".", sizeof(m_manifestDir) - 1);
    m_manifestPath[0] = '\0';
    m_manifestAssets.clear();
    m_manifestAssets.reserve(m_manifest.header->assetCount);
    const Span<const ManifestAsset> assets = m_manifest.assets();
    for (usize i = 0; i < assets.size(); ++i) {
        m_manifestAssets.insert(assets[i].id, static_cast<u32>(i));
    }
    m_manifestSlot.clear();
    m_manifestUsers.clear();
    m_manifestSlot.resize(m_manifest.header->pakCount);
    m_manifestUsers.resize(m_manifest.header->pakCount);
    for (usize i = 0; i < m_manifestSlot.size(); ++i) {
        m_manifestSlot[i] = -1;
        m_manifestUsers[i] = 0;
    }
    m_mountedScenes.clear();
    TE_LOG_INFO("resource", "manifest: %u pak, %u asset, %u zone (thu muc '%s')", m_manifest.header->pakCount,
                m_manifest.header->assetCount, m_manifest.header->sceneCount, m_manifestDir);
    return true;
}

bool ResourceSystem::mountScenePaks(AssetId sceneId) {
    TE_ASSERT(m_initialized);
    if (!m_manifest.valid()) {
        return false;
    }
    const ManifestScene* sc = m_manifest.findScene(sceneId);
    if (!sc) {
        TE_LOG_WARN("resource", "scene %016llx khong co trong manifest", static_cast<unsigned long long>(sceneId));
        return false;
    }
    const Span<const u16> deps = m_manifest.sceneDeps(*sc);
    for (usize d = 0; d < deps.size(); ++d) {
        const u16 mp = deps[d];
        if (m_manifestSlot[mp] >= 0) {
            continue;
        }
        const ManifestPak& info = m_manifest.paks()[mp];
        char path[1024];
        std::snprintf(path, sizeof(path), "%s/%s", m_manifestDir, m_manifest.pakName(mp));
        PakFile pak;
        if (m_pakOpener) {
            platform::FileHandle fh;
            u64 off = 0, size = 0;
            if (!m_pakOpener(m_pakOpenerUser, m_manifest.pakName(mp), fh, off, size) ||
                !pak.openFromFile(fh, off, size, m_config.allowReferenceAssets, m_config.pakMode,
                                  m_manifest.pakName(mp))) {
                TE_LOG_ERROR("resource", "khong mo duoc pak '%s' (opener)", m_manifest.pakName(mp));
                return false;
            }
        } else if (!pak.open(path, m_config.allowReferenceAssets, m_config.pakMode)) {
            return false;
        }
        if (pak.header().contentHash != info.contentHash || pak.header().entryCount != info.entryCount) {
            TE_LOG_ERROR("resource", "pak '%s' khong khop manifest (hash %016llx != %016llx, %u/%u asset)", path,
                         static_cast<unsigned long long>(pak.header().contentHash),
                         static_cast<unsigned long long>(info.contentHash), pak.header().entryCount, info.entryCount);
            return false;
        }
        m_manifestSlot[mp] = addPak(std::move(pak), static_cast<i32>(mp), m_pakOpener == nullptr);
    }
    for (usize d = 0; d < deps.size(); ++d) {
        ++m_manifestUsers[deps[d]];
    }
    m_mountedScenes.pushBack(sceneId);
    return true;
}

bool ResourceSystem::unmountScenePaks(AssetId sceneId) {
    TE_ASSERT(m_initialized);
    if (!m_manifest.valid()) {
        return false;
    }
    usize at = m_mountedScenes.size();
    for (usize i = 0; i < m_mountedScenes.size(); ++i) {
        if (m_mountedScenes[i] == sceneId) {
            at = i;
            break;
        }
    }
    const ManifestScene* sc = m_manifest.findScene(sceneId);
    if (at == m_mountedScenes.size() || !sc) {
        return false;
    }
    m_mountedScenes.eraseSwap(at);
    const Span<const u16> deps = m_manifest.sceneDeps(*sc);
    for (usize d = 0; d < deps.size(); ++d) {
        const u16 mp = deps[d];
        if (m_manifestUsers[mp] > 0 && --m_manifestUsers[mp] == 0 && m_manifestSlot[mp] >= 0) {
            unmountPak(static_cast<u32>(m_manifestSlot[mp])); // co the hoan
        }
    }
    return true;
}

bool ResourceSystem::findManifestAsset(AssetId id, ManifestAsset& out) const noexcept {
    const u32* i = m_manifestAssets.find(id);
    if (!i) {
        return false;
    }
    out = m_manifest.assets()[*i];
    return true;
}

void ResourceSystem::fill(const Entry& e, AssetInfo& out) const noexcept {
    const PakFile& pak = m_paks[e.pak];
    const PakEntry& pe = pak.entries()[e.entry];
    out.id = pe.id;
    out.type = static_cast<AssetType>(pe.type);
    out.rawSize = pe.rawSize;
    out.pak = e.pak;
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
        ManifestAsset ma;
        if (findManifestAsset(id, ma)) {
            TE_LOG_WARN("resource", "asset '%s' chua mount (pak '%s' trong manifest)", m_manifest.string(ma.pathOffset),
                        m_manifest.pakName(ma.pak));
        } else {
            TE_LOG_WARN("resource", "Khong co asset %016llx", static_cast<unsigned long long>(id));
        }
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
    if (s.pak < m_pakMeta.size() && m_pakMeta[s.pak].inFlight > 0) {
        --m_pakMeta[s.pak].inFlight;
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
        ManifestAsset ma;
        if (findManifestAsset(id, ma)) {
            TE_LOG_WARN("resource", "asset '%s' chua mount (pak '%s' trong manifest)", m_manifest.string(ma.pathOffset),
                        m_manifest.pakName(ma.pak));
        } else {
            TE_LOG_WARN("resource", "Khong co asset %016llx", static_cast<unsigned long long>(id));
        }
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
    s.pak = e->pak;
    ++m_pakMeta[e->pak].inFlight;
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
