#include "cook_scene.h"

#include "cook_atlas.h"
#include "cook_material.h"
#include "cook_hlod.h"
#include "cook_pvs.h"
#include "cook_skeleton.h"
#include "cook_merge.h"
#include "cook_mesh.h"
#include "cook_texture.h"
#include "cook_cache.h"

#include <te/resource/asset_views.h>

#include <algorithm>
#include <atomic>
#include <thread>

#include <cstdio>
#include <cstring>

namespace te::cook {

std::string hex16(u64 v) {
    char buf[20];
    std::snprintf(buf, sizeof(buf), "%016llx", static_cast<unsigned long long>(v));
    return buf;
}

namespace {

struct TexInfo {
    resource::AssetId id = resource::kInvalidAssetId;
    bool hasAlpha = false;
    f32 coverage = 1.0f;
};

struct StringTable {
    Vector<char> data;
    u32 add(const std::string& s) {
        const u32 off = static_cast<u32>(data.size());
        for (char c : s) {
            data.pushBack(c);
        }
        data.pushBack('\0');
        return off;
    }
};

} // namespace

u32 cookThreadCount(u32 requested) {
    if (requested) return requested;
    const u32 hw = std::thread::hardware_concurrency();
    return hw ? hw : 4u;
}

bool SceneCooker::cook(ImportedScene& scene, resource::PakSetWriter& pak, CookReport& rep) {
    using namespace resource;
    Stopwatch sw;

    // --- 1. giai ma anh (giu RGBA8 de atlas), downscale theo tier ---
    std::vector<DecodedImage> images(scene.images.size());
    for (usize i = 0; i < scene.images.size(); ++i) {
        if (!decodeImage(scene.images[i], images[i])) {
            images[i].width = images[i].height = 0;
            continue;
        }
        ++rep.tex.decoded;
        const u32 w0 = images[i].width, h0 = images[i].height;
        if (!scene.images[i].colorLut) downscaleToFit(images[i], m_opt.maxTexture);
        if (images[i].width != w0 || images[i].height != h0) {
            ++rep.tex.downscaled;
        }
    }
    auto imageOf = [&](i32 idx) -> const DecodedImage* {
        return idx >= 0 && static_cast<usize>(idx) < images.size() && images[static_cast<usize>(idx)].width ? &images[static_cast<usize>(idx)]
                                                                                                            : nullptr;
    };
    // --- 2. phan loai material (ten + alpha texture) ---
    std::vector<MaterialClass> matClass;
    for (const ImportedMaterial& m : scene.materials) {
        const DecodedImage* d = imageOf(m.baseColorImage);
        matClass.push_back(classifyMaterial(m, d ? d->hasAlpha : false, d ? d->alphaCoverage : 1.0f));
    }
    // --- 2b. bang spawn cua zone nay: do nen tren tam giac goc (truoc atlas/merge) ---
    if (m_spawns) {
        for (const SpawnSource& sp : *m_spawns) {
            if (sp.zone != scene.name) continue;
            if (!cookSpawnTable(sp, &scene, &matClass, pak, m_spawnStats)) {
                return false;
            }
            m_spawnZonesDone.push_back(sp.zone);
        }
    }
    // --- 2c. collision + navmesh cua zone (tam giac goc, truoc atlas/merge); scene prefab (co skin) khong can ---
    if ((m_opt.collision || m_opt.navmesh) && scene.skinnedPrimitives == 0 && scene.skins.empty()) {
        PhysicsCookOptions po;
        po.collision = m_opt.collision;
        po.navmesh = m_opt.navmesh;
        po.navCellSize = m_opt.navCell;
        po.agentRadius = m_opt.navAgentRadius;
        po.agentHeight = m_opt.navAgentHeight;
        po.agentMaxClimb = m_opt.navAgentClimb;
        po.agentMaxSlopeDeg = m_opt.navAgentSlope;
        if (!cookZonePhysics(scene, matClass, po, pak, m_physicsStats)) {
            return false;
        }
    }
    // --- 2d. bake anh sang tinh cua zone (bong mat troi + probe SH; tam giac goc, alpha texture goc) ---
    resource::AssetId lightBakeId = resource::kInvalidAssetId;
    if (m_opt.bake && scene.skinnedPrimitives == 0 && scene.skins.empty()) {
        LightBakeOptions lo;
        lo.sunDir = scene.environment.present && lengthSq(scene.environment.header.sunDir) > 1e-6f
                        ? scene.environment.header.sunDir
                        : m_opt.sunDir;
        lo.texelSize = m_opt.bakeTexel;
        lo.maxShadowSize = m_opt.bakeMaxSize;
        lo.probeSpacing = m_opt.probeSpacing;
        lo.probeRays = m_opt.bakeRays;
        lo.threads = m_opt.threads;
        if (!cookZoneLight(scene, matClass, images, lo, pak, m_lightStats, lightBakeId)) {
            return false;
        }
    }
    // --- 3. atlas: gop material cung shader class, remap UV (them anh/material moi vao scene) ---
    if (m_opt.atlas) {
        AtlasOptions ao;
        ao.pageSize = m_opt.atlasSize;
        ao.maxTile = m_opt.maxTexture;
        AtlasStats as;
        buildAtlases(scene, images, matClass, ao, as);
        rep.mesh.atlasPages += as.pages;
        rep.mesh.atlasMaterialsIn += as.materialsIn;
        if (as.pages) {
            TE_LOG_INFO("cooker", "  atlas: %u trang %ux%u <- %u material (%u tile), day %.0f%%, %u primitive remap UV",
                        as.pages, ao.pageSize, ao.pageSize, as.materialsIn, as.tiles,
                        as.pagePixels ? 100.0 * static_cast<f64>(as.tilePixels) / static_cast<f64>(as.pagePixels) : 0.0,
                        as.primitivesRemapped);
        }
    }
    // --- 4. gop mesh tinh cung material theo o ---
    if (m_opt.mergeMaxInstances > 0) {
        MergeOptions mo;
        mo.maxInstances = m_opt.mergeMaxInstances;
        mo.cellSize = m_opt.mergeCell;
        MergeStats ms;
        mergeStaticMeshes(scene, matClass, mo, ms);
        rep.mesh.mergedGroups += ms.groups;
        rep.mesh.mergedInstances += ms.instancesMerged;
        if (ms.groups) {
            TE_LOG_INFO("cooker", "  merge: %u nhom (material x o %.0f) <- %u primitive / %u instance, %llu dinh, %u node rong",
                        ms.groups, static_cast<f64>(mo.cellSize), ms.primitivesMerged, ms.instancesMerged,
                        static_cast<unsigned long long>(ms.verticesMerged), ms.nodesEmptied);
        }
    }
    // --- 4b. chia cell + HLOD (sau merge de nhom merged cung vao o) ---
    CellAssignment cells;
    {
        CellOptions co;
        co.cellSize = m_opt.cellSize;
        co.hlodDistance = m_opt.hlodDistance;
        co.hlodRatio = m_opt.hlodRatio;
        if (m_opt.tier == "low" || m_opt.tier == "mid" || (m_opt.tier == "all" && m_opt.platform != "desktop"))
            co.lightmapError = 0.05f;
        co.hlod = m_opt.hlod;
        co.hlodTexture = m_opt.hlodTexture;
        co.hlodLevels = m_opt.hlodLevels;
        CellStats cs;
        buildCells(scene, images, matClass, co, cells, cs);
        rep.mesh.groupCells += cs.groupCells;
        rep.mesh.groupMeshes += cs.groupMeshes;
        rep.mesh.groupTrianglesOut += cs.groupTrianglesOut;
        if (cs.levels > rep.mesh.hlodLevels) rep.mesh.hlodLevels = cs.levels;
        rep.mesh.hlodAtlasPages += cs.hlodAtlasPages;
        rep.mesh.cells += cs.cells;
        rep.mesh.hlodMeshes += cs.hlodMeshes;
        rep.mesh.hlodInstances += cs.hlodInstances;
        rep.mesh.globalNodes += cs.globalNodes;
        rep.mesh.hlodTrianglesIn += cs.hlodTrianglesIn;
        rep.mesh.hlodTrianglesOut += cs.hlodTrianglesOut;
        if (cs.cells) {
            TE_LOG_INFO("cooker",
                        "  cell %.0f m: %u o, %u node global; HLOD %u proxy <- %u instance, %llu -> %llu tri, atlas %u "
                        "trang %u (%u material)",
                        static_cast<f64>(co.cellSize), cs.cells, cs.globalNodes, cs.hlodMeshes, cs.hlodInstances,
                        static_cast<unsigned long long>(cs.hlodTrianglesIn),
                        static_cast<unsigned long long>(cs.hlodTrianglesOut), cs.hlodAtlasPages, co.hlodAtlasPage,
                        cs.hlodAtlasMaterialsIn);
            if (cs.groupCells) {
                TE_LOG_INFO("cooker", "  HLOD %u muc: %u o nhom, %u proxy nhom, %llu tri", cs.levels, cs.groupCells,
                            cs.groupMeshes, static_cast<unsigned long long>(cs.groupTrianglesOut));
            }
        }
    }
    // --- 4c. PVS theo cell (occluder: tam giac tinh opaque/unlit; chay song song) ---
    std::vector<u8> pvsBits;
    u32 pvsStride = 0;
    if (m_opt.pvs && cells.cells.size() > 1) {
        PvsOptions po;
        po.rays = m_opt.pvsRays;
        po.threads = m_opt.threads;
        PvsStats ps;
        buildPvs(scene, matClass, cells, po, pvsBits, pvsStride, ps);
        rep.mesh.pvsCells += ps.cells;
        rep.mesh.pvsPairs += ps.pairs;
        rep.mesh.pvsVisiblePairs += ps.visiblePairs;
        rep.mesh.pvsTriangles += ps.triangles;
        rep.mesh.pvsMs += ps.ms;
        TE_LOG_INFO("cooker", "  PVS: %u o, %u cap -> %u thay nhau (%.0f%%), %u tam giac chan, %u tia/cap, %.0f ms", ps.cells,
                    ps.pairs, ps.visiblePairs, ps.pairs ? 100.0 * ps.visiblePairs / ps.pairs : 100.0, ps.triangles,
                    po.rays, ps.ms);
    }
    // --- 5. material/anh dang dung (sau atlas/merge, material cu co the khong con prim nao tham chieu) ---
    std::vector<u8> matUsed(scene.materials.size(), 0), imgUsed(scene.images.size(), 0), isDataImage(scene.images.size(), 0);
    for (const ImportedMesh& m : scene.meshes) {
        for (const ImportedPrimitive& p : m.primitives) {
            if (p.material >= 0 && static_cast<usize>(p.material) < matUsed.size()) matUsed[static_cast<usize>(p.material)] = 1;
        }
    }
    for (usize i = 0; i < scene.materials.size(); ++i) {
        if (!matUsed[i]) continue;
        const ImportedMaterial& m = scene.materials[i];
        if (imageOf(m.baseColorImage)) {
            imgUsed[static_cast<usize>(m.baseColorImage)] = 1;
            if (m.splat) isDataImage[static_cast<usize>(m.baseColorImage)] = 1; // control map: linear, khong alpha weight
        }
        for (i32 li : m.splatLayers) {
            if (imageOf(li)) imgUsed[static_cast<usize>(li)] = 1;
        }
        for (i32 ei : {m.lightmapImage, m.lightmapMaskImage, m.glowImage, m.nightLightmapImage, m.nightMaskImage, m.waveAImage,
                       m.waveBImage, m.bedImage, m.waterCubeImage}) {
            if (imageOf(ei)) imgUsed[static_cast<usize>(ei)] = 1;
        }
    }
    for (i32 si : scene.environment.profileSkyImage) {
        if (imageOf(si)) imgUsed[static_cast<usize>(si)] = 1; // panorama troi cua profile (ZoneEnv)
    }
    for (i32 li : scene.environment.profileLutImage) {
        if (imageOf(li)) imgUsed[static_cast<usize>(li)] = 1;
    }
    for (usize i = 0; i < scene.images.size(); ++i) {
        if (scene.images[i].linear) isDataImage[i] = 1; // lightmap/mask/glow/control/nen troi: linear
    }
    // --- 6. texture: dedupe theo hash pixel, mip + ma hoa ---
    std::vector<TexInfo> texInfo(scene.images.size());
    for (usize i = 0; i < scene.images.size(); ++i) {
        const DecodedImage& img = images[i];
        if (!imgUsed[i] || img.width == 0) {
            continue;
        }
        texInfo[i].hasAlpha = img.hasAlpha;
        texInfo[i].coverage = img.alphaCoverage;
        if (AssetId* existing = m_textureByHash.find(img.pixelHash)) {
            texInfo[i].id = *existing;
            continue;
        }
        if (!isPow2(img.width) || !isPow2(img.height)) {
            ++rep.tex.nonPow2;
        }
        if (img.hasAlpha) {
            ++rep.tex.withAlpha;
        }
        Vector<u8> blob;
        TextureEncoder& enc = scene.images[i].raw ? m_rawEncoder : m_texEncoder;
        if (enc.encode(img, /*srgb*/ isDataImage[i] == 0, blob) == 0) {
            ++rep.tex.encodeFailed;
            continue;
        }
        const std::string path = "textures/" + hex16(img.pixelHash);
        const AssetId id = makeAssetId(path.c_str());
        if (!pak.contains(id)) {
            pak.add(path.c_str(), AssetType::Texture, blob.span());
            rep.tex.pixelBytes += blob.size();
            ++rep.tex.unique;
        }
        m_textureByHash.insert(img.pixelHash, id);
        texInfo[i].id = id;
        if (m_opt.verbose) {
            TE_LOG_INFO("cooker", "  tex %-32s %ux%u alpha=%d cov=%.2f", scene.images[i].name.c_str(), img.width,
                        img.height, img.hasAlpha ? 1 : 0, static_cast<double>(img.alphaCoverage));
        }
    }
    images.clear();
    images.shrink_to_fit();

    // --- 7. material (chi material dang dung) ---
    std::vector<AssetId> matIds(scene.materials.size(), kInvalidAssetId);
    for (usize i = 0; i < scene.materials.size(); ++i) {
        if (!matUsed[i]) {
            continue;
        }
        const ImportedMaterial& m = scene.materials[i];
        const TexInfo* ti = m.baseColorImage >= 0 && static_cast<usize>(m.baseColorImage) < texInfo.size() &&
                                    texInfo[static_cast<usize>(m.baseColorImage)].id != kInvalidAssetId
                                ? &texInfo[static_cast<usize>(m.baseColorImage)]
                                : nullptr;
        const MaterialClass& cls = matClass[i];
        Vector<u8> blob;
        AssetId layers[4] = {kInvalidAssetId, kInvalidAssetId, kInvalidAssetId, kInvalidAssetId};
        for (u32 k = 0; k < 4; ++k) {
            const i32 li = m.splatLayers[k];
            if (li >= 0 && static_cast<usize>(li) < texInfo.size()) {
                layers[k] = texInfo[static_cast<usize>(li)].id;
            }
        }
        MaterialExtraTextures extra;
        auto texId = [&](i32 ii) {
            return ii >= 0 && static_cast<usize>(ii) < texInfo.size() ? texInfo[static_cast<usize>(ii)].id : kInvalidAssetId;
        };
        extra.lightmap = texId(m.lightmapImage);
        extra.mask = texId(m.lightmapMaskImage);
        extra.glow = texId(m.glowImage);
        extra.nightLightmap = texId(m.nightLightmapImage);
        extra.nightMask = texId(m.nightMaskImage);
        extra.waveA = texId(m.waveAImage);
        extra.waveB = texId(m.waveBImage);
        extra.bed = texId(m.bedImage);
        extra.waterCube = texId(m.waterCubeImage);
        buildMaterialBlob(m, cls, ti ? ti->id : kInvalidAssetId, layers, ti && ti->hasAlpha && ti->coverage < 0.995f,
                          blob, extra);
        std::string path = "materials/" + scene.name + "/" + m.name;
        AssetId id = makeAssetId(path.c_str());
        // ten trung trong cung file -> them hau to index
        if (pak.contains(id)) {
            path += "#" + std::to_string(i);
            id = makeAssetId(path.c_str());
        }
        pak.add(path.c_str(), AssetType::Material, blob.span());
        matIds[i] = id;
        ++rep.materials;
        ++rep.materialsByTemplate[static_cast<usize>(cls.tmpl)];
        if (m_opt.verbose) {
            TE_LOG_INFO("cooker", "  mat %-32s -> %-11s %s%s", m.name.c_str(), materialTemplateName(cls.tmpl),
                        cls.doubleSided ? "2side " : "", cls.reason);
        }
    }
    // material mac dinh cho primitive khong co material
    const std::string defaultMatPath = "materials/" + scene.name + "/__default";
    const AssetId defaultMatId = makeAssetId(defaultMatPath.c_str());
    {
        ImportedMaterial dm;
        dm.name = "__default";
        MaterialClass cls;
        Vector<u8> blob;
        buildMaterialBlob(dm, cls, kInvalidAssetId, nullptr, false, blob);
        pak.add(defaultMatPath.c_str(), AssetType::Material, blob.span());
    }
    // --- 7b. moi truong zone (ZoneEnv "env/<zone>": profile gio/mua + suong + nen troi; docs/02 §4.10) ---
    AssetId envId = kInvalidAssetId;
    if (scene.environment.present) {
        ZoneEnvHeader eh = scene.environment.header;
        eh.header.type = static_cast<u16>(AssetType::ZoneEnv);
        eh.profileCount = static_cast<u32>(scene.environment.profiles.size());
        eh.profilesOffset = static_cast<u32>(alignUp(sizeof(ZoneEnvHeader), static_cast<usize>(16)));
        eh.header.size = eh.profilesOffset + eh.profileCount * static_cast<u32>(sizeof(ZoneEnvProfile));
        Vector<u8> blob;
        blob.resize(eh.header.size, 0);
        std::memcpy(blob.data(), &eh, sizeof(eh));
        for (usize i = 0; i < scene.environment.profiles.size(); ++i) {
            ZoneEnvProfile p = scene.environment.profiles[i];
            const i32 si = i < scene.environment.profileSkyImage.size() ? scene.environment.profileSkyImage[i] : -1;
            p.sky = si >= 0 && static_cast<usize>(si) < texInfo.size() ? texInfo[static_cast<usize>(si)].id : kInvalidAssetId;
            const i32 li = i < scene.environment.profileLutImage.size() ? scene.environment.profileLutImage[i] : -1;
            if (li >= 0 && static_cast<usize>(li) < texInfo.size()) p.lut = texInfo[static_cast<usize>(li)].id;
            std::memcpy(blob.data() + eh.profilesOffset + i * sizeof(ZoneEnvProfile), &p, sizeof(p));
        }
        const std::string envPath = "env/" + scene.name;
        envId = makeAssetId(envPath.c_str());
        pak.add(envPath.c_str(), AssetType::ZoneEnv, blob.span());
        TE_LOG_INFO("cooker", "  env %s: %u profile, fog mode %.0f d=%.4f, sun (%.2f %.2f %.2f) x%.2f", envPath.c_str(),
                    eh.profileCount, static_cast<double>(eh.fog.x), static_cast<double>(eh.fog.w),
                    static_cast<double>(eh.sunDir.x), static_cast<double>(eh.sunDir.y), static_cast<double>(eh.sunDir.z),
                    static_cast<double>(eh.sunIntensity));
    }

    // --- skeleton (1/skin) + animation: world node de gop bind pose; mesh skinned lay jointPositions cua skin ---
    std::vector<float3x4> world(scene.nodes.size());
    for (usize i = 0; i < scene.nodes.size(); ++i) {
        const ImportedNode& n = scene.nodes[i];
        world[i] = n.parent < 0 ? n.local : world[static_cast<usize>(n.parent)] * n.local;
    }
    std::vector<AssetId> skelIds(scene.skins.size(), kInvalidAssetId);
    std::vector<SkinCookInfo> skinInfo(scene.skins.size());
    std::vector<i32> meshSkin(scene.meshes.size(), -1); // skin cua node dau tien dung mesh
    for (const ImportedNode& n : scene.nodes) {
        if (n.mesh >= 0 && n.skin >= 0 && static_cast<usize>(n.mesh) < meshSkin.size() && meshSkin[static_cast<usize>(n.mesh)] < 0 &&
            static_cast<usize>(n.skin) < scene.skins.size()) {
            meshSkin[static_cast<usize>(n.mesh)] = n.skin;
        }
    }
    for (usize si = 0; si < scene.skins.size(); ++si) {
        bool used = false;
        for (i32 ms : meshSkin) used = used || ms == static_cast<i32>(si);
        if (!used) continue;
        SkeletonCookResult sr;
        if (!cookSkeleton(scene, world, si, sr)) continue;
        skinInfo[si] = std::move(sr.skin);
        AssetId id;
        if (AssetId* existing = m_skeletonByHash.find(sr.contentHash)) {
            id = *existing;
        } else {
            std::string path = "skeletons/" + scene.name + "/" + sr.name;
            id = makeAssetId(path.c_str());
            if (pak.contains(id)) {
                path += "#" + std::to_string(si);
                id = makeAssetId(path.c_str());
            }
            pak.add(path.c_str(), AssetType::Skeleton, sr.blob.span());
            m_skeletonByHash.insert(sr.contentHash, id);
            ++rep.mesh.skeletons;
            if (sr.jointCount > rep.mesh.jointsMax) rep.mesh.jointsMax = sr.jointCount;
            if (m_opt.verbose) {
                TE_LOG_INFO("cooker", "  skeleton %-28s %u joint", sr.name.c_str(), sr.jointCount);
            }
        }
        skelIds[si] = id;
    }
    for (usize ai = 0; ai < scene.animations.size(); ++ai) {
        AnimationCookResult ar;
        if (!cookAnimation(scene, scene.animations[ai], m_opt.animFps, ar)) continue;
        if (m_animationByHash.contains(ar.contentHash)) continue;
        std::string path = "animations/" + scene.name + "/" + ar.name;
        AssetId id = makeAssetId(path.c_str());
        if (pak.contains(id)) {
            path += "#" + std::to_string(ai);
            id = makeAssetId(path.c_str());
        }
        pak.add(path.c_str(), AssetType::Animation, ar.blob.span());
        m_animationByHash.insert(ar.contentHash, id);
        ++rep.mesh.animations;
        rep.mesh.animTracks += ar.trackCount;
        rep.mesh.animFrames += ar.frameCount;
        rep.mesh.animBytes += ar.blob.size();
        if (m_opt.verbose) {
            TE_LOG_INFO("cooker", "  anim %-32s %.2f s, %u track, %u frame, %.1f KB", ar.name.c_str(),
                        static_cast<double>(ar.duration), ar.trackCount, ar.frameCount,
                        static_cast<double>(ar.blob.size()) / 1e3);
        }
    }

    // --- mesh: cook moi primitive, dedupe theo hash blob ---
    struct PrimRef {
        AssetId mesh;
        AssetId material;
        AABB bounds;
        u32 tris;
        bool sky;
        f32 skinRadius;
        bool backdrop; // material lop nen troi (lacmap): SceneRenderableFlag_Backdrop
    };
    // cook song song moi primitive (meshopt + LOD doc lap nhau; cache cook tang dan), roi dedupe + ghi pak tuan tu
    struct PrimJob {
        usize mesh = 0, prim = 0;
        MeshCookResult r;
        bool ok = false, cached = false;
    };
    std::vector<PrimJob> jobs;
    for (usize mi = 0; mi < scene.meshes.size(); ++mi) {
        for (usize pi = 0; pi < scene.meshes[mi].primitives.size(); ++pi) {
            PrimJob j;
            j.mesh = mi;
            j.prim = pi;
            jobs.push_back(std::move(j));
        }
    }
    Stopwatch swMesh;
    {
        std::atomic<usize> next{0};
        auto worker = [&] {
            for (;;) {
                const usize ji = next.fetch_add(1);
                if (ji >= jobs.size()) break;
                PrimJob& job = jobs[ji];
                const ImportedPrimitive& p = scene.meshes[job.mesh].primitives[job.prim];
                const i32 si = meshSkin[job.mesh];
                const SkinCookInfo* jointPos = si >= 0 && !skinInfo[static_cast<usize>(si)].jointRemap.empty()
                                                   ? &skinInfo[static_cast<usize>(si)]
                                                   : nullptr;
                const bool alphaTestMat = p.material >= 0 && static_cast<usize>(p.material) < matClass.size() &&
                                          matClass[static_cast<usize>(p.material)].tmpl == resource::MaterialTemplate::AlphaTest;
                const bool skyMesh = p.material >= 0 && static_cast<usize>(p.material) < matClass.size() &&
                                     matClass[static_cast<usize>(p.material)].sky;
                job.ok = cookMeshCached(m_cache, p, m_opt.lods && !skyMesh, job.r, jointPos,
                                        alphaTestMat ? MeshLodMode::Decimate : MeshLodMode::Simplify, &job.cached);
            }
        };
        const u32 threads = std::min<u32>(cookThreadCount(m_opt.threads), static_cast<u32>(std::max<usize>(jobs.size(), 1)));
        if (threads <= 1) {
            worker();
        } else {
            std::vector<std::thread> pool;
            pool.reserve(threads);
            for (u32 t = 0; t < threads; ++t) pool.emplace_back(worker);
            for (std::thread& th : pool) th.join();
        }
    }
    rep.mesh.meshMs += swMesh.elapsedMs();
    std::vector<std::vector<PrimRef>> meshPrims(scene.meshes.size());
    for (PrimJob& job : jobs) {
        const usize mi = job.mesh;
        const ImportedPrimitive& p = scene.meshes[mi].primitives[job.prim];
        MeshCookResult& r = job.r;
        {
            if (!job.ok) {
                TE_LOG_WARN("cooker", "  mesh '%s': cook that bai", p.debugName.c_str());
                continue;
            }
            if (job.cached) ++rep.mesh.cacheHits;
            ++rep.mesh.primitives;
            if (r.generatedNormals) {
                ++rep.mesh.generatedNormals;
            }
            AssetId id;
            if (AssetId* existing = m_meshByHash.find(r.contentHash)) {
                id = *existing;
            } else {
                const std::string path = "meshes/" + hex16(r.contentHash);
                id = makeAssetId(path.c_str());
                if (!pak.contains(id)) {
                    pak.add(path.c_str(), AssetType::Mesh, r.blob.span());
                    ++rep.mesh.unique;
                    rep.mesh.trianglesLod0 += r.trianglesLod0;
                    rep.mesh.verticesLod0 += r.vertexCount;
                    const MeshView mv = MeshView::parse(r.blob.span());
                    rep.mesh.vertexBytes += mv.vertexData().size();
                    rep.mesh.indexBytes += mv.indexData().size();
                    if (r.lodCount > 1) {
                        ++rep.mesh.withLods;
                    }
                }
                m_meshByHash.insert(r.contentHash, id);
            }
            const AssetId matId = p.material >= 0 && static_cast<usize>(p.material) < matIds.size()
                                      ? matIds[static_cast<usize>(p.material)]
                                      : defaultMatId;
            const bool skyMat = p.material >= 0 && static_cast<usize>(p.material) < matClass.size() &&
                                matClass[static_cast<usize>(p.material)].sky;
            const bool backdropMat = p.material >= 0 && static_cast<usize>(p.material) < scene.materials.size() &&
                                     scene.materials[static_cast<usize>(p.material)].backdrop;
            meshPrims[mi].push_back({id, matId, r.bounds, r.trianglesLod0, skyMat, r.skinRadius, backdropMat});
            if (m_opt.verbose) {
                TE_LOG_INFO("cooker", "  mesh %-32s v=%u tri=%u lod=%u%s", p.debugName.c_str(), r.vertexCount,
                            r.trianglesLod0, r.lodCount, r.generatedNormals ? " (gen normal)" : "");
            }
        }
    }

    // --- scene: node + renderable (world transform tinh o day), sap theo cell: [global][cell0 chi tiet][cell0 hlod]... ---
    StringTable strings;
    strings.add(""); // offset 0 = rong
    Vector<SceneNode> nodes;
    struct Rec {
        SceneRenderable r;
        i32 cell;
        bool hlod;
    };
    std::vector<Rec> recs;
    AABB sceneBounds;
    u32 triangles = 0;
    u32 skyCount = 0;
    constexpr f32 kHugeObjectExtent = 4000.0f; // canh tham chieu ~200 m
    for (usize i = 0; i < scene.nodes.size(); ++i) {
        const ImportedNode& n = scene.nodes[i];
        SceneNode sn;
        sn.local = n.local;
        sn.parent = n.parent < 0 ? kSceneNoParent : static_cast<u32>(n.parent);
        sn.nameOffset = strings.add(n.name);
        nodes.pushBack(sn);
        if (n.mesh >= 0 && static_cast<usize>(n.mesh) < meshPrims.size()) {
            const AssetId skel = n.skin >= 0 && static_cast<usize>(n.skin) < skelIds.size() ? skelIds[static_cast<usize>(n.skin)]
                                                                                             : kInvalidAssetId;
            for (const PrimRef& pr : meshPrims[static_cast<usize>(n.mesh)]) {
                Rec rec;
                SceneRenderable& r = rec.r;
                r.node = static_cast<u32>(i);
                r.mesh = pr.mesh;
                r.material = pr.material;
                r.worldBounds = transform(world[i], pr.bounds);
                r.lightmapST = n.lightmapST;
                if (pr.backdrop) r.flags |= SceneRenderableFlag_Backdrop;
                rec.hlod = i < cells.hlodNodeCell.size() && cells.hlodNodeCell[i] >= 0;
                rec.cell = rec.hlod ? cells.hlodNodeCell[i] : (i < cells.nodeCell.size() ? cells.nodeCell[i] : -1);
                if (skel != kInvalidAssetId) {
                    // skinned (glTF): bo transform node mesh, dinh bind pose trong khong gian goc scene; luon Global
                    r.skeleton = skel;
                    r.flags |= SceneRenderableFlag_Skinned;
                    // bounds = joint o bind pose (khong gian goc scene) +- skinRadius, nhu runtime (jointBounds);
                    // bounds dinh mesh-space sai khi bind pose GLB khac khong gian dinh (NPC tham chieu nam doc Z)
                    const SkinCookInfo& si = skinInfo[static_cast<usize>(n.skin)];
                    if (!si.jointPositions.empty()) {
                        AABB jb;
                        for (const float3& jp : si.jointPositions) jb.expand(jp);
                        const float3 pad{pr.skinRadius, pr.skinRadius, pr.skinRadius};
                        r.worldBounds = AABB(jb.min - pad, jb.max + pad);
                    } else {
                        r.worldBounds = pr.bounds;
                    }
                    rec.cell = -1;
                    rec.hlod = false;
                    ++rep.mesh.skinnedRenderables;
                }
                // Sky/billboard troi (SkyCube scale 50000, MilkyWay/Sun/Moon 5000 trong base tham chieu) hoac object
                // khong lo: khong tinh vao bounds canh de camera/streaming khong bi pha.
                if (pr.sky || maxComponent(r.worldBounds.size()) > kHugeObjectExtent) {
                    r.flags |= SceneRenderableFlag_Sky;
                    rec.cell = -1;
                    rec.hlod = false;
                    ++skyCount;
                } else if (!rec.hlod) {
                    sceneBounds.expand(r.worldBounds);
                }
                if (rec.hlod) {
                    r.flags |= SceneRenderableFlag_Hlod;
                } else {
                    triangles += pr.tris;
                }
                recs.push_back(rec);
            }
        }
    }
    Vector<SceneRenderable> rends;
    Vector<SceneCell> cellTable;
    rends.reserve(recs.size());
    for (const Rec& rec : recs) {
        if (rec.cell < 0) rends.pushBack(rec.r);
    }
    if (cells.cellSize > 0.0f) {
        SceneCell g;
        g.flags = SceneCellFlag_Global;
        g.firstRenderable = 0;
        g.renderableCount = static_cast<u32>(rends.size());
        g.bounds = sceneBounds;
        cellTable.pushBack(g);
        for (usize c = 0; c < cells.cells.size(); ++c) {
            SceneCell sc;
            sc.cx = cells.cells[c].cx;
            sc.cz = cells.cells[c].cz;
            sc.level = cells.cells[c].level;
            sc.parent = cells.cells[c].parent < 0 ? kSceneNoCell : static_cast<u32>(cells.cells[c].parent) + 1u;
            sc.hlodDistance = cells.cells[c].hlodDistance;
            sc.firstRenderable = static_cast<u32>(rends.size());
            for (const Rec& rec : recs) {
                if (rec.cell == static_cast<i32>(c) && !rec.hlod) {
                    rends.pushBack(rec.r);
                    sc.bounds.expand(rec.r.worldBounds);
                }
            }
            sc.renderableCount = static_cast<u32>(rends.size()) - sc.firstRenderable;
            sc.firstHlod = static_cast<u32>(rends.size());
            for (const Rec& rec : recs) {
                if (rec.cell == static_cast<i32>(c) && rec.hlod) {
                    rends.pushBack(rec.r);
                }
            }
            sc.hlodCount = static_cast<u32>(rends.size()) - sc.firstHlod;
            if (sc.hlodCount == 0) sc.hlodDistance = 0.0f; // khong co proxy -> luon chi tiet
            if (!sc.bounds.isValid()) sc.bounds = cells.cells[c].bounds;
            cellTable.pushBack(sc);
        }
    }
    SceneHeader sh;
    sh.header.type = static_cast<u16>(AssetType::Scene);
    sh.lightBake = lightBakeId;
    sh.environment = envId;
    sh.bounds = sceneBounds.isValid() ? sceneBounds : AABB(float3{0, 0, 0}, float3{0, 0, 0});
    sh.nodeCount = static_cast<u32>(nodes.size());
    sh.renderableCount = static_cast<u32>(rends.size());
    sh.triangleCount = triangles;
    sh.cellCount = static_cast<u32>(cellTable.size());
    sh.cellSize = cells.cellSize;
    sh.nodesOffset = static_cast<u32>(alignUp(sizeof(SceneHeader), static_cast<usize>(16)));
    sh.renderablesOffset = alignUp(sh.nodesOffset + static_cast<u32>(nodes.size() * sizeof(SceneNode)), 16u);
    sh.cellsOffset = alignUp(sh.renderablesOffset + static_cast<u32>(rends.size() * sizeof(SceneRenderable)), 16u);
    u32 afterCells = alignUp(sh.cellsOffset + static_cast<u32>(cellTable.size() * sizeof(SceneCell)), 16u);
    if (!pvsBits.empty() && pvsBits.size() == cellTable.size() * static_cast<usize>(pvsStride)) {
        sh.pvsOffset = afterCells;
        sh.pvsStride = pvsStride;
        afterCells = alignUp(afterCells + static_cast<u32>(pvsBits.size()), 16u);
    }
    sh.stringsOffset = afterCells;
    sh.stringsSize = static_cast<u32>(strings.data.size());
    sh.header.size = alignUp(sh.stringsOffset + sh.stringsSize, 16u);
    Vector<u8> blob;
    blob.resize(sh.header.size, 0);
    std::memcpy(blob.data(), &sh, sizeof(sh));
    if (!nodes.empty()) {
        std::memcpy(blob.data() + sh.nodesOffset, nodes.data(), nodes.size() * sizeof(SceneNode));
    }
    if (!rends.empty()) {
        std::memcpy(blob.data() + sh.renderablesOffset, rends.data(), rends.size() * sizeof(SceneRenderable));
    }
    if (!cellTable.empty()) {
        std::memcpy(blob.data() + sh.cellsOffset, cellTable.data(), cellTable.size() * sizeof(SceneCell));
    }
    if (sh.pvsOffset) {
        std::memcpy(blob.data() + sh.pvsOffset, pvsBits.data(), pvsBits.size());
    }
    std::memcpy(blob.data() + sh.stringsOffset, strings.data.data(), strings.data.size());
    const std::string scenePath = "scenes/" + scene.name;
    if (!pak.add(scenePath.c_str(), AssetType::Scene, blob.span())) {
        TE_LOG_ERROR("cooker", "Scene '%s' trung id", scenePath.c_str());
        return false;
    }
    rep.nodes += sh.nodeCount;
    rep.renderables += sh.renderableCount;
    TE_LOG_INFO("cooker", "'%s': %u node, %u renderable (%u sky/khong lo), %u cell, %u tri (LOD0), bounds %.0fx%.0fx%.0f, %.1f ms",
                scene.name.c_str(), sh.nodeCount, sh.renderableCount, skyCount, sh.cellCount, triangles,
                static_cast<double>(sh.bounds.size().x), static_cast<double>(sh.bounds.size().y),
                static_cast<double>(sh.bounds.size().z), sw.elapsedMs());
    return true;
}

} // namespace te::cook
