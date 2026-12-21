#include <doctest/doctest.h>
#include <te/renderer/quality.h>
#include <te/renderer/scene_renderer.h>
#include <te/core/cvar.h>
#include <te/resource/asset_views.h>
#include <te/resource/pak.h>
#include <te/resource/resource.h>
#include <te/rhi/rhi.h>

#include "skin_fixture.h"
#include <te/world/character_assembler.h>

#include <cstdio>
#include <cstring>
#include <thread>

using namespace te;
using namespace te::resource;
using namespace te::rhi;

namespace {

void putHeader(Vector<u8>& b, const void* hdr, usize hdrSize, usize total) {
    b.resize(total);
    std::memset(b.data(), 0, total);
    std::memcpy(b.data(), hdr, hdrSize);
}

Vector<u8> makeTextureBlob(u32 w, u32 h) {
    TextureHeader t;
    t.header.type = static_cast<u16>(AssetType::Texture);
    t.header.flags = TextureFlag_Srgb;
    t.width = static_cast<u16>(w);
    t.height = static_cast<u16>(h);
    t.mipCount = 1;
    t.format = static_cast<u8>(Format::RGBA8_SRGB);
    t.mipOffset[0] = alignUp(static_cast<u32>(sizeof(TextureHeader)), 16u);
    t.mipSize[0] = w * h * 4;
    t.dataSize = t.mipSize[0];
    t.header.size = t.mipOffset[0] + t.mipSize[0];
    Vector<u8> b;
    putHeader(b, &t, sizeof(t), t.header.size);
    for (u32 i = 0; i < t.mipSize[0]; ++i) {
        b[t.mipOffset[0] + i] = static_cast<u8>(i * 7);
    }
    return b;
}

Vector<u8> makeMeshBlob(u32 quads) {
    MeshHeader m;
    m.header.type = static_cast<u16>(AssetType::Mesh);
    m.header.flags = MeshFlag_HasNormal | MeshFlag_HasUv0;
    m.posOffset = float3(0, 0, 0);
    m.posScale = float3(1, 1, 1);
    m.bounds = AABB(float3(-1, -1, -1), float3(1, 1, 1));
    m.vertexCount = quads * 4;
    m.indexCount = quads * 6;
    m.vertexStride = static_cast<u16>(kMeshBaseStride);
    m.lodCount = 1;
    m.vertexDataOffset = alignUp(static_cast<u32>(sizeof(MeshHeader)), 16u);
    m.indexDataOffset = alignUp(m.vertexDataOffset + m.vertexCount * m.vertexStride, 16u);
    m.lods[0].indexOffset = 0;
    m.lods[0].indexCount = m.indexCount;
    m.header.size = alignUp(m.indexDataOffset + m.indexCount * 2u, 16u);
    Vector<u8> b;
    putHeader(b, &m, sizeof(m), m.header.size);
    auto* idx = reinterpret_cast<u16*>(b.data() + m.indexDataOffset);
    for (u32 q = 0; q < quads; ++q) {
        const u16 base = static_cast<u16>(q * 4);
        const u16 tri[6] = {base, static_cast<u16>(base + 1), static_cast<u16>(base + 2),
                            base, static_cast<u16>(base + 2), static_cast<u16>(base + 3)};
        std::memcpy(idx + q * 6, tri, sizeof(tri));
    }
    return b;
}

Vector<u8> makeMaterialBlob(const char* name, MaterialTemplate t, AssetId tex) {
    MaterialHeader m;
    m.header.type = static_cast<u16>(AssetType::Material);
    m.header.size = sizeof(MaterialHeader);
    m.templateId = static_cast<u8>(t);
    m.baseColorTexture = tex;
    std::strncpy(m.name, name, sizeof(m.name) - 1);
    Vector<u8> b;
    putHeader(b, &m, sizeof(m), sizeof(m));
    return b;
}

// 2 node (root + con), 4 renderable: 2 mesh A (mat A co texture, mat B khong), 1 mesh B, 1 mesh thieu.
Vector<u8> makeSceneBlob(AssetId meshA, AssetId meshB, AssetId meshMissing, AssetId matA, AssetId matB) {
    SceneHeader h;
    h.header.type = static_cast<u16>(AssetType::Scene);
    h.bounds = AABB(float3(-10, -1, -10), float3(10, 5, 10));
    h.nodeCount = 2;
    h.renderableCount = 4;
    h.nodesOffset = alignUp(static_cast<u32>(sizeof(SceneHeader)), 16u);
    h.renderablesOffset = h.nodesOffset + h.nodeCount * static_cast<u32>(sizeof(SceneNode));
    h.stringsOffset = h.renderablesOffset + h.renderableCount * static_cast<u32>(sizeof(SceneRenderable));
    const char strings[] = "root\0child";
    h.stringsSize = sizeof(strings);
    h.header.size = h.stringsOffset + h.stringsSize;
    Vector<u8> b;
    putHeader(b, &h, sizeof(h), h.header.size);
    SceneNode nodes[2];
    nodes[0].local = float3x4::identity();
    nodes[1].local = float3x4::identity();
    nodes[1].local.r[0].w = 3.0f;
    nodes[1].parent = 0;
    nodes[1].nameOffset = 5;
    std::memcpy(b.data() + h.nodesOffset, nodes, sizeof(nodes));
    SceneRenderable r[4];
    r[0].node = 0; r[0].mesh = meshA; r[0].material = matA;
    r[1].node = 1; r[1].mesh = meshA; r[1].material = matB;
    r[2].node = 1; r[2].mesh = meshB; r[2].material = matA;
    r[3].node = 0; r[3].mesh = meshMissing; r[3].material = matA;
    for (SceneRenderable& x : r) {
        x.worldBounds = AABB(float3(-1, -1, -1), float3(1, 1, 1));
    }
    std::memcpy(b.data() + h.renderablesOffset, r, sizeof(r));
    std::memcpy(b.data() + h.stringsOffset, strings, sizeof(strings));
    return b;
}


// Scene co bang cell: 1 renderable global (mesh A) + cell 1 tai x=50: 1 chi tiet (mesh A) + 1 proxy HLOD (mesh B),
// hlodDistance 20.
Vector<u8> makeCellSceneBlob(AssetId meshA, AssetId meshB, AssetId matA) {
    SceneHeader h;
    h.header.type = static_cast<u16>(AssetType::Scene);
    h.bounds = AABB(float3(-10, -1, -10), float3(60, 5, 10));
    h.nodeCount = 1;
    h.renderableCount = 3;
    h.cellCount = 2;
    h.cellSize = 64.0f;
    h.nodesOffset = alignUp(static_cast<u32>(sizeof(SceneHeader)), 16u);
    h.renderablesOffset = h.nodesOffset + h.nodeCount * static_cast<u32>(sizeof(SceneNode));
    h.cellsOffset = h.renderablesOffset + h.renderableCount * static_cast<u32>(sizeof(SceneRenderable));
    h.stringsOffset = h.cellsOffset + h.cellCount * static_cast<u32>(sizeof(SceneCell));
    const char strings[] = "root";
    h.stringsSize = sizeof(strings);
    h.header.size = h.stringsOffset + h.stringsSize;
    Vector<u8> b;
    putHeader(b, &h, sizeof(h), h.header.size);
    SceneNode node;
    node.local = float3x4::identity();
    std::memcpy(b.data() + h.nodesOffset, &node, sizeof(node));
    SceneRenderable r[3];
    r[0].node = 0; r[0].mesh = meshA; r[0].material = matA;
    r[0].worldBounds = AABB(float3(-1, -1, -1), float3(1, 1, 1));
    r[1].node = 0; r[1].mesh = meshA; r[1].material = matA;
    r[1].worldBounds = AABB(float3(49, -1, -1), float3(51, 1, 1));
    r[2].node = 0; r[2].mesh = meshB; r[2].material = matA; r[2].flags = SceneRenderableFlag_Hlod;
    r[2].worldBounds = r[1].worldBounds;
    std::memcpy(b.data() + h.renderablesOffset, r, sizeof(r));
    SceneCell cells[2];
    cells[0].bounds = h.bounds;
    cells[0].firstRenderable = 0; cells[0].renderableCount = 1;
    cells[0].flags = SceneCellFlag_Global;
    cells[1].bounds = r[1].worldBounds;
    cells[1].firstRenderable = 1; cells[1].renderableCount = 1;
    cells[1].firstHlod = 2; cells[1].hlodCount = 1;
    cells[1].hlodDistance = 20.0f;
    std::memcpy(b.data() + h.cellsOffset, cells, sizeof(cells));
    std::memcpy(b.data() + h.stringsOffset, strings, sizeof(strings));
    return b;
}

// Luoi n x n cell 64 m quanh goc (khong cell global): moi cell 1 chi tiet (mesh rieng meshes[i], hop 2 m tai tam o) + 1 proxy
// (mesh B), hlodDistance 100. Dung cho ngan sach cell (r.cellBudget) va soak test.
constexpr u32 kGridN = 6;
Vector<u8> makeGridSceneBlob(const AssetId* meshes, AssetId meshB, AssetId matA) {
    const u32 n = kGridN;
    const f32 half = 64.0f * static_cast<f32>(n) * 0.5f;
    SceneHeader h;
    h.header.type = static_cast<u16>(AssetType::Scene);
    h.bounds = AABB(float3(-half, -1, -half), float3(half, 5, half));
    h.nodeCount = 1;
    h.renderableCount = n * n * 2;
    h.cellCount = n * n;
    h.cellSize = 64.0f;
    h.nodesOffset = alignUp(static_cast<u32>(sizeof(SceneHeader)), 16u);
    h.renderablesOffset = h.nodesOffset + h.nodeCount * static_cast<u32>(sizeof(SceneNode));
    h.cellsOffset = h.renderablesOffset + h.renderableCount * static_cast<u32>(sizeof(SceneRenderable));
    h.stringsOffset = h.cellsOffset + h.cellCount * static_cast<u32>(sizeof(SceneCell));
    const char strings[] = "root";
    h.stringsSize = sizeof(strings);
    h.header.size = h.stringsOffset + h.stringsSize;
    Vector<u8> b;
    putHeader(b, &h, sizeof(h), h.header.size);
    SceneNode node;
    node.local = float3x4::identity();
    std::memcpy(b.data() + h.nodesOffset, &node, sizeof(node));
    auto* r = reinterpret_cast<SceneRenderable*>(b.data() + h.renderablesOffset);
    auto* cells = reinterpret_cast<SceneCell*>(b.data() + h.cellsOffset);
    for (u32 iz = 0; iz < n; ++iz) {
        for (u32 ix = 0; ix < n; ++ix) {
            const u32 ci = iz * n + ix;
            const f32 x0 = -half + 64.0f * static_cast<f32>(ix), z0 = -half + 64.0f * static_cast<f32>(iz);
            const float3 c(x0 + 32.0f, 0.0f, z0 + 32.0f);
            SceneRenderable d;
            d.node = 0; d.mesh = meshes[ci]; d.material = matA;
            d.worldBounds = AABB(c - float3(1, 1, 1), c + float3(1, 1, 1));
            SceneRenderable p = d;
            p.mesh = meshB; p.flags = SceneRenderableFlag_Hlod;
            r[ci * 2] = d;
            r[ci * 2 + 1] = p;
            SceneCell cell;
            cell.bounds = AABB(float3(x0, -1, z0), float3(x0 + 64.0f, 5, z0 + 64.0f));
            cell.firstRenderable = ci * 2; cell.renderableCount = 1;
            cell.firstHlod = ci * 2 + 1; cell.hlodCount = 1;
            cell.hlodDistance = 100.0f;
            cell.cx = static_cast<i32>(ix) - static_cast<i32>(n / 2);
            cell.cz = static_cast<i32>(iz) - static_cast<i32>(n / 2);
            cells[ci] = cell;
        }
    }
    std::memcpy(b.data() + h.stringsOffset, strings, sizeof(strings));
    return b;
}
// HLOD 2 muc + PVS: global (mesh A tai goc) + cell c1 (cx 0: chi tiet A tai x=50, proxy B) + cell c2 (cx 1: chi tiet A
// tai x=100, proxy B) + cell nhom g (level 1, cha cua c1, c2, proxy B hop ca hai, hlodDistance 150). PVS: tu c1 khong
// thay c2 (va nguoc lai); nhom = OR con -> thay tu ca hai.
Vector<u8> makeHlod2SceneBlob(AssetId meshA, AssetId meshB, AssetId matA) {
    SceneHeader h;
    h.header.type = static_cast<u16>(AssetType::Scene);
    h.bounds = AABB(float3(-10, -1, -10), float3(110, 5, 10));
    h.nodeCount = 1;
    h.renderableCount = 6;
    h.cellCount = 4;
    h.cellSize = 64.0f;
    h.nodesOffset = alignUp(static_cast<u32>(sizeof(SceneHeader)), 16u);
    h.renderablesOffset = h.nodesOffset + h.nodeCount * static_cast<u32>(sizeof(SceneNode));
    h.cellsOffset = h.renderablesOffset + h.renderableCount * static_cast<u32>(sizeof(SceneRenderable));
    h.pvsOffset = h.cellsOffset + h.cellCount * static_cast<u32>(sizeof(SceneCell));
    h.pvsStride = 4;
    h.stringsOffset = h.pvsOffset + h.cellCount * h.pvsStride;
    const char strings[] = "root";
    h.stringsSize = sizeof(strings);
    h.header.size = h.stringsOffset + h.stringsSize;
    Vector<u8> b;
    putHeader(b, &h, sizeof(h), h.header.size);
    SceneNode node;
    node.local = float3x4::identity();
    std::memcpy(b.data() + h.nodesOffset, &node, sizeof(node));
    SceneRenderable r[6];
    for (SceneRenderable& x : r) { x.node = 0; x.mesh = meshA; x.material = matA; }
    r[0].worldBounds = AABB(float3(-1, -1, -1), float3(1, 1, 1));
    r[1].worldBounds = AABB(float3(49, -1, -1), float3(51, 1, 1));
    r[2].mesh = meshB; r[2].flags = SceneRenderableFlag_Hlod; r[2].worldBounds = r[1].worldBounds;
    r[3].worldBounds = AABB(float3(99, -1, -1), float3(101, 1, 1));
    r[4].mesh = meshB; r[4].flags = SceneRenderableFlag_Hlod; r[4].worldBounds = r[3].worldBounds;
    r[5].mesh = meshB; r[5].flags = SceneRenderableFlag_Hlod; r[5].worldBounds = AABB(float3(49, -1, -1), float3(101, 1, 1));
    std::memcpy(b.data() + h.renderablesOffset, r, sizeof(r));
    SceneCell cells[4];
    cells[0].bounds = h.bounds;
    cells[0].firstRenderable = 0; cells[0].renderableCount = 1;
    cells[0].flags = SceneCellFlag_Global;
    cells[1].bounds = r[1].worldBounds;
    cells[1].firstRenderable = 1; cells[1].renderableCount = 1;
    cells[1].firstHlod = 2; cells[1].hlodCount = 1;
    cells[1].hlodDistance = 20.0f; cells[1].cx = 0; cells[1].cz = 0; cells[1].parent = 3;
    cells[2].bounds = r[3].worldBounds;
    cells[2].firstRenderable = 3; cells[2].renderableCount = 1;
    cells[2].firstHlod = 4; cells[2].hlodCount = 1;
    cells[2].hlodDistance = 20.0f; cells[2].cx = 1; cells[2].cz = 0; cells[2].parent = 3;
    cells[3].bounds = r[5].worldBounds;
    cells[3].firstHlod = 5; cells[3].hlodCount = 1;
    cells[3].hlodDistance = 150.0f; cells[3].level = 1; cells[3].cx = 0; cells[3].cz = 0;
    std::memcpy(b.data() + h.cellsOffset, cells, sizeof(cells));
    // PVS: hang i bit j. Global: thay het. c1: global, c1, g. c2: global, c2, g. g: khong dung.
    u8 pvs[16] = {};
    pvs[0 * 4] = 0x0F;
    pvs[1 * 4] = 0x01 | 0x02 | 0x08;
    pvs[2 * 4] = 0x01 | 0x04 | 0x08;
    pvs[3 * 4] = 0x0F;
    std::memcpy(b.data() + h.pvsOffset, pvs, sizeof(pvs));
    std::memcpy(b.data() + h.stringsOffset, strings, sizeof(strings));
    return b;
}

// 2 record cung material B (khong texture): mesh A tai goc, mesh B tai x=50 (de thu uu tien nap theo khoang cach).
Vector<u8> makePrioSceneBlob(AssetId meshA, AssetId meshB, AssetId matB) {
    SceneHeader h;
    h.header.type = static_cast<u16>(AssetType::Scene);
    h.bounds = AABB(float3(-10, -1, -10), float3(60, 5, 10));
    h.nodeCount = 1;
    h.renderableCount = 2;
    h.nodesOffset = alignUp(static_cast<u32>(sizeof(SceneHeader)), 16u);
    h.renderablesOffset = h.nodesOffset + h.nodeCount * static_cast<u32>(sizeof(SceneNode));
    h.stringsOffset = h.renderablesOffset + h.renderableCount * static_cast<u32>(sizeof(SceneRenderable));
    const char strings[] = "root";
    h.stringsSize = sizeof(strings);
    h.header.size = h.stringsOffset + h.stringsSize;
    Vector<u8> b;
    putHeader(b, &h, sizeof(h), h.header.size);
    SceneNode node;
    node.local = float3x4::identity();
    std::memcpy(b.data() + h.nodesOffset, &node, sizeof(node));
    SceneRenderable r[2];
    r[0].node = 0; r[0].mesh = meshA; r[0].material = matB;
    r[0].worldBounds = AABB(float3(-1, -1, -1), float3(1, 1, 1));
    r[1].node = 0; r[1].mesh = meshB; r[1].material = matB;
    r[1].worldBounds = AABB(float3(49, -1, -1), float3(51, 1, 1));
    std::memcpy(b.data() + h.renderablesOffset, r, sizeof(r));
    std::memcpy(b.data() + h.stringsOffset, strings, sizeof(strings));
    return b;
}

// Scene skinned: 1 renderable mesh skin + skeleton k (bind pose, Global).
Vector<u8> makeSkinSceneBlob(AssetId mesh, AssetId mat, AssetId skel) {
    SceneHeader h;
    h.header.type = static_cast<u16>(AssetType::Scene);
    h.bounds = AABB(float3(-1, 0, -1), float3(1, 2, 1));
    h.nodeCount = 1;
    h.renderableCount = 1;
    h.nodesOffset = alignUp(static_cast<u32>(sizeof(SceneHeader)), 16u);
    h.renderablesOffset = h.nodesOffset + h.nodeCount * static_cast<u32>(sizeof(SceneNode));
    h.stringsOffset = h.renderablesOffset + h.renderableCount * static_cast<u32>(sizeof(SceneRenderable));
    const char strings[] = "root";
    h.stringsSize = sizeof(strings);
    h.header.size = h.stringsOffset + h.stringsSize;
    Vector<u8> b;
    putHeader(b, &h, sizeof(h), h.header.size);
    SceneNode node;
    node.local = float3x4::identity();
    node.local.r[0].w = 100.0f; // transform node mesh phai bi bo qua (glTF skinned)
    std::memcpy(b.data() + h.nodesOffset, &node, sizeof(node));
    SceneRenderable r;
    r.node = 0;
    r.mesh = mesh;
    r.material = mat;
    r.skeleton = skel;
    r.flags = SceneRenderableFlag_Skinned;
    r.worldBounds = h.bounds;
    std::memcpy(b.data() + h.renderablesOffset, &r, sizeof(r));
    std::memcpy(b.data() + h.stringsOffset, strings, sizeof(strings));
    return b;
}

struct Fixture {
    Vector<u8> pakBytes;
    Device* dev = nullptr;
    TextureHandle depth;

    // meshAQuads / texSize: bien the de thu hot-reload (doi noi dung mesh a / texture t).
    static void buildPak(PakWriter& w, u32 meshAQuads = 2, u32 texSize = 8) {
        w.setSourceClass(SourceClass::Production);
        const AssetId tex = makeAssetId("textures/t");
        REQUIRE(w.add("textures/t", AssetType::Texture, makeTextureBlob(texSize, texSize).span()));
        REQUIRE(w.add("meshes/a", AssetType::Mesh, makeMeshBlob(meshAQuads).span()));
        REQUIRE(w.add("meshes/b", AssetType::Mesh, makeMeshBlob(5).span()));
        REQUIRE(w.add("materials/a", AssetType::Material, makeMaterialBlob("a", MaterialTemplate::Opaque, tex).span()));
        REQUIRE(w.add("materials/b", AssetType::Material,
                      makeMaterialBlob("b", MaterialTemplate::AlphaTest, kInvalidAssetId).span()));
        REQUIRE(w.add("scenes/s", AssetType::Scene,
                      makeSceneBlob(makeAssetId("meshes/a"), makeAssetId("meshes/b"), makeAssetId("meshes/missing"),
                                    makeAssetId("materials/a"), makeAssetId("materials/b"))
                          .span()));
        REQUIRE(w.add("scenes/cells", AssetType::Scene,
                      makeCellSceneBlob(makeAssetId("meshes/a"), makeAssetId("meshes/b"), makeAssetId("materials/a"))
                          .span()));
        REQUIRE(w.add("scenes/hlod2", AssetType::Scene,
                      makeHlod2SceneBlob(makeAssetId("meshes/a"), makeAssetId("meshes/b"), makeAssetId("materials/a"))
                          .span()));
        REQUIRE(w.add("scenes/prio", AssetType::Scene,
                      makePrioSceneBlob(makeAssetId("meshes/a"), makeAssetId("meshes/b"), makeAssetId("materials/b"))
                          .span()));
        {
            AssetId gm[kGridN * kGridN];
            for (u32 i = 0; i < kGridN * kGridN; ++i) {
                char name[32];
                std::snprintf(name, sizeof(name), "meshes/g%u", i);
                gm[i] = makeAssetId(name);
                REQUIRE(w.add(name, AssetType::Mesh, makeMeshBlob(8 + i % 5).span()));
            }
            REQUIRE(w.add("scenes/grid", AssetType::Scene, makeGridSceneBlob(gm, makeAssetId("meshes/b"), makeAssetId("materials/a")).span()));
        }
        REQUIRE(w.add("skeletons/k", AssetType::Skeleton, skinfix::makeSkeletonBlob().span()));
        REQUIRE(w.add("animations/spin", AssetType::Animation, skinfix::makeClipBlob().span()));
        REQUIRE(w.add("meshes/skin", AssetType::Mesh, skinfix::makeSkinnedMeshBlob(2).span()));
        REQUIRE(w.add("scenes/skin", AssetType::Scene,
                      makeSkinSceneBlob(makeAssetId("meshes/skin"), makeAssetId("materials/b"), makeAssetId("skeletons/k"))
                          .span()));
    }
    Fixture() {
        PakWriter w;
        buildPak(w);
        REQUIRE(w.build(pakBytes));
        DeviceDesc dd;
        dd.backend = Backend::Null;
        dev = createDevice(dd);
        REQUIRE(dev);
        TextureDesc td;
        td.format = Format::D32_FLOAT;
        td.width = td.height = 64;
        td.usage = TextureUsage::DepthStencil | TextureUsage::Transient;
        depth = dev->createTexture(td);
    }
    ~Fixture() {
        dev->destroyTexture(depth);
        destroyDevice(dev);
    }
    void renderFrame(renderer::SceneRenderer& r) { renderFrameAt(r, float3(0, 2, 12), float3(0, 0, 0)); }
    void renderFrameAt(renderer::SceneRenderer& r, const float3& eye, const float3& at, f32 timeSec = 0.0f) {
        REQUIRE(dev->beginFrame());
        renderer::SceneRenderTarget rt;
        rt.color = dev->swapchainTexture();
        rt.depth = depth;
        rt.width = rt.height = 64;
        rt.preRotation = float4x4::identity();
        renderer::SceneCamera cam;
        cam.view = float4x4::lookAt(eye, at, float3(0, 1, 0));
        cam.proj = float4x4::perspectiveReverseZInfinite(radians(60.0f), 1.0f, 0.1f);
        cam.position = eye;
        r.render(rt, cam, r.defaultLighting(), timeSec);
        dev->endFrame();
    }
    static void checkLoaded(const renderer::SceneRenderStats& s) {
        CHECK(s.renderables == 3); // 1 renderable thieu mesh bi bo
        CHECK(s.meshes == 2);
        CHECK(s.materials == 2);
        CHECK(s.textures == 1);
        CHECK(s.loadTotal == 6); // mesh a, b, missing + mat a, b + tex
        CHECK(s.loadDone == 6);
        CHECK(s.loadFailed == 1);
    }
};

} // namespace

TEST_CASE("renderer: nap scene dong bo va async (null device)") {
    Fixture f;
    renderer::SceneRendererConfig cfg;
    cfg.framesInFlight = 2;

    SUBCASE("dong bo, khong job") {
        ResourceSystem res;
        ResourceConfig rc;
        REQUIRE(res.init(rc));
        REQUIRE(res.mountPakFromMemory(f.pakBytes.span()) == 0);
        renderer::SceneRenderer r;
        REQUIRE(r.init(f.dev, &res, cfg));
        REQUIRE(r.loadScene(makeAssetId("scenes/s")));
        CHECK(r.isSceneReady());
        Fixture::checkLoaded(r.stats());
        CHECK(r.sceneBounds().max.x == doctest::Approx(10.0f));
        f.renderFrame(r);
        CHECK(r.stats().visible == 3);
        CHECK(r.stats().drawCalls == 3); // (meshA,matA) (meshA,matB) (meshB,matA)
        CHECK(!r.loadScene(makeAssetId("scenes/khong_co")));
        CHECK(!r.hasScene());
        r.shutdown();
        res.shutdown();
    }
    SUBCASE("async, ngan sach 1 byte/frame -> nhieu frame, renderable hien dan") {
        JobSystem jobs;
        JobSystem::Config jc;
        jc.workerCount = 2;
        REQUIRE(jobs.init(jc));
        ResourceSystem res;
        ResourceConfig rc;
        rc.jobs = &jobs;
        REQUIRE(res.init(rc));
        REQUIRE(res.mountPakFromMemory(f.pakBytes.span()) == 0);
        renderer::SceneRenderer r;
        cfg.uploadBudgetBytesPerFrame = 1;
        cfg.maxLoadsInFlight = 2;
        REQUIRE(r.init(f.dev, &res, cfg));
        REQUIRE(r.requestScene(makeAssetId("scenes/s")));
        CHECK(r.hasScene());
        CHECK(r.sceneBounds().max.x == doctest::Approx(10.0f)); // bounds co ngay
        u32 frames = 0;
        for (; frames < 100000 && !r.isSceneReady(); ++frames) {
            f.renderFrame(r); // render() goi update()
            CHECK(r.stats().renderables <= 3);
            if (!r.isSceneReady()) {
                std::this_thread::yield();
            }
        }
        REQUIRE(r.isSceneReady());
        Fixture::checkLoaded(r.stats());
        CHECK(r.stats().loadFrames >= 3); // moi frame 1 muc GPU (2 mesh + 1 texture)
        CHECK(res.asyncInFlight() == 0);
        f.renderFrame(r);
        CHECK(r.stats().drawCalls == 3);

        // Cache GPU: unloadScene khong xoa (ngan sach 0) -> moi muc ve 0 ref; nap lai = ref tu cache, khong doc pak
        const u64 resident = r.stats().gpuVertexBytes + r.stats().gpuIndexBytes + r.stats().gpuTextureBytes;
        CHECK(resident > 0);
        r.unloadScene();
        CHECK(!r.hasScene());
        CHECK(r.stats().renderables == 0);
        CHECK(r.stats().meshes == 2);
        // 0 ref truc tiep = mesh (texture van bi material 0 ref giu; chi xoa duoc sau material)
        const u64 unusedDirect = resident - r.stats().gpuTextureBytes;
        CHECK(r.stats().gpuUnusedBytes == unusedDirect);
        const u32 asyncBefore = res.stats().asyncRequests;
        const renderer::SceneHandle h1 = r.addScene(makeAssetId("scenes/s"));
        REQUIRE(h1.isValid());
        r.waitScene();
        CHECK(r.isSceneReady(h1));
        CHECK(r.stats().renderables == 3);
        CHECK(r.stats().loadTotal == 0);
        CHECK(r.stats().gpuUnusedBytes == 0);
        CHECK(res.stats().asyncRequests == asyncBefore); // khong doc lai pak
        // scene thu 2 dung chung tai nguyen
        const renderer::SceneHandle h2 = r.addScene(makeAssetId("scenes/s"));
        REQUIRE(h2.isValid());
        CHECK(!(h1 == h2));
        r.waitScene();
        CHECK(r.sceneCount() == 2);
        CHECK(r.stats().renderables == 6);
        CHECK(r.stats().meshes == 2);
        CHECK(r.stats().textures == 1);
        f.renderFrame(r);
        CHECK(r.stats().drawCalls == 3); // instancing qua 2 scene
        r.removeScene(h1);
        CHECK(!r.isSceneReady(h1));
        CHECK(r.isSceneReady(h2));
        CHECK(r.stats().renderables == 3);
        CHECK(r.stats().gpuUnusedBytes == 0); // h2 con giu
        r.removeScene(h2);
        CHECK(r.stats().gpuUnusedBytes == unusedDirect);
        r.trim();
        CHECK(r.stats().meshes == 0);
        CHECK(r.stats().textures == 0);
        CHECK(r.stats().materials == 0);
        CHECK(r.stats().evictions == 5);
        CHECK(r.stats().gpuVertexBytes + r.stats().gpuIndexBytes + r.stats().gpuTextureBytes == 0);
        CHECK(r.stats().gpuUnusedBytes == 0);

        // nap lai khi dang bay: unloadScene huy yeu cau an toan, khong de lai gi
        REQUIRE(r.requestScene(makeAssetId("scenes/s")));
        r.unloadScene();
        CHECK(!r.hasScene());
        res.waitLoads();
        CHECK(res.asyncInFlight() == 0);
        // waitScene hoan tat dong bo tren pipeline async (cache rong -> nap lanh)
        REQUIRE(r.requestScene(makeAssetId("scenes/s")));
        r.waitScene();
        CHECK(r.stats().renderables == 3);
        CHECK(r.stats().meshes == 2);
        CHECK(r.stats().textures == 1);
        CHECK(r.stats().materials == 2);
        CHECK(r.stats().loadTotal == 5); // mesh thieu da nho la that bai -> khong yeu cau lai
        CHECK(r.stats().loadDone == 5);
        r.shutdown();
        res.shutdown();
        jobs.shutdown();
    }
    SUBCASE("ngan sach GPU: dang dung khong xoa, go scene -> LRU xoa den duoi ngan sach") {
        ResourceSystem res;
        ResourceConfig rc;
        REQUIRE(res.init(rc));
        REQUIRE(res.mountPakFromMemory(f.pakBytes.span()) == 0);
        renderer::SceneRenderer r;
        cfg.gpuBudgetBytes = 1; // moi thu deu vuot
        REQUIRE(r.init(f.dev, &res, cfg));
        REQUIRE(r.loadScene(makeAssetId("scenes/s")));
        Fixture::checkLoaded(r.stats()); // dang dung -> giu nguyen du vuot ngan sach
        CHECK(r.stats().evictions == 0);
        r.unloadScene();
        CHECK(r.stats().meshes == 0);
        CHECK(r.stats().textures == 0);
        CHECK(r.stats().evictions == 5);
        // ngan sach vua du texture: go scene -> xoa mesh cu nhat truoc (FIFO theo luc ve 0 ref)
        REQUIRE(r.loadScene(makeAssetId("scenes/s")));
        const u64 texBytes = r.stats().gpuTextureBytes;
        const u64 all = texBytes + r.stats().gpuVertexBytes + r.stats().gpuIndexBytes;
        r.shutdown();
        cfg.gpuBudgetBytes = all - 1; // can xoa it nhat 1 muc
        renderer::SceneRenderer r2;
        REQUIRE(r2.init(f.dev, &res, cfg));
        REQUIRE(r2.loadScene(makeAssetId("scenes/s")));
        r2.unloadScene();
        CHECK(r2.stats().evictions >= 1);
        CHECK(r2.stats().gpuVertexBytes + r2.stats().gpuIndexBytes + r2.stats().gpuTextureBytes <= all - 1);
        CHECK(r2.stats().meshes + r2.stats().textures > 0); // khong xoa het
        r2.shutdown();
        res.shutdown();
    }
}

TEST_CASE("renderer: cell/HLOD - xa ve proxy, gan nap chi tiet, ra xa tha (null device)") {
    Fixture f;
    ResourceSystem res;
    ResourceConfig rc;
    REQUIRE(res.init(rc));
    REQUIRE(res.mountPakFromMemory(f.pakBytes.span()) == 0);
    renderer::SceneRenderer r;
    renderer::SceneRendererConfig cfg;
    cfg.framesInFlight = 2;
    auto settle = [&](const float3& eye, const float3& at) {
        for (int i = 0; i < 8; ++i) {
            f.renderFrameAt(r, eye, at);
        }
    };
    SUBCASE("hlod bat") {
        REQUIRE(r.init(f.dev, &res, cfg));
        REQUIRE(r.loadScene(makeAssetId("scenes/cells")));
        // chua co camera: chi global + proxy (mesh A, mesh B); chi tiet cell chua nap
        CHECK(r.stats().renderables == 2);
        CHECK(r.stats().meshes == 2);
        // camera xa cell (d ~ 39 > 20): proxy ve, chi tiet khong nap
        settle(float3(50, 2, 40), float3(50, 0, 0));
        CHECK(r.stats().cells == 1);
        CHECK(r.stats().cellsDetail == 0);
        CHECK(r.stats().cellsVisible == 1);
        CHECK(r.stats().hlodVisible == 1);
        CHECK(r.stats().renderables == 2);
        CHECK(r.stats().visible == 1); // chi proxy (global o x=0 ngoai frustum)
        const u32 loadsFar = r.stats().loadTotal;
        // vao gan (d ~ 7 < 20): nap chi tiet, proxy an
        settle(float3(50, 2, 8), float3(50, 0, 0));
        CHECK(r.stats().cellsDetail == 1);
        CHECK(r.stats().cellsLoading == 0);
        CHECK(r.stats().hlodVisible == 0);
        CHECK(r.stats().renderables == 3);
        CHECK(r.stats().visible == 1); // chi tiet thay proxy
        CHECK(r.stats().loadTotal == loadsFar); // mesh A da co trong cache -> khong tai lai
        CHECK(r.stats().meshes == 2);
        // ra xa qua hysteresis (20 * 1.15 = 23 < d ~ 39): tha chi tiet, proxy ve lai; mesh A van con (global dung)
        settle(float3(50, 2, 40), float3(50, 0, 0));
        CHECK(r.stats().cellsDetail == 0);
        CHECK(r.stats().hlodVisible == 1);
        CHECK(r.stats().renderables == 2);
        CHECK(r.stats().meshes == 2);
        CHECK(r.stats().evictions == 0);
        r.unloadScene();
        CHECK(r.stats().renderables == 0);
        f.renderFrame(r);
        CHECK(r.stats().cells == 0);
        r.shutdown();
    }
    SUBCASE("hlod tat: luon chi tiet, proxy khong ve") {
        cfg.hlod = false;
        REQUIRE(r.init(f.dev, &res, cfg));
        REQUIRE(r.loadScene(makeAssetId("scenes/cells")));
        CHECK(r.stats().renderables == 2); // global + chi tiet, proxy bo
        settle(float3(50, 2, 40), float3(50, 0, 0));
        CHECK(r.stats().cells == 0);
        CHECK(r.stats().hlodVisible == 0);
        CHECK(r.stats().visible == 1);
        r.shutdown();
    }
    res.shutdown();
}

TEST_CASE("renderer: HLOD 2 muc + PVS - xa ve proxy nhom che con, gan chi tiet, PVS loai o khong thay (null device)") {
    Fixture f;
    ResourceSystem res;
    ResourceConfig rc;
    REQUIRE(res.init(rc));
    REQUIRE(res.mountPakFromMemory(f.pakBytes.span()) == 0);
    renderer::SceneRenderer r;
    renderer::SceneRendererConfig cfg;
    cfg.framesInFlight = 2;
    auto settle = [&](const float3& eye, const float3& at) {
        for (int i = 0; i < 8; ++i) {
            f.renderFrameAt(r, eye, at);
        }
    };
    REQUIRE(r.init(f.dev, &res, cfg));
    REQUIRE(r.loadScene(makeAssetId("scenes/hlod2")));
    // chua camera: global + 3 proxy (c1, c2, nhom) giu san; chua chi tiet cell
    CHECK(r.stats().renderables == 4);
    CHECK(r.stats().meshes == 2);
    // rat xa (z=300 > 150): nhom proxyMode -> che c1, c2: proxy con tha, chi ve proxy nhom
    settle(float3(75, 2, 300), float3(75, 0, 0));
    CHECK(r.stats().cellGroups == 1);
    CHECK(r.stats().cellsCovered == 2);
    CHECK(r.stats().hlodVisible == 1);
    CHECK(r.stats().renderables == 2); // global + proxy nhom
    CHECK(r.stats().cellsDetail == 0);
    CHECK(r.stats().cellsPvsCulled == 0); // camera ngoai luoi (cz 4) -> khong PVS
    // trung binh (z=55 < 150, camera x=75 trong o cx 1 = c2): nhom het proxyMode -> proxy con nap lai; ca 2 cell trong
    // frustum (goc ~24 do) nhung PVS: c1 khong thay tu c2 -> chi proxy c2
    settle(float3(75, 2, 55), float3(75, 0, 0));
    CHECK(r.stats().cellsCovered == 0);
    CHECK(r.stats().cellsDetail == 0);  // d ~ 60 > 20
    CHECK(r.stats().renderables == 4);  // global + 3 proxy
    CHECK(r.stats().cellsPvsCulled == 1);
    CHECK(r.stats().hlodVisible == 1);
    // sang o cx 0 (x=50): camera trong c1 -> c2 bi loai, proxy c1 thay
    settle(float3(50, 2, 55), float3(50, 0, 0));
    CHECK(r.stats().cellsPvsCulled == 1);
    CHECK(r.stats().hlodVisible == 1);
    // gan c1 (z=8, trong o cx 0): chi tiet c1 nap, proxy c1 an; c2 bi PVS loai (khong ve) nhung lan can -> van duoc nap
    settle(float3(50, 2, 8), float3(50, 0, 0));
    CHECK(r.stats().cellsDetail == 1);
    CHECK(r.stats().cellsLoading == 0);
    CHECK(r.stats().hlodVisible == 0);
    CHECK(r.stats().cellsPvsCulled == 1);
    CHECK(r.stats().renderables == 5); // global + chi tiet c1 + 3 proxy
    // bay len cao (y=100) trong o cx 0: khong ap PVS -> c2 proxy ve
    settle(float3(50, 100, 8), float3(50, 0, 0));
    CHECK(r.stats().cellsPvsCulled == 0);
    // tat PVS: luon thay
    r.unloadScene();
    r.shutdown();
    cfg.pvs = false;
    REQUIRE(r.init(f.dev, &res, cfg));
    REQUIRE(r.loadScene(makeAssetId("scenes/hlod2")));
    settle(float3(75, 2, 55), float3(75, 0, 0));
    CHECK(r.stats().cellsPvsCulled == 0);
    CHECK(r.stats().hlodVisible == 2);
    r.shutdown();
    res.shutdown();
}

TEST_CASE("renderer: uu tien nap theo khoang cach camera (null device)") {
    Fixture f;
    ResourceSystem res;
    ResourceConfig rc;
    REQUIRE(res.init(rc));
    REQUIRE(res.mountPakFromMemory(f.pakBytes.span()) == 0);
    renderer::SceneRenderer r;
    renderer::SceneRendererConfig cfg;
    cfg.framesInFlight = 2;
    cfg.uploadBudgetBytesPerFrame = 1; // 1 muc GPU / frame -> thu tu tao lo ra
    cfg.loadNearDistance = 20.0f;
    // camera gan record 1 (mesh B tai x=50), nhin ve no; record 0 (mesh A, goc) xa va ngoai frustum
    const float3 eye(50, 2, 8), at(50, 0, 0);
    SUBCASE("uu tien bat: mesh gan tao truoc, vat gan san sang som") {
        REQUIRE(r.init(f.dev, &res, cfg));
        REQUIRE(r.requestScene(makeAssetId("scenes/prio")));
        f.renderFrameAt(r, eye, at); // frame 1: requestLoad (khong job -> xong ngay), blob lay o frame sau
        f.renderFrameAt(r, eye, at); // frame 2: tao 1 mesh theo uu tien -> mesh B
        CHECK(r.stats().meshes == 1);
        CHECK(r.stats().renderables == 1);
        CHECK(r.stats().visible == 1); // record gan da hien
        CHECK(r.stats().loadNearReady);
        f.renderFrameAt(r, eye, at);
        CHECK(r.stats().meshes == 2);
        CHECK(r.stats().renderables == 2);
        r.shutdown();
    }
    SUBCASE("FIFO: mesh A (yeu cau truoc) tao truoc, vat gan cho") {
        cfg.loadPriorityByDistance = false;
        REQUIRE(r.init(f.dev, &res, cfg));
        REQUIRE(r.requestScene(makeAssetId("scenes/prio")));
        f.renderFrameAt(r, eye, at);
        f.renderFrameAt(r, eye, at);
        CHECK(r.stats().meshes == 1);
        CHECK(r.stats().renderables == 1);
        CHECK(r.stats().visible == 0); // record 0 o goc, ngoai man hinh
        CHECK(!r.stats().loadNearReady);
        f.renderFrameAt(r, eye, at);
        CHECK(r.stats().renderables == 2);
        CHECK(r.stats().loadNearReady);
        r.shutdown();
    }
    res.shutdown();
}

#if defined(TE_ENABLE_HOTRELOAD)
TEST_CASE("renderer: hot-reload - mesh doi nap lai scene giu handle, texture doi keo theo material (null device)") {
    Fixture f;
    const char* path = "te_test_hot_renderer.pak";
    {
        PakWriter w;
        Fixture::buildPak(w);
        REQUIRE(w.writeFile(path));
    }
    ResourceSystem res;
    ResourceConfig rc;
    REQUIRE(res.init(rc));
    REQUIRE(res.mountPak(path) == 0);
    renderer::SceneRenderer r;
    renderer::SceneRendererConfig cfg;
    REQUIRE(r.init(f.dev, &res, cfg));
    const renderer::SceneHandle h = r.addScene(makeAssetId("scenes/s"));
    REQUIRE(h.isValid());
    r.waitScene();
    f.renderFrame(r);
    Fixture::checkLoaded(r.stats());
    const u32 evictions0 = r.stats().evictions;

    // 1) mesh a doi -> scene nap lai (cung handle), mesh cu bi xoa, mesh moi tao
    {
        PakWriter w;
        Fixture::buildPak(w, 4, 8);
        REQUIRE(w.writeFile(path));
    }
    REQUIRE(res.reloadPak(0));
    CHECK(res.changesSince(0).size() == 1);
    f.renderFrame(r); // update(): applyAssetChanges -> reloadScene
    CHECK(r.stats().hotAssets == 1);
    CHECK(r.stats().hotScenes == 1);
    CHECK(r.stats().hotEvictions == 1);
    CHECK(r.isSceneReady(h) == false);
    CHECK(r.sceneId(h) == makeAssetId("scenes/s")); // handle con song
    r.waitScene();
    f.renderFrame(r);
    CHECK(r.isSceneReady(h));
    CHECK(r.stats().renderables == 3);
    CHECK(r.stats().meshes == 2);
    CHECK(r.stats().materials == 2);
    CHECK(r.stats().textures == 1);
    CHECK(r.stats().evictions == evictions0 + 1);
    CHECK(r.stats().loadTotal == 6 + 1); // nap lai chi yeu cau mesh a (ban moi); mesh b con cache, mesh missing da danh dau that bai
    // 2) texture t doi -> material a (dung t) cung bi bo, scene nap lai
    {
        PakWriter w;
        Fixture::buildPak(w, 4, 16);
        REQUIRE(w.writeFile(path));
    }
    REQUIRE(res.reloadPak(0));
    f.renderFrame(r);
    CHECK(r.stats().hotAssets == 2);
    CHECK(r.stats().hotScenes == 2);
    CHECK(r.stats().hotEvictions == 3); // mesh a (lan 1) + material a + texture t
    r.waitScene();
    f.renderFrame(r);
    CHECK(r.isSceneReady(h));
    CHECK(r.stats().renderables == 3);
    CHECK(r.stats().textures == 1);
    CHECK(r.stats().materials == 2);
    CHECK(r.stats().evictions == evictions0 + 3);
    // 3) khong doi gi -> khong lam gi
    f.renderFrame(r);
    CHECK(r.stats().hotScenes == 2);
    r.shutdown();
    res.shutdown();
    std::remove(path);
}
#endif

TEST_CASE("renderer: addScene(id, root) - node, bounds va skin doi theo root; anim LOD theo khoang cach (null device)") {
    Fixture f;
    ResourceSystem res;
    ResourceConfig rc;
    REQUIRE(res.init(rc));
    REQUIRE(res.mountPakFromMemory(f.pakBytes.span()) == 0);
    renderer::SceneRenderer r;
    renderer::SceneRendererConfig cfg;
    cfg.framesInFlight = 2;
    cfg.animLodDistance = 20.0f;
    cfg.animLodInterval = 2;
    cfg.animFreezeDistance = 60.0f;
    REQUIRE(r.init(f.dev, &res, cfg));
    // scene tinh dat tai x = 100: bounds doi theo, camera nhin goc khong thay, nhin x = 100 thay
    const float3x4 rootS = float3x4::trs(float3(100, 0, 0), quat::identity(), float3(1, 1, 1));
    const renderer::SceneHandle hs = r.addScene(makeAssetId("scenes/s"), rootS);
    REQUIRE(hs.isValid());
    r.waitScene();
    CHECK(r.sceneBounds(hs).min.x == doctest::Approx(90.0f));
    CHECK(r.sceneBounds(hs).max.x == doctest::Approx(110.0f));
    f.renderFrameAt(r, float3(0, 2, 12), float3(0, 0, 0), 0.0f);
    const renderer::SceneRenderStats& s = r.stats();
    CHECK(s.renderables == 3);
    CHECK(s.visible == 0);
    f.renderFrameAt(r, float3(100, 2, 12), float3(100, 0, 0), 0.0f);
    CHECK(s.visible == 3);
    // setSceneRoot: doi scene ve x = -100 (xoay 90 do) -> bounds tinh lai tu local bounds (khong troi), PVS huy
    const float3x4 rootS2 = float3x4::trs(float3(-100, 0, 0), quat::fromAxisAngle(float3::unitY(), radians(90.0f)),
                                          float3(1, 1, 1));
    REQUIRE(r.setSceneRoot(hs, rootS2));
    CHECK(r.sceneRoot(hs).r[0].w == doctest::Approx(-100.0f));
    CHECK(r.sceneBounds(hs).min.x == doctest::Approx(-110.0f));
    CHECK(r.sceneBounds(hs).max.x == doctest::Approx(-90.0f));
    f.renderFrameAt(r, float3(100, 2, 12), float3(100, 0, 0), 0.0f);
    CHECK(s.visible == 0);
    f.renderFrameAt(r, float3(-100, 2, 12), float3(-100, 0, 0), 0.0f);
    CHECK(s.visible == 3);
    // doi qua lai 50 lan roi ve lai rootS: bounds van dung (khong tich luy sai so)
    for (u32 i = 0; i < 50; ++i) r.setSceneRoot(hs, (i & 1) ? rootS2 : rootS);
    REQUIRE(r.setSceneRoot(hs, rootS));
    CHECK(r.sceneBounds(hs).min.x == doctest::Approx(90.0f));
    CHECK(r.sceneBounds(hs).max.x == doctest::Approx(110.0f));
    CHECK_FALSE(r.setSceneRoot(renderer::SceneHandle{}, rootS));
    r.removeScene(hs);
    // scene skinned dat tai x = -50, xoay 90 do: skin world = root -> bounds joint quanh x = -50
    const float3x4 rootK = float3x4::trs(float3(-50, 0, 0), quat::fromAxisAngle(float3::unitY(), radians(90.0f)),
                                         float3(1, 1, 1));
    const renderer::SceneHandle hk = r.addScene(makeAssetId("scenes/skin"), rootK);
    REQUIRE(hk.isValid());
    r.waitScene();
    r.playAnimation(hk, makeAssetId("animations/spin"), true, 1.0f, 0.0f);
    f32 t = 0.0f;
    for (u32 i = 0; i < 20 && s.animations == 0; ++i) {
        t += 0.05f;
        f.renderFrameAt(r, float3(-50, 1, 8), float3(-50, 1, 0), t);
    }
    CHECK(s.skins == 1);
    CHECK(s.skinsAnimated == 1);
    CHECK(s.visible == 1);
    f.renderFrameAt(r, float3(0, 1, 8), float3(0, 1, 0), t += 0.05f); // nhin goc: skin o x = -50 ngoai frustum
    CHECK(s.visible == 0);
    // setSceneRoot skin ve goc -> skin world = root, nhin goc thay
    REQUIRE(r.setSceneRoot(hk, float3x4::identity()));
    f.renderFrameAt(r, float3(0, 1, 8), float3(0, 1, 0), t += 0.05f);
    CHECK(s.visible == 1);
    REQUIRE(r.setSceneRoot(hk, rootK));
    f.renderFrameAt(r, float3(0, 1, 8), float3(0, 1, 0), t += 0.05f);
    CHECK(s.visible == 0);
    // anim LOD: camera cach 30 m (> 20) -> cu 2 frame lay mau 1 lan; cach 100 m (> 60) -> dung han
    u32 sampled = 0, lod = 0;
    for (u32 i = 0; i < 4; ++i) {
        f.renderFrameAt(r, float3(-50, 1, 30), float3(-50, 1, 0), t += 0.05f);
        sampled += s.skinsAnimated;
        lod += s.skinsLod;
    }
    CHECK(sampled == 2);
    CHECK(lod == 2);
    f.renderFrameAt(r, float3(-50, 1, 100), float3(-50, 1, 0), t += 0.05f);
    CHECK(s.skinsAnimated == 0);
    CHECK(s.skinsFrozen == 1);
    CHECK(s.skinnedDraws == 1); // van ve voi pose cu
    r.removeScene(hk);
    r.shutdown();
    res.shutdown();
}

TEST_CASE("renderer: crowd shares poses and packs different phases into one instanced draw") {
    Fixture f;
    ResourceSystem res;
    REQUIRE(res.init({}));
    REQUIRE(res.mountPakFromMemory(f.pakBytes.span()) == 0);
    renderer::SceneRenderer r;
    renderer::SceneRendererConfig cfg;
    cfg.framesInFlight = 2;
    REQUIRE(r.init(f.dev, &res, cfg));
    const auto id = makeAssetId("scenes/skin");
    const auto clip = makeAssetId("animations/spin");
    for (u32 i = 0; i < 6; ++i) {
        auto root = float3x4::identity();
        root.r[0].w = i == 5 ? 100.0f : 0.25f * static_cast<f32>(i);
        const auto h = r.addScene(id, root);
        REQUIRE(h.isValid());
        r.playAnimation(h, clip, true, i == 2 ? 0.5f : 1.0f, 0.0f);
    }
    r.waitScene();
    f.renderFrameAt(r, float3(0, 1, 8), float3(0, 1, 0), 0.0f);
    f.renderFrameAt(r, float3(0, 1, 8), float3(0, 1, 0), 0.1f);
    const auto& s = r.stats();
    CHECK(s.actors == 6);
    CHECK(s.actorsDrawn == 5);
    CHECK(s.actorsCulled == 1);
    CHECK(s.actorsHidden == 0);
    CHECK(s.actorsDropped == 0);
    CHECK(s.skinnedDraws == 1);
    CHECK(s.sharedPoses >= 3);
    CHECK(s.palettes == 2);
    CHECK(s.paletteBytes == 4 * sizeof(float3x4));
    r.shutdown();
    res.shutdown();
}

TEST_CASE("renderer: modular actor with shared pose, socket swap, failure fallback and teardown") {
    Fixture f;
    ResourceSystem res;
    REQUIRE(res.init({}));
    REQUIRE(res.mountPakFromMemory(f.pakBytes.span()) == 0);
    renderer::SceneRenderer r;
    renderer::SceneRendererConfig cfg;
    cfg.framesInFlight = 2;
    REQUIRE(r.init(f.dev, &res, cfg));
    const auto id = makeAssetId("scenes/skin");
    const auto h = r.addScene(id);
    REQUIRE(h.isValid());
    world::CharacterAssembler actor;
    using Slot = world::PartSlot;
    REQUIRE(actor.init(r, res, h));
    animation::PosePlan p;
    p.base = makeAssetId("animations/spin");
    p.phase = 1;
    REQUIRE(r.setPosePlan(h, p));
    world::Equipment item;
    item.scene = id;
    REQUIRE(actor.equip(Slot::Hair, item));
    item.scene = makeAssetId("scenes/cells");
    item.socket = fnv1a64("child");
    REQUIRE(actor.equip(Slot::Weapon, item));
    auto pump = [&] {
        actor.tick();
        r.waitScene();
        f.renderFrame(r);
        actor.tick();
    };
    pump();
    pump();
    CHECK(actor.failures() == 0);
    CHECK_FALSE(actor.pending(Slot::Hair));
    CHECK(r.partReady(actor.equipped(Slot::Hair)));
    const auto weapon = actor.equipped(Slot::Weapon);
    REQUIRE(weapon.isValid());
    CHECK(approxEqual(r.sceneRoot(weapon).translation(), float3(-1, 0, 0), 0.001f));
    CHECK(r.stats().skinsAnimated == 1);
    p.phase = 0;
    p.action = p.base;
    p.actionPhase = 1;
    p.maskRoot = fnv1a64("child");
    REQUIRE(r.setPosePlan(h, p));
    pump();
    CHECK(approxEqual(r.sceneRoot(weapon).translation(), float3(0, 1, 0), 0.001f));
    r.setSceneVisible(h, false);
    REQUIRE(actor.equip(Slot::Accessory, item));
    pump();
    pump();
    CHECK(actor.pending(Slot::Accessory));
    CHECK(actor.failures() == 0);
    r.setSceneVisible(h, true);
    pump();
    CHECK(r.partReady(actor.equipped(Slot::Accessory)));
    item.socket = fnv1a64("missing");
    REQUIRE(actor.equip(Slot::Weapon, item));
    pump();
    CHECK(actor.failures() == 1);
    CHECK(actor.equipped(Slot::Weapon) == weapon);
    item.scene = makeAssetId("scenes/missing");
    CHECK_FALSE(actor.equip(Slot::Weapon, item));
    CHECK(actor.equipped(Slot::Weapon) == weapon);
    item.socket = 0;
    item.scene = id;
    for (int i = 0; i < 24; ++i) {
        REQUIRE(actor.equip(Slot::Hair, item));
        actor.tick();
        if (i % 2) REQUIRE(actor.equip(Slot::Hair, {}));
        pump();
        CHECK(r.stats().skins <= 2);
    }
    r.removeScene(h);
    REQUIRE(r.addScene(id).isValid()); // reuse slot, older generation must detach
    actor.tick();
    CHECK_FALSE(r.sceneId(weapon));
    actor.shutdown();
    r.shutdown();
    CHECK(res.asyncInFlight() == 0);
    res.shutdown();
}

TEST_CASE("renderer: skinning - skeleton + clip async, skin instance theo (scene, node), go scene tha het (null device)") {
    Fixture f;
    ResourceSystem res;
    ResourceConfig rc;
    REQUIRE(res.init(rc));
    REQUIRE(res.mountPakFromMemory(f.pakBytes.span()) == 0);
    renderer::SceneRenderer r;
    renderer::SceneRendererConfig cfg;
    cfg.framesInFlight = 2;
    REQUIRE(r.init(f.dev, &res, cfg));
    const renderer::SceneHandle h = r.addScene(makeAssetId("scenes/skin"));
    REQUIRE(h.isValid());
    r.waitScene();
    f.renderFrameAt(r, float3(0, 1, 8), float3(0, 1, 0), 0.0f);
    REQUIRE(r.isSceneReady(h));
    const renderer::SceneRenderStats& s = r.stats();
    CHECK(s.renderables == 1);
    CHECK(s.skins == 1);
    CHECK(s.skeletons == 1);
    CHECK(s.animations == 0);
    CHECK(s.skinsAnimated == 0);
    CHECK(s.visible == 1); // transform node (x = 100) bi bo qua: bind pose tai goc van trong frustum
    CHECK(s.drawCalls == 1);
    CHECK(s.skinnedDraws == 1);
    CHECK(s.loadTotal == 3); // mesh skin + material b + skeleton k

    // phat clip: nap async, roi moi frame lay mau
    r.playAnimation(h, makeAssetId("animations/spin"), /*loop*/ false, 1.0f, 0.0f);
    f32 t = 0.0f;
    for (u32 i = 0; i < 20 && s.animations == 0; ++i) {
        t += 0.05f;
        f.renderFrameAt(r, float3(0, 1, 8), float3(0, 1, 0), t);
    }
    CHECK(s.animations == 1);
    CHECK(s.loadTotal == 4);
    CHECK(s.skinsAnimated == 1);
    CHECK(s.skinnedDraws == 1);
    // t >= 1 s: goc xoay 90 do -> joint con tai x = -1; camera nhin x = -1 tu gan: van thay; camera lech xa sang x = +6
    // chi thay hop bind (neu bounds khong cap nhat) -> bounds theo joint phai ra ngoai frustum hep
    for (u32 i = 0; i < 12; ++i) {
        t += 0.1f;
        f.renderFrameAt(r, float3(0, 1, 8), float3(0, 1, 0), t);
    }
    CHECK(s.skinsAnimated == 1);
    CHECK(s.visible == 1);
    // doi ve bind pose voi blend 0.25 s -> van ve, khong con clip
    r.playAnimation(h, kInvalidAssetId, true, 1.0f, 0.25f);
    for (u32 i = 0; i < 5; ++i) {
        t += 0.1f;
        f.renderFrameAt(r, float3(0, 1, 8), float3(0, 1, 0), t);
    }
    CHECK(s.skinsAnimated == 0);
    CHECK(s.skinnedDraws == 1);
    CHECK(s.animations == 1); // clip 0 ref nam LRU
    r.trim(0);
    CHECK(s.animations == 0);
    CHECK(s.skeletons == 1); // scene con giu

    // go scene -> skin instance mat, skeleton ve LRU
    r.removeScene(h);
    f.renderFrameAt(r, float3(0, 1, 8), float3(0, 1, 0), t);
    CHECK(s.skins == 0);
    CHECK(s.renderables == 0);
    CHECK(s.skinnedDraws == 0);
    r.trim(0);
    CHECK(s.skeletons == 0);
    r.shutdown();
    res.shutdown();
}

TEST_CASE("renderer: ngan sach cell theo tier (r.cellBudget) - giu N cell gan nhat, con lai ve proxy (null device)") {
    Fixture f;
    ResourceSystem res;
    ResourceConfig rc;
    REQUIRE(res.init(rc));
    REQUIRE(res.mountPakFromMemory(f.pakBytes.span()) == 0);
    CVar* cvBudget = CVarRegistry::find("r.cellBudget");
    REQUIRE(cvBudget != nullptr);
    const i32 budget0 = cvBudget->asInt();
    renderer::SceneRenderer r;
    renderer::SceneRendererConfig cfg;
    cfg.framesInFlight = 2;
    REQUIRE(r.init(f.dev, &res, cfg));
    REQUIRE(r.loadScene(makeAssetId("scenes/grid")));
    auto settle = [&]() {
        for (int i = 0; i < 8; ++i) f.renderFrameAt(r, float3(0, 2, 0), float3(10, 0, 0));
    };
    // khong gioi han: moi cell co hop cach goc < 100 m -> 16 (4 o goc d=0, 8 o d=64, 4 o cheo d=90.5)
    cvBudget->setInt(0);
    settle();
    CHECK(r.stats().cells == kGridN * kGridN);
    CHECK(r.stats().cellsDetail == 16);
    CHECK(r.stats().cellsBudgetCut == 0);
    const u32 meshesAll = r.stats().meshes;
    // Low 3x3: 9 cell gan nhat chi tiet, 7 cell bi cat ve proxy; chi tiet da nap van nam trong cache (0 ref)
    cvBudget->setInt(9);
    settle();
    CHECK(r.stats().cellsDetail == 9);
    // cat moi frame: 7 cell dau, sau do 4 o cheo (d 90.5 > 100/1.15) o lai proxy theo hysteresis -> con 3 o d=64 bi cat lai
    CHECK(r.stats().cellsBudgetCut == 3);
    CHECK(r.stats().hlodVisible >= 7);
    CHECK(r.stats().meshes == meshesAll);
    cvBudget->setInt(4);
    settle();
    CHECK(r.stats().cellsDetail == 4);
    CHECK(r.stats().cellsBudgetCut == 8); // 12 cell ngoai ngan sach: 4 o cheo giu proxy, 8 o d=0/64 bi cat lai moi frame
    // preset tier: Low -> 9, High -> 25 (va cac CVar tier khac); tra lai gia tri cu sau test
    CVar* cvMsaa = CVarRegistry::find("r.msaa");
    REQUIRE(cvMsaa != nullptr);
    const i32 msaa0 = cvMsaa->asInt();
    CVar* cvHlod = CVarRegistry::find("r.hlodScale");
    CVar* cvView = CVarRegistry::find("r.viewDistance");
    REQUIRE(cvHlod != nullptr);
    REQUIRE(cvView != nullptr);
    CHECK(renderer::applyQualityTier(renderer::QualityTier::Low) > 0);
    CHECK(cvBudget->asInt() == 9);
    CHECK(cvMsaa->asInt() == 1);
    CHECK(cvHlod->asFloat() == doctest::Approx(0.5f));   // Low: HLOD o nua khoang cach (100 m -> 50 m)
    CHECK(cvView->asFloat() == doctest::Approx(220.0f)); // Low: cat vat xa 220 m
    settle();
    CHECK(r.stats().cellsDetail == 4); // hlodScale 0.5: chi 4 cell quanh goc (0,0) trong 50 m con chi tiet
    cvHlod->setFloat(1.0f);
    settle();
    CHECK(r.stats().cellsDetail == 9); // het HLOD som -> dung ngan sach 9
    renderer::applyQualityTier(renderer::QualityTier::High);
    CHECK(cvBudget->asInt() == 25);
    CHECK(cvMsaa->asInt() == 4);
    CHECK(cvHlod->asFloat() == doctest::Approx(1.0f));
    CHECK(cvView->asFloat() == doctest::Approx(0.0f));
    renderer::QualityTier t;
    CHECK(renderer::parseQualityTier("MID", t));
    CHECK(t == renderer::QualityTier::Mid);
    CHECK(!renderer::parseQualityTier("ultra", t));
    rhi::DeviceCaps caps;
    caps.backend = rhi::Backend::Vulkan;
    CHECK(renderer::suggestQualityTier(3732212ull * 1024ull, caps) == renderer::QualityTier::Low); // Redmi Note 11 (4 GB)
    CHECK(renderer::suggestQualityTier(6ull << 30, caps) == renderer::QualityTier::Mid);
    CHECK(renderer::suggestQualityTier(8ull << 30, caps) == renderer::QualityTier::High);
    caps.backend = rhi::Backend::Gles3;
    CHECK(renderer::suggestQualityTier(8ull << 30, caps) == renderer::QualityTier::Low);
    cvMsaa->setInt(msaa0);
    cvBudget->setInt(budget0);
    r.shutdown();
    res.shutdown();
}

TEST_CASE("renderer: soak - camera di vong quanh luoi cell 3 vong, bo nhap/GPU khong tang sau vong dau (null device)") {
    Fixture f;
    ResourceSystem res;
    ResourceConfig rc;
    REQUIRE(res.init(rc));
    REQUIRE(res.mountPakFromMemory(f.pakBytes.span()) == 0);
    CVar* cvBudget = CVarRegistry::find("r.cellBudget");
    REQUIRE(cvBudget != nullptr);
    const i32 budget0 = cvBudget->asInt();
    cvBudget->setInt(9);
    renderer::SceneRenderer r;
    renderer::SceneRendererConfig cfg;
    cfg.framesInFlight = 2;
    cfg.gpuBudgetBytes = 24 * 1024; // ~ 12-16 mesh cell -> LRU phai xoa khi di vong
    REQUIRE(r.init(f.dev, &res, cfg));
    REQUIRE(r.loadScene(makeAssetId("scenes/grid")));
    const u32 framesPerLap = 360;
    i64 memEnd[3] = {};
    u64 gpuEnd[3] = {};
    u32 evictEnd[3] = {};
    u32 maxMeshes = 0, maxDetail = 0;
    for (u32 lap = 0; lap < 3; ++lap) {
        for (u32 i = 0; i < framesPerLap; ++i) {
            const f32 a = static_cast<f32>(i) * (2.0f * kPi / static_cast<f32>(framesPerLap));
            const float3 eye(110.0f * std::cos(a), 2.0f, 110.0f * std::sin(a));
            f.renderFrameAt(r, eye, float3(0, 0, 0), static_cast<f32>(lap * framesPerLap + i) / 60.0f);
            const renderer::SceneRenderStats& s = r.stats();
            CHECK(s.cellsDetail <= 9);
            if (s.meshes > maxMeshes) maxMeshes = s.meshes;
            if (s.cellsDetail > maxDetail) maxDetail = s.cellsDetail;
        }
        memEnd[lap] = memStats().totalBytes.load();
        const renderer::SceneRenderStats& s = r.stats();
        gpuEnd[lap] = s.gpuVertexBytes + s.gpuIndexBytes + s.gpuTextureBytes;
        evictEnd[lap] = s.evictions;
    }
    MESSAGE("soak: heap ", memEnd[0], " / ", memEnd[1], " / ", memEnd[2], " B | GPU ", gpuEnd[0], " / ", gpuEnd[1], " / ", gpuEnd[2],
            " B | evict ", evictEnd[0], " / ", evictEnd[1], " / ", evictEnd[2], " | mesh toi da ", maxMeshes, " | chi tiet toi da ", maxDetail);
    CHECK(maxDetail == 9);
    CHECK(evictEnd[2] > evictEnd[1]); // LRU hoat dong moi vong
    CHECK(gpuEnd[2] <= cfg.gpuBudgetBytes + 4096); // trong ngan sach (+1 muc dang dung co the vuot)
    CHECK(gpuEnd[2] <= gpuEnd[1] + 4096);
    CHECK(memEnd[2] <= memEnd[1] + 16 * 1024); // khong ro ri theo vong (scratch da on dinh sau vong 1)
    cvBudget->setInt(budget0);
    r.shutdown();
    res.shutdown();
}
