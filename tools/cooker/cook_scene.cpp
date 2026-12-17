#include "cook_scene.h"

#include "cook_material.h"
#include "cook_mesh.h"
#include "cook_texture.h"

#include <te/resource/asset_views.h>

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

bool SceneCooker::cook(const ImportedScene& scene, resource::PakWriter& pak, CookReport& rep) {
    using namespace resource;
    Stopwatch sw;

    // --- texture: giai ma, dedupe theo hash pixel, downscale, mip ---
    // Anh du lieu (control map splat): ma hoa linear, khong alpha weight; con lai la mau sRGB.
    std::vector<u8> isDataImage(scene.images.size(), 0);
    for (const ImportedMaterial& m : scene.materials) {
        if (m.splat && m.baseColorImage >= 0 && static_cast<usize>(m.baseColorImage) < isDataImage.size()) {
            isDataImage[static_cast<usize>(m.baseColorImage)] = 1;
        }
    }
    std::vector<TexInfo> texInfo(scene.images.size());
    for (usize i = 0; i < scene.images.size(); ++i) {
        DecodedImage img;
        if (!decodeImage(scene.images[i], img)) {
            continue;
        }
        ++rep.tex.decoded;
        texInfo[i].hasAlpha = img.hasAlpha;
        texInfo[i].coverage = img.alphaCoverage;
        if (AssetId* existing = m_textureByHash.find(img.pixelHash)) {
            texInfo[i].id = *existing;
            continue;
        }
        const u32 w0 = img.width, h0 = img.height;
        downscaleToFit(img, m_opt.maxTexture);
        if (img.width != w0 || img.height != h0) {
            ++rep.tex.downscaled;
        }
        if (!isPow2(img.width) || !isPow2(img.height)) {
            ++rep.tex.nonPow2;
        }
        if (img.hasAlpha) {
            ++rep.tex.withAlpha;
        }
        Vector<u8> blob;
        if (m_texEncoder.encode(img, /*srgb*/ isDataImage[i] == 0, blob) == 0) {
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
            TE_LOG_INFO("cooker", "  tex %-32s %ux%u -> %ux%u alpha=%d cov=%.2f", scene.images[i].name.c_str(), w0,
                        h0, img.width, img.height, img.hasAlpha ? 1 : 0, static_cast<double>(img.alphaCoverage));
        }
    }

    // --- material ---
    std::vector<AssetId> matIds(scene.materials.size(), kInvalidAssetId);
    std::vector<MaterialClass> matClass(scene.materials.size());
    for (usize i = 0; i < scene.materials.size(); ++i) {
        const ImportedMaterial& m = scene.materials[i];
        const TexInfo* ti = m.baseColorImage >= 0 && static_cast<usize>(m.baseColorImage) < texInfo.size()
                                ? &texInfo[static_cast<usize>(m.baseColorImage)]
                                : nullptr;
        const MaterialClass cls = classifyMaterial(m, ti ? ti->hasAlpha : false, ti ? ti->coverage : 1.0f);
        matClass[i] = cls;
        Vector<u8> blob;
        AssetId layers[4] = {kInvalidAssetId, kInvalidAssetId, kInvalidAssetId, kInvalidAssetId};
        for (u32 k = 0; k < 4; ++k) {
            const i32 li = m.splatLayers[k];
            if (li >= 0 && static_cast<usize>(li) < texInfo.size()) {
                layers[k] = texInfo[static_cast<usize>(li)].id;
            }
        }
        buildMaterialBlob(m, cls, ti ? ti->id : kInvalidAssetId, layers, ti && ti->hasAlpha && ti->coverage < 0.995f,
                          blob);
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

    // --- mesh: cook moi primitive, dedupe theo hash blob ---
    struct PrimRef {
        AssetId mesh;
        AssetId material;
        AABB bounds;
        u32 tris;
        bool sky;
    };
    std::vector<std::vector<PrimRef>> meshPrims(scene.meshes.size());
    for (usize mi = 0; mi < scene.meshes.size(); ++mi) {
        const ImportedMesh& m = scene.meshes[mi];
        for (const ImportedPrimitive& p : m.primitives) {
            MeshCookResult r;
            if (!cookMesh(p, m_opt.lods, r)) {
                TE_LOG_WARN("cooker", "  mesh '%s': cook that bai", p.debugName.c_str());
                continue;
            }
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
            meshPrims[mi].push_back({id, matId, r.bounds, r.trianglesLod0, skyMat});
            if (m_opt.verbose) {
                TE_LOG_INFO("cooker", "  mesh %-32s v=%u tri=%u lod=%u%s", p.debugName.c_str(), r.vertexCount,
                            r.trianglesLod0, r.lodCount, r.generatedNormals ? " (gen normal)" : "");
            }
        }
    }

    // --- scene: node + renderable (world transform tinh o day) ---
    StringTable strings;
    strings.add(""); // offset 0 = rong
    Vector<SceneNode> nodes;
    Vector<SceneRenderable> rends;
    std::vector<float3x4> world(scene.nodes.size());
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
        world[i] = n.parent < 0 ? n.local : world[static_cast<usize>(n.parent)] * n.local;
        if (n.mesh >= 0 && static_cast<usize>(n.mesh) < meshPrims.size()) {
            for (const PrimRef& pr : meshPrims[static_cast<usize>(n.mesh)]) {
                SceneRenderable r;
                r.node = static_cast<u32>(i);
                r.mesh = pr.mesh;
                r.material = pr.material;
                r.worldBounds = transform(world[i], pr.bounds);
                // Sky/billboard troi (SkyCube scale 50000, MilkyWay/Sun/Moon 5000 trong base tham chieu) hoac object
                // khong lo: khong tinh vao bounds canh de camera/streaming khong bi pha.
                if (pr.sky || maxComponent(r.worldBounds.size()) > kHugeObjectExtent) {
                    r.flags |= SceneRenderableFlag_Sky;
                    ++skyCount;
                } else {
                    sceneBounds.expand(r.worldBounds);
                }
                rends.pushBack(r);
                triangles += pr.tris;
            }
        }
    }
    SceneHeader sh;
    sh.header.type = static_cast<u16>(AssetType::Scene);
    sh.bounds = sceneBounds.isValid() ? sceneBounds : AABB(float3{0, 0, 0}, float3{0, 0, 0});
    sh.nodeCount = static_cast<u32>(nodes.size());
    sh.renderableCount = static_cast<u32>(rends.size());
    sh.triangleCount = triangles;
    sh.nodesOffset = static_cast<u32>(alignUp(sizeof(SceneHeader), static_cast<usize>(16)));
    sh.renderablesOffset = alignUp(sh.nodesOffset + static_cast<u32>(nodes.size() * sizeof(SceneNode)), 16u);
    sh.stringsOffset = alignUp(sh.renderablesOffset + static_cast<u32>(rends.size() * sizeof(SceneRenderable)), 16u);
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
    std::memcpy(blob.data() + sh.stringsOffset, strings.data.data(), strings.data.size());
    const std::string scenePath = "scenes/" + scene.name;
    if (!pak.add(scenePath.c_str(), AssetType::Scene, blob.span())) {
        TE_LOG_ERROR("cooker", "Scene '%s' trung id", scenePath.c_str());
        return false;
    }
    rep.nodes += sh.nodeCount;
    rep.renderables += sh.renderableCount;
    TE_LOG_INFO("cooker", "'%s': %u node, %u renderable (%u sky/khong lo), %u tri (LOD0), bounds %.0fx%.0fx%.0f, %.1f ms",
                scene.name.c_str(), sh.nodeCount, sh.renderableCount, skyCount, triangles,
                static_cast<double>(sh.bounds.size().x), static_cast<double>(sh.bounds.size().y),
                static_cast<double>(sh.bounds.size().z), sw.elapsedMs());
    return true;
}

} // namespace te::cook
