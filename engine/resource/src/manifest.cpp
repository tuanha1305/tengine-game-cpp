#include <te/resource/manifest.h>

#include <te/core/hash.h>
#include <te/core/log.h>
#include <te/platform/platform.h>
#include <te/resource/asset_views.h>
#include <te/resource/character.h>

#include <cstdio>
#include <cstring>

namespace te::resource {

// ---------------------------------------------------------------------------
// ManifestView
// ---------------------------------------------------------------------------
ManifestView ManifestView::parse(Span<const u8> b) noexcept {
    ManifestView v;
    if (b.size() < sizeof(ManifestHeader)) {
        return v;
    }
    const auto* h = reinterpret_cast<const ManifestHeader*>(b.data());
    if (h->magic != kManifestMagic || h->version != kManifestVersion) {
        return v;
    }
    const u64 pakEnd = static_cast<u64>(h->paksOffset) + static_cast<u64>(h->pakCount) * sizeof(ManifestPak);
    const u64 assetEnd = static_cast<u64>(h->assetsOffset) + static_cast<u64>(h->assetCount) * sizeof(ManifestAsset);
    const u64 sceneEnd = static_cast<u64>(h->scenesOffset) + static_cast<u64>(h->sceneCount) * sizeof(ManifestScene);
    const u64 depEnd = static_cast<u64>(h->depsOffset) + static_cast<u64>(h->depCount) * sizeof(u16);
    const u64 strEnd = static_cast<u64>(h->stringsOffset) + h->stringsSize;
    if (pakEnd > b.size() || assetEnd > b.size() || sceneEnd > b.size() || depEnd > b.size() || strEnd > b.size() ||
        h->stringsSize == 0 || b[h->stringsOffset + h->stringsSize - 1] != 0) {
        return v;
    }
    v.header = h;
    v.blob = b;
    for (const ManifestAsset& a : v.assets()) {
        if (a.pak >= h->pakCount || a.pathOffset >= h->stringsSize) {
            return ManifestView();
        }
    }
    for (const ManifestScene& s : v.scenes()) {
        if (static_cast<u32>(s.firstDep) + s.depCount > h->depCount || s.nameOffset >= h->stringsSize) {
            return ManifestView();
        }
    }
    for (const ManifestPak& p : v.paks()) {
        if (p.nameOffset >= h->stringsSize) {
            return ManifestView();
        }
    }
    for (u16 d : v.deps()) {
        if (d >= h->pakCount) {
            return ManifestView();
        }
    }
    return v;
}

const ManifestScene* ManifestView::findScene(AssetId sceneId) const noexcept {
    for (const ManifestScene& s : scenes()) {
        if (s.id == sceneId) {
            return &s;
        }
    }
    return nullptr;
}

const ManifestAsset* ManifestView::findAsset(AssetId id) const noexcept {
    for (const ManifestAsset& a : assets()) {
        if (a.id == id) {
            return &a;
        }
    }
    return nullptr;
}

// ---------------------------------------------------------------------------
// PakSetWriter
// ---------------------------------------------------------------------------
bool PakSetWriter::add(const char* logicalPath, AssetType type, Span<const u8> blob) {
    const AssetId id = makeAssetId(logicalPath);
    if (m_index.contains(id)) {
        return false;
    }
    const u32 pathOffset = static_cast<u32>(m_strings.size());
    for (const char* c = logicalPath; *c; ++c) {
        m_strings.pushBack(*c == '\\' ? '/' : *c);
    }
    m_strings.pushBack('\0');
    Item& it = m_items.emplaceBack();
    it.id = id;
    it.type = type;
    it.pathOffset = pathOffset;
    it.blob.resize(blob.size());
    if (!blob.empty()) {
        std::memcpy(it.blob.data(), blob.data(), blob.size());
    }
    m_index.insert(id, static_cast<u32>(m_items.size() - 1));
    m_rawBytes += blob.size();
    return true;
}

namespace {
struct StringTable {
    Vector<char> data;
    u32 add(const char* s) {
        const u32 off = static_cast<u32>(data.size());
        for (const char* c = s; *c; ++c) {
            data.pushBack(*c);
        }
        data.pushBack('\0');
        return off;
    }
};
void appendBytes(Vector<u8>& out, const void* p, usize n) {
    const usize at = out.size();
    out.resize(at + n);
    if (n) {
        std::memcpy(out.data() + at, p, n);
    }
}
} // namespace

bool PakSetWriter::build(const char* baseName, Output& out) {
    out = Output();
    const u32 n = static_cast<u32>(m_items.size());
    // 0. scene duoc bang spawn tham chieu = prefab (NPC) cua zone, khong phai zone rieng
    Vector<AssetId> prefabScenes;
    for (u32 i = 0; i < n; ++i) {
        if (m_items[i].type == AssetType::Character) {
            character::Definition def;
            if (!character::Definition::decode(m_items[i].blob.span(), def)) return false;
            prefabScenes.pushBack(def.driver);
            for (u32 j = 0; j < def.count; ++j) prefabScenes.pushBack(def.items[j].part.scene);
            continue;
        }
        if (m_items[i].type != AssetType::SpawnTable) continue;
        const SpawnTableView tv = SpawnTableView::parse(m_items[i].blob.span());
        if (!tv.valid()) {
            TE_LOG_ERROR("manifest", "bang spawn '%s' hong", m_strings.data() + m_items[i].pathOffset);
            return false;
        }
        for (const SpawnEntry& e : tv.entries()) {
            bool seen = false;
            for (usize k = 0; k < prefabScenes.size() && !seen; ++k) seen = prefabScenes[k] == e.scene;
            if (!seen) prefabScenes.pushBack(e.scene);
        }
    }
    auto isPrefabScene = [&](AssetId id) {
        for (usize k = 0; k < prefabScenes.size(); ++k) {
            if (prefabScenes[k] == id) return true;
        }
        return false;
    };
    // 1. zone = asset Scene (theo thu tu them), tru scene prefab
    Vector<u32> sceneItems;
    for (u32 i = 0; i < n; ++i) {
        if (m_items[i].type == AssetType::Scene && !isPrefabScene(m_items[i].id)) {
            sceneItems.pushBack(i);
        }
    }
    const u32 zoneCount = static_cast<u32>(sceneItems.size());
    out.zones = zoneCount;
    // 2. phu thuoc: moi item -> zone dung (zoneOf: ~0 chua ai, zone index, kShared >= 2)
    constexpr u32 kShared = 0xFFFFFFFEu, kNone = 0xFFFFFFFFu;
    Vector<u32> zoneOf;
    zoneOf.resize(n);
    for (u32 i = 0; i < n; ++i) {
        zoneOf[i] = kNone;
    }
    auto mark = [&](AssetId id, u32 zone) {
        const u32* idx = m_index.find(id);
        if (!idx) {
            return;
        }
        u32& z = zoneOf[*idx];
        if (z == kNone) {
            z = zone;
        } else if (z != zone) {
            z = kShared;
        }
    };
    // scene (zone hoac prefab) keo theo mesh/material/texture/skeleton no dung
    auto markScene = [&](const Item& sc, u32 zi) {
        const SceneView sv = SceneView::parse(sc.blob.span());
        if (!sv.valid()) {
            TE_LOG_ERROR("manifest", "scene '%s' hong", m_strings.data() + sc.pathOffset);
            return false;
        }
        for (const SceneRenderable& r : sv.renderables()) {
            mark(r.mesh, zi);
            mark(r.material, zi);
            if (r.flags & SceneRenderableFlag_Skinned) {
                mark(r.skeleton, zi);
            }
            if (const u32* mi = m_index.find(r.material)) {
                const MaterialView mv = MaterialView::parse(m_items[*mi].blob.span());
                if (mv.valid()) {
                    mark(mv.header->baseColorTexture, zi);
                    if (mv.header->header.flags & MaterialFlag_Splat) {
                        for (u32 k = 0; k < kMaterialMaxLayers; ++k) {
                            mark(mv.header->layerTextures[k], zi);
                        }
                    }
                }
            }
        }
        return true;
    };
    for (u32 zi = 0; zi < zoneCount; ++zi) {
        zoneOf[sceneItems[zi]] = zi;
        if (!markScene(m_items[sceneItems[zi]], zi)) {
            return false;
        }
    }
    // "spawns/<zone>", "collision/<zone>", "navmesh/<zone>", "audio/<zone>[/<clip>]" thuoc zone "scenes/<zone>"; bang spawn
    // keo theo scene prefab + clip
    for (u32 i = 0; i < n; ++i) {
        const AssetType ty = m_items[i].type;
        if (ty != AssetType::SpawnTable && ty != AssetType::Collision && ty != AssetType::NavMesh &&
            ty != AssetType::AudioBank && ty != AssetType::AudioClip) {
            continue;
        }
        const char* path = m_strings.data() + m_items[i].pathOffset;
        char scenePath[256];
        if (ty == AssetType::AudioClip) { // audio/<zone>/<clip>: zone = doan giua (clip "audio/<ten>" khong zone -> pak chung)
            const char* first = std::strchr(path, '/');
            const char* second = first ? std::strchr(first + 1, '/') : nullptr;
            if (!second) continue;
            std::snprintf(scenePath, sizeof(scenePath), "scenes/%.*s", static_cast<int>(second - first - 1), first + 1);
        } else {
            const char* stem = std::strrchr(path, '/');
            std::snprintf(scenePath, sizeof(scenePath), "scenes/%s", stem ? stem + 1 : path);
        }
        const u32* zoneItem = m_index.find(makeAssetId(scenePath));
        u32 zi = kNone;
        for (u32 z = 0; z < zoneCount && zoneItem; ++z) {
            if (sceneItems[z] == *zoneItem) zi = z;
        }
        if (zi == kNone) {
            TE_LOG_WARN("manifest", "'%s' khong co zone '%s' trong bo pak -> pak chung", path, scenePath);
            zoneOf[i] = kShared;
            zi = kShared;
        } else {
            zoneOf[i] = zi;
        }
        if (ty != AssetType::SpawnTable) continue;
        const SpawnTableView tv = SpawnTableView::parse(m_items[i].blob.span());
        for (const SpawnEntry& e : tv.entries()) {
            mark(e.scene, zi);
            mark(e.clip, zi);
            if (const u32* si = m_index.find(e.scene)) {
                if (!markScene(m_items[*si], zi)) {
                    return false;
                }
            }
        }
    }
    // Character assets follow the player across zone switches, including NPC-shared dependencies.
    for (const Item& item : m_items) {
        if (item.type != AssetType::Character) continue;
        character::Definition def;
        if (!character::Definition::decode(item.blob.span(), def)) return false;
        for (const auto& m : def.graph.motions) mark(m.clip, kShared);
        for (u32 j = 0; j <= def.count; ++j) {
            const AssetId id = j ? def.items[j - 1].part.scene : def.driver;
            mark(id, kShared);
            if (const u32* si = m_index.find(id); si && !markScene(m_items[*si], kShared)) return false;
        }
    }
    // 3. bang pak: [zone 0..Z-1][shared?]. 1 zone + singleZoneMerges: tat ca vao pak zone.
    const bool mergeAll = m_forceSingle || (zoneCount <= 1 && m_singleZoneMerges);
    Vector<u32> pakOfItem; // index vao out.paks
    pakOfItem.resize(n);
    u32 sharedCount = 0;
    for (u32 i = 0; i < n; ++i) {
        const u32 z = zoneOf[i];
        if (mergeAll) {
            pakOfItem[i] = 0;
        } else if (z == kShared || z == kNone) {
            pakOfItem[i] = zoneCount; // shared
            ++sharedCount;
        } else {
            pakOfItem[i] = z;
        }
    }
    out.sharedAssets = mergeAll ? 0 : sharedCount;
    const u32 pakCount = mergeAll ? 1u : (sharedCount ? zoneCount + 1u : zoneCount);
    if (pakCount == 0) {
        TE_LOG_ERROR("manifest", "khong co scene nao de chia pak");
        return false;
    }
    Vector<PakWriter> writers;
    for (u32 p = 0; p < pakCount; ++p) {
        PakWriter& w = writers.emplaceBack();
        w.setSourceClass(m_sourceClass);
        w.setCompression(m_compression, m_zstdLevel);
        w.setThreads(m_threads);
    }
    for (u32 i = 0; i < n; ++i) {
        const Item& it = m_items[i];
        writers[pakOfItem[i]].add(m_strings.data() + it.pathOffset, it.type, it.blob.span());
    }
    // 4. ten pak + build
    out.paks.reserve(pakCount);
    for (u32 p = 0; p < pakCount; ++p) {
        PakOut& po = out.paks.emplaceBack();
        po.shared = !mergeAll && p == zoneCount;
        if (po.shared) {
            std::snprintf(po.name, sizeof(po.name), "%s_shared.pak", baseName);
        } else if (zoneCount == 0 || (mergeAll && zoneCount > 1)) {
            std::snprintf(po.name, sizeof(po.name), "%s.pak", baseName);
        } else {
            const char* path = m_strings.data() + m_items[sceneItems[p]].pathOffset; // "scenes/<zone>"
            const char* stem = std::strrchr(path, '/');
            std::snprintf(po.name, sizeof(po.name), "%s.pak", stem ? stem + 1 : path);
        }
        po.assets = writers[p].count();
        if (!writers[p].build(po.bytes)) {
            return false;
        }
    }
    // 5. manifest
    StringTable strings;
    strings.add("");
    Vector<ManifestPak> mpaks;
    for (u32 p = 0; p < pakCount; ++p) {
        ManifestPak mp;
        mp.nameOffset = strings.add(out.paks[p].name);
        mp.entryCount = out.paks[p].assets;
        mp.size = out.paks[p].bytes.size();
        PakHeader ph;
        std::memcpy(&ph, out.paks[p].bytes.data(), sizeof(PakHeader));
        mp.contentHash = ph.contentHash;
        mp.flags = out.paks[p].shared ? ManifestPakFlag_Shared : 0u;
        mpaks.pushBack(mp);
    }
    Vector<ManifestAsset> massets;
    massets.reserve(n);
    for (u32 i = 0; i < n; ++i) {
        const Item& it = m_items[i];
        ManifestAsset ma;
        ma.id = it.id;
        ma.pathOffset = strings.add(m_strings.data() + it.pathOffset);
        ma.rawSize = static_cast<u32>(it.blob.size());
        ma.type = static_cast<u16>(it.type);
        ma.pak = static_cast<u16>(pakOfItem[i]);
        massets.pushBack(ma);
    }
    Vector<ManifestScene> mscenes;
    Vector<u16> deps;
    for (u32 zi = 0; zi < zoneCount; ++zi) {
        const Item& sc = m_items[sceneItems[zi]];
        ManifestScene ms;
        ms.id = sc.id;
        const char* path = m_strings.data() + sc.pathOffset;
        const char* stem = std::strrchr(path, '/');
        ms.nameOffset = strings.add(stem ? stem + 1 : path);
        ms.firstDep = static_cast<u16>(deps.size());
        deps.pushBack(static_cast<u16>(mergeAll ? 0u : zi));
        if (!mergeAll && sharedCount) {
            deps.pushBack(static_cast<u16>(zoneCount));
        }
        ms.depCount = static_cast<u16>(deps.size() - ms.firstDep);
        mscenes.pushBack(ms);
    }
    ManifestHeader h;
    h.sourceClass = static_cast<u8>(m_sourceClass);
    h.pakCount = pakCount;
    h.assetCount = n;
    h.sceneCount = zoneCount;
    h.depCount = static_cast<u32>(deps.size());
    h.stringsSize = static_cast<u32>(strings.data.size());
    h.paksOffset = sizeof(ManifestHeader);
    h.assetsOffset = h.paksOffset + pakCount * static_cast<u32>(sizeof(ManifestPak));
    h.scenesOffset = h.assetsOffset + n * static_cast<u32>(sizeof(ManifestAsset));
    h.depsOffset = h.scenesOffset + zoneCount * static_cast<u32>(sizeof(ManifestScene));
    h.stringsOffset = alignUp(h.depsOffset + h.depCount * static_cast<u32>(sizeof(u16)), 8u);
    h.contentHash = hashBytes(massets.data(), massets.size() * sizeof(ManifestAsset));
    Vector<u8>& m = out.manifest;
    m.clear();
    appendBytes(m, &h, sizeof(h));
    appendBytes(m, mpaks.data(), mpaks.size() * sizeof(ManifestPak));
    appendBytes(m, massets.data(), massets.size() * sizeof(ManifestAsset));
    appendBytes(m, mscenes.data(), mscenes.size() * sizeof(ManifestScene));
    appendBytes(m, deps.data(), deps.size() * sizeof(u16));
    m.resize(h.stringsOffset);
    appendBytes(m, strings.data.data(), strings.data.size());
    return true;
}

bool PakSetWriter::writeFiles(const char* dir, const char* baseName, Output* outOpt) {
    Output local;
    Output& out = outOpt ? *outOpt : local;
    if (!build(baseName, out)) {
        return false;
    }
    char path[1024];
    for (usize p = 0; p < out.paks.size(); ++p) {
        std::snprintf(path, sizeof(path), "%s/%s", dir, out.paks[p].name);
        if (!platform::writeFileAtomic(path, out.paks[p].bytes.span())) {
            TE_LOG_ERROR("manifest", "Khong ghi duoc '%s'", path);
            return false;
        }
    }
    std::snprintf(path, sizeof(path), "%s/%s.manifest", dir, baseName);
    if (!platform::writeFileAtomic(path, out.manifest.span())) {
        TE_LOG_ERROR("manifest", "Khong ghi duoc '%s'", path);
        return false;
    }
    return true;
}

} // namespace te::resource
