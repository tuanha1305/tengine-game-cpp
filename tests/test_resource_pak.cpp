#include <doctest/doctest.h>
#include <te/resource/asset_views.h>
#include <te/resource/manifest.h>
#include <te/resource/pak.h>
#include <te/resource/resource.h>
#include <te/resource/vertex_packing.h>

#include <cmath>
#include <filesystem>
#include <cstdio>
#include <cstring>
#include <thread>

using namespace te;
using namespace te::resource;

namespace {
Vector<u8> makeMaterialBlob(const char* name, MaterialTemplate t) {
    MaterialHeader m;
    m.header.type = static_cast<u16>(AssetType::Material);
    m.header.size = sizeof(MaterialHeader);
    m.templateId = static_cast<u8>(t);
    std::strncpy(m.name, name, sizeof(m.name) - 1);
    Vector<u8> b;
    b.resize(sizeof(m));
    std::memcpy(b.data(), &m, sizeof(m));
    return b;
}
} // namespace

TEST_CASE("resource: AssetId chuan hoa") {
    CHECK(makeAssetId("Scenes/008_SZ") == makeAssetId("scenes\\008_sz"));
    CHECK(makeAssetId("a") != makeAssetId("b"));
    CHECK(makeAssetId("") != kInvalidAssetId);
}

TEST_CASE("resource: pak writer nen song song (setThreads) ra byte giong het tuan tu") {
    auto fill = [](PakWriter& w) {
        w.setCompression(PakCompression::Zstd, 9);
        char path[32];
        Vector<u8> blob;
        for (u32 i = 0; i < 40; ++i) {
            std::snprintf(path, sizeof(path), "blob/%u", i);
            blob.resize(static_cast<usize>(200 + i * 1337));
            for (usize k = 0; k < blob.size(); ++k) blob[k] = static_cast<u8>((k / (3 + i)) ^ i);
            REQUIRE(w.add(path, AssetType::Unknown, blob.span()));
        }
        const u8 tiny[8] = {1, 2, 3, 4, 5, 6, 7, 8};
        REQUIRE(w.add("blob/tiny", AssetType::Unknown, Span<const u8>(tiny, 8)));
    };
    PakWriter seq, par;
    fill(seq);
    fill(par);
    par.setThreads(4);
    Vector<u8> a, b;
    REQUIRE(seq.build(a));
    REQUIRE(par.build(b));
    REQUIRE(a.size() == b.size());
    CHECK(std::memcmp(a.data(), b.data(), a.size()) == 0);
    PakFile pak;
    REQUIRE(pak.openFromMemory(b.span(), true));
    CHECK(pak.header().entryCount == 41);
    const PakEntry* e = pak.find(makeAssetId("blob/39"));
    REQUIRE(e);
    CHECK(e->compression == static_cast<u8>(PakCompression::Zstd));
    Vector<u8> out;
    REQUIRE(pak.read(*e, out));
    CHECK(out.size() == 200 + 39 * 1337);
}

TEST_CASE("resource: pak writer -> reader (zstd + none)") {
    PakWriter w;
    w.setSourceClass(SourceClass::Reference);
    const Vector<u8> matA = makeMaterialBlob("mat_a", MaterialTemplate::Opaque);
    const Vector<u8> matB = makeMaterialBlob("mat_b", MaterialTemplate::AlphaTest);
    Vector<u8> big;
    big.resize(100000);
    for (usize i = 0; i < big.size(); ++i) {
        big[i] = static_cast<u8>((i / 7) & 0xFF); // nen tot
    }
    const u8 tiny[4] = {1, 2, 3, 4};
    REQUIRE(w.add("materials/a", AssetType::Material, matA.span()));
    REQUIRE(w.add("materials/b", AssetType::Material, matB.span()));
    REQUIRE(w.add("blob/big", AssetType::Unknown, big.span()));
    REQUIRE(w.add("blob/tiny", AssetType::Unknown, Span<const u8>(tiny, 4)));
    CHECK(!w.add("Materials/A", AssetType::Material, matA.span())); // trung id (case-insensitive)
    CHECK(w.count() == 4);

    Vector<u8> bytes;
    REQUIRE(w.build(bytes));
    CHECK(bytes.size() < 100000); // big duoc nen

    PakFile pak;
    CHECK(!pak.openFromMemory(bytes.span(), false)); // Reference bi tu choi
    REQUIRE(pak.openFromMemory(bytes.span(), true));
    CHECK(pak.header().entryCount == 4);
    const PakEntry* eBig = pak.find(makeAssetId("blob/big"));
    REQUIRE(eBig);
    CHECK(eBig->compression == static_cast<u8>(PakCompression::Zstd));
    CHECK(eBig->rawSize == 100000);
    CHECK(std::strcmp(pak.entryPath(*eBig), "blob/big") == 0);
    Vector<u8> out;
    REQUIRE(pak.read(*eBig, out));
    CHECK(out.size() == big.size());
    CHECK(std::memcmp(out.data(), big.data(), big.size()) == 0);
    const PakEntry* eTiny = pak.find(makeAssetId("blob/tiny"));
    REQUIRE(eTiny);
    CHECK(eTiny->compression == static_cast<u8>(PakCompression::None));
    REQUIRE(pak.read(*eTiny, out));
    CHECK(out.size() == 4);
    CHECK(out[3] == 4);
    CHECK(pak.find(12345) == nullptr);

    // ResourceSystem: mount + override boi pak sau
    ResourceSystem rs;
    ResourceConfig cfg;
    cfg.allowReferenceAssets = true;
    REQUIRE(rs.init(cfg));
    REQUIRE(rs.mountPakFromMemory(bytes.span()) == 0);
    CHECK(rs.stats().assetsRegistered == 4);
    AssetInfo info;
    REQUIRE(rs.findAsset(makeAssetId("materials/b"), info));
    CHECK(info.type == AssetType::Material);
    REQUIRE(rs.loadBlob("materials/b", out, AssetType::Material));
    const MaterialView mv = MaterialView::parse(out.span());
    REQUIRE(mv.valid());
    CHECK(mv.header->templateId == static_cast<u8>(MaterialTemplate::AlphaTest));
    CHECK(std::strcmp(materialTemplateName(MaterialTemplate::Water), "water") == 0);
    CHECK(static_cast<u8>(MaterialTemplate::Count) == 6);
    CHECK(std::strcmp(mv.header->name, "mat_b") == 0);
    CHECK(!rs.loadBlob("materials/b", out, AssetType::Texture)); // sai loai

    PakWriter w2;
    w2.setSourceClass(SourceClass::Production);
    const Vector<u8> matB2 = makeMaterialBlob("mat_b_patch", MaterialTemplate::Unlit);
    REQUIRE(w2.add("materials/b", AssetType::Material, matB2.span()));
    Vector<u8> bytes2;
    REQUIRE(w2.build(bytes2));
    REQUIRE(rs.mountPakFromMemory(bytes2.span()) == 1);
    CHECK(rs.stats().assetsRegistered == 4); // van 4 id, b bi ghi de
    REQUIRE(rs.loadBlob("materials/b", out, AssetType::Material));
    CHECK(std::strcmp(MaterialView::parse(out.span()).header->name, "mat_b_patch") == 0);
    rs.shutdown();
}

TEST_CASE("resource: vertex packing roundtrip") {
    // half
    const f32 vals[] = {0.0f, 1.0f, -1.0f, 0.5f, 0.333f, 100.25f, 1e-5f, -3.75f};
    for (f32 v : vals) {
        const f32 r = unpackHalf(packHalf(v));
        CHECK(std::fabs(r - v) <= std::fabs(v) * 1e-3f + 1e-6f);
    }
    // snorm
    CHECK(packSnorm16(1.0f) == 32767);
    CHECK(packSnorm16(-1.0f) == -32767);
    CHECK(std::fabs(unpackSnorm16(packSnorm16(0.25f)) - 0.25f) < 1e-4f);
    // oct normal: moi huong, sai so goc < 0.1 do
    const f32 maxErrRad = 0.1f * 3.14159265f / 180.0f;
    for (int i = -4; i <= 4; ++i) {
        for (int j = -4; j <= 4; ++j) {
            for (int k = -4; k <= 4; ++k) {
                if (i == 0 && j == 0 && k == 0) continue;
                const float3 n = normalize(float3(static_cast<f32>(i), static_cast<f32>(j), static_cast<f32>(k)));
                i16 ox, oy;
                packOctNormal(n, ox, oy);
                const float3 d = unpackOctNormal(ox, oy);
                const f32 c = dot(n, d);
                CHECK(std::acos(c > 1.0f ? 1.0f : c) < maxErrRad);
            }
        }
    }
}

TEST_CASE("resource: nap async qua job (requestLoad/takeBlob)") {
    PakWriter w;
    w.setSourceClass(SourceClass::Production);
    const u32 kCount = 40;
    Vector<Vector<u8>> blobs;
    for (u32 i = 0; i < kCount; ++i) {
        Vector<u8> b;
        b.resize(3000 + i * 517);
        for (usize k = 0; k < b.size(); ++k) {
            b[k] = static_cast<u8>((k * (i + 1) / 5) & 0xFF);
        }
        char name[32];
        std::snprintf(name, sizeof(name), "blob/%u", i);
        REQUIRE(w.add(name, AssetType::Unknown, b.span()));
        blobs.pushBack(std::move(b));
    }
    const Vector<u8> mat = makeMaterialBlob("m", MaterialTemplate::Opaque);
    REQUIRE(w.add("materials/m", AssetType::Material, mat.span()));
    Vector<u8> bytes;
    REQUIRE(w.build(bytes));

    SUBCASE("co JobSystem: worker giai nen, main thread lay blob") {
        JobSystem jobs;
        JobSystem::Config jc;
        jc.workerCount = 2;
        REQUIRE(jobs.init(jc));
        ResourceSystem rs;
        ResourceConfig cfg;
        cfg.allowReferenceAssets = true;
        cfg.jobs = &jobs;
        cfg.maxAsyncLoads = 16; // < kCount de thu Busy
        REQUIRE(rs.init(cfg));
        REQUIRE(rs.mountPakFromMemory(bytes.span()) == 0);

        LoadHandle h;
        CHECK(rs.requestLoad(makeAssetId("khong/co"), h) == LoadRequestResult::NotFound);
        CHECK(!h.isValid());
        CHECK(rs.requestLoad(makeAssetId("materials/m"), h, AssetType::Texture) == LoadRequestResult::WrongType);
        CHECK(rs.loadState(h) == LoadState::Invalid);

        Vector<LoadHandle> handles;
        handles.resize(kCount);
        u32 next = 0, got = 0, busy = 0;
        Vector<u8> out;
        for (u32 iter = 0; iter < 200000 && got < kCount; ++iter) {
            // day them yeu cau khi con slot
            while (next < kCount) {
                char name[32];
                std::snprintf(name, sizeof(name), "blob/%u", next);
                const LoadRequestResult r = rs.requestLoad(makeAssetId(name), handles[next]);
                if (r == LoadRequestResult::Busy) {
                    ++busy;
                    break;
                }
                REQUIRE(r == LoadRequestResult::Ok);
                ++next;
            }
            for (u32 i = 0; i < next; ++i) {
                if (!handles[i].isValid()) {
                    continue;
                }
                const LoadState st = rs.loadState(handles[i]);
                if (st == LoadState::Loading) {
                    continue;
                }
                REQUIRE(st == LoadState::Done);
                REQUIRE(rs.takeBlob(handles[i], out));
                CHECK(out.size() == blobs[i].size());
                CHECK(std::memcmp(out.data(), blobs[i].data(), out.size()) == 0);
                CHECK(rs.loadState(handles[i]) == LoadState::Invalid); // slot da tra
                handles[i] = LoadHandle{};
                ++got;
            }
            std::this_thread::yield();
        }
        CHECK(got == kCount);
        CHECK(busy > 0);
        CHECK(rs.asyncInFlight() == 0);
        CHECK(rs.stats().asyncRequests == kCount);

        // releaseLoad khi dang bay: slot tra lai sau khi job xong
        REQUIRE(rs.requestLoad(makeAssetId("blob/3"), h) == LoadRequestResult::Ok);
        rs.releaseLoad(h);
        CHECK(rs.loadState(h) == LoadState::Invalid);
        rs.waitLoads();
        CHECK(rs.asyncInFlight() == 0);
        rs.shutdown();
        jobs.shutdown();
    }
    SUBCASE("khong JobSystem: hoan tat ngay tren thread goi") {
        ResourceSystem rs;
        ResourceConfig cfg;
        cfg.allowReferenceAssets = true;
        REQUIRE(rs.init(cfg));
        REQUIRE(rs.mountPakFromMemory(bytes.span()) == 0);
        LoadHandle h;
        REQUIRE(rs.requestLoad(makeAssetId("blob/7"), h) == LoadRequestResult::Ok);
        CHECK(rs.loadState(h) == LoadState::Done);
        Vector<u8> out;
        REQUIRE(rs.takeBlob(h, out));
        CHECK(out.size() == blobs[7].size());
        CHECK(std::memcmp(out.data(), blobs[7].data(), out.size()) == 0);
        CHECK(!rs.takeBlob(h, out)); // handle cu
        rs.shutdown();
    }
}

TEST_CASE("resource: pak tu file - mapped / stream / memory + async stream") {
    PakWriter w;
    w.setSourceClass(SourceClass::Production);
    const u32 kCount = 24;
    Vector<Vector<u8>> blobs;
    for (u32 i = 0; i < kCount; ++i) {
        Vector<u8> b;
        b.resize(i == 0 ? 16 : 5000 + i * 911); // blob 0 nho -> khong nen (doc thang)
        for (usize k = 0; k < b.size(); ++k) {
            b[k] = static_cast<u8>((k * (i + 3) / 4 + i) & 0xFF);
        }
        char name[32];
        std::snprintf(name, sizeof(name), "f/%u", i);
        REQUIRE(w.add(name, AssetType::Unknown, b.span()));
        blobs.pushBack(std::move(b));
    }
    const char* path = "te_test_pak_modes.pak";
    REQUIRE(w.writeFile(path));
    Vector<u8> bytes;
    REQUIRE(w.build(bytes));

    const PakOpenMode modes[3] = {PakOpenMode::Mapped, PakOpenMode::Stream, PakOpenMode::Memory};
    for (PakOpenMode mode : modes) {
        CAPTURE(pakOpenModeName(mode));
        PakFile pak;
        REQUIRE(pak.open(path, true, mode));
        CHECK(pak.mode() == mode);
        CHECK(pak.fileSize() == bytes.size());
        CHECK(pak.header().entryCount == kCount);
        CHECK((pak.residentBytes() == bytes.size()) == (mode == PakOpenMode::Memory));
        CHECK((pak.mappedBytes() == bytes.size()) == (mode == PakOpenMode::Mapped));
        Vector<u8> out;
        for (u32 i = 0; i < kCount; i += 5) {
            char name[32];
            std::snprintf(name, sizeof(name), "f/%u", i);
            const PakEntry* e = pak.find(makeAssetId(name));
            REQUIRE(e);
            CHECK(std::strcmp(pak.entryPath(*e), name) == 0);
            REQUIRE(pak.read(*e, out));
            CHECK(out.size() == blobs[i].size());
            CHECK(std::memcmp(out.data(), blobs[i].data(), out.size()) == 0);
        }
        CHECK(pak.find(makeAssetId("f/0"))->compression == static_cast<u8>(PakCompression::None));
        // move giu nguyen nguon
        PakFile moved(std::move(pak));
        CHECK(!pak.isOpen());
        CHECK(moved.isOpen());
        REQUIRE(moved.read(*moved.find(makeAssetId("f/9")), out));
        CHECK(out.size() == blobs[9].size());
        CHECK(std::memcmp(out.data(), blobs[9].data(), out.size()) == 0);
    }
    // muon bo nho (khong copy)
    {
        PakFile pak;
        REQUIRE(pak.openFromMemory(bytes.span(), true, false));
        CHECK(pak.residentBytes() == 0);
        Vector<u8> out;
        REQUIRE(pak.read(*pak.find(makeAssetId("f/3")), out));
        CHECK(std::memcmp(out.data(), blobs[3].data(), out.size()) == 0);
    }
    // ResourceSystem stream + job: worker pread + giai nen
    {
        JobSystem jobs;
        JobSystem::Config jc;
        jc.workerCount = 2;
        REQUIRE(jobs.init(jc));
        ResourceSystem rs;
        ResourceConfig cfg;
        cfg.jobs = &jobs;
        cfg.pakMode = PakOpenMode::Stream;
        REQUIRE(rs.init(cfg));
        REQUIRE(rs.mountPak(path) == 0);
        CHECK(rs.pak(0).mode() == PakOpenMode::Stream);
        CHECK(rs.stats().pakResidentBytes == 0);
        CHECK(rs.stats().pakMappedBytes == 0);
        Vector<LoadHandle> handles;
        handles.resize(kCount);
        for (u32 i = 0; i < kCount; ++i) {
            char name[32];
            std::snprintf(name, sizeof(name), "f/%u", i);
            REQUIRE(rs.requestLoad(makeAssetId(name), handles[i]) == LoadRequestResult::Ok);
        }
        rs.waitLoads();
        Vector<u8> out;
        for (u32 i = 0; i < kCount; ++i) {
            REQUIRE(rs.loadState(handles[i]) == LoadState::Done);
            REQUIRE(rs.takeBlob(handles[i], out));
            CHECK(out.size() == blobs[i].size());
            CHECK(std::memcmp(out.data(), blobs[i].data(), out.size()) == 0);
        }
        CHECK(rs.stats().bytesCompressed > 0);
        CHECK(rs.stats().bytesCompressed < rs.stats().bytesLoaded);
        rs.shutdown();
        jobs.shutdown();
    }
    // mmap mac dinh (Auto)
    {
        ResourceSystem rs;
        ResourceConfig cfg;
        REQUIRE(rs.init(cfg));
        REQUIRE(rs.mountPak(path) == 0);
        CHECK(rs.pak(0).mode() == PakOpenMode::Mapped);
        CHECK(rs.stats().pakMappedBytes == bytes.size());
        Vector<u8> out;
        REQUIRE(rs.loadBlob(makeAssetId("f/11"), out));
        CHECK(std::memcmp(out.data(), blobs[11].data(), out.size()) == 0);
        rs.shutdown();
    }
    std::remove(path);
}

TEST_CASE("resource: bo pak theo zone + manifest (PakSetWriter -> mount/unmount theo scene)") {
    // 2 scene: A dung mesh mA + mat (tex T); B dung mesh mB + cung mat (tex T) -> mat, T dung chung; mA/mB rieng.
    auto makeMat = [](const char* name, AssetId tex) {
        MaterialHeader m;
        m.header.type = static_cast<u16>(AssetType::Material);
        m.header.size = sizeof(MaterialHeader);
        m.baseColorTexture = tex;
        std::strncpy(m.name, name, sizeof(m.name) - 1);
        Vector<u8> b;
        b.resize(sizeof(m));
        std::memcpy(b.data(), &m, sizeof(m));
        return b;
    };
    auto makeScene = [](AssetId mesh, AssetId mat) {
        SceneHeader h;
        h.header.type = static_cast<u16>(AssetType::Scene);
        h.nodeCount = 1;
        h.renderableCount = 1;
        h.nodesOffset = alignUp(static_cast<u32>(sizeof(SceneHeader)), 16u);
        h.renderablesOffset = h.nodesOffset + static_cast<u32>(sizeof(SceneNode));
        h.stringsOffset = h.renderablesOffset + static_cast<u32>(sizeof(SceneRenderable));
        h.stringsSize = 1;
        h.header.size = h.stringsOffset + 1;
        Vector<u8> b;
        b.resize(h.header.size);
        std::memset(b.data(), 0, b.size());
        std::memcpy(b.data(), &h, sizeof(h));
        SceneNode n;
        std::memcpy(b.data() + h.nodesOffset, &n, sizeof(n));
        SceneRenderable r;
        r.mesh = mesh;
        r.material = mat;
        std::memcpy(b.data() + h.renderablesOffset, &r, sizeof(r));
        return b;
    };
    Vector<u8> blobA, blobB, blobT;
    blobA.resize(4000); blobB.resize(5000); blobT.resize(3000);
    for (usize i = 0; i < blobA.size(); ++i) blobA[i] = static_cast<u8>(i / 3);
    for (usize i = 0; i < blobB.size(); ++i) blobB[i] = static_cast<u8>(i / 5);
    for (usize i = 0; i < blobT.size(); ++i) blobT[i] = static_cast<u8>(i / 7);
    const AssetId mA = makeAssetId("meshes/a"), mB = makeAssetId("meshes/b"), tex = makeAssetId("textures/t"),
                  mat = makeAssetId("materials/m"), sA = makeAssetId("scenes/za"), sB = makeAssetId("scenes/zb");
    PakSetWriter w;
    REQUIRE(w.add("meshes/a", AssetType::Mesh, blobA.span()));
    REQUIRE(w.add("meshes/b", AssetType::Mesh, blobB.span()));
    REQUIRE(w.add("textures/t", AssetType::Texture, blobT.span()));
    REQUIRE(w.add("materials/m", AssetType::Material, makeMat("m", tex).span()));
    REQUIRE(w.add("scenes/za", AssetType::Scene, makeScene(mA, mat).span()));
    REQUIRE(w.add("scenes/zb", AssetType::Scene, makeScene(mB, mat).span()));
    REQUIRE(w.add("extra/orphan", AssetType::Unknown, Span<const u8>(blobT.data(), 100))); // khong zone nao -> chung
    CHECK(!w.add("Meshes/A", AssetType::Mesh, blobA.span()));

    SUBCASE("1 zone -> 1 pak") {
        PakSetWriter one;
        REQUIRE(one.add("meshes/a", AssetType::Mesh, blobA.span()));
        REQUIRE(one.add("scenes/solo", AssetType::Scene, makeScene(mA, kInvalidAssetId).span()));
        PakSetWriter::Output out;
        REQUIRE(one.build("base", out));
        REQUIRE(out.paks.size() == 1);
        CHECK(std::strcmp(out.paks[0].name, "solo.pak") == 0);
        CHECK(out.paks[0].assets == 2);
        CHECK(out.sharedAssets == 0);
        const ManifestView mv = ManifestView::parse(out.manifest.span());
        REQUIRE(mv.valid());
        CHECK(mv.header->pakCount == 1);
        CHECK(mv.header->sceneCount == 1);
        CHECK(mv.sceneDeps(mv.scenes()[0]).size() == 1);
    }
    SUBCASE("bang spawn: scene NPC khong thanh zone, vao pak cua zone dat no") {
        // zone za co bang spawn dat NPC "scenes/npc" (mesh b, mat); npc + clip + mesh b -> za.pak; za/zb cung dung
        // mesh a + mat (tex) -> chung.
        auto makeSpawn = [](const char* zone, AssetId scene, AssetId clip) {
            SpawnHeader h;
            h.header.type = static_cast<u16>(AssetType::SpawnTable);
            h.count = 1;
            h.entriesOffset = alignUp(static_cast<u32>(sizeof(SpawnHeader)), 16u);
            h.stringsOffset = h.entriesOffset + static_cast<u32>(sizeof(SpawnEntry));
            h.stringsSize = static_cast<u32>(std::strlen(zone) + 2);
            h.zoneNameOffset = 1;
            h.header.size = alignUp(h.stringsOffset + h.stringsSize, 16u);
            Vector<u8> b;
            b.resize(h.header.size);
            std::memset(b.data(), 0, b.size());
            std::memcpy(b.data(), &h, sizeof(h));
            SpawnEntry e;
            e.scene = scene;
            e.clip = clip;
            std::memcpy(b.data() + h.entriesOffset, &e, sizeof(e));
            std::memcpy(b.data() + h.stringsOffset + 1, zone, std::strlen(zone));
            return b;
        };
        PakSetWriter ws;
        const AssetId npc = makeAssetId("scenes/npc"), clip = makeAssetId("animations/npc/idle");
        REQUIRE(ws.add("meshes/a", AssetType::Mesh, blobA.span()));
        REQUIRE(ws.add("meshes/b", AssetType::Mesh, blobB.span()));
        REQUIRE(ws.add("textures/t", AssetType::Texture, blobT.span()));
        REQUIRE(ws.add("materials/m", AssetType::Material, makeMat("m", tex).span()));
        REQUIRE(ws.add("scenes/za", AssetType::Scene, makeScene(mA, mat).span()));
        REQUIRE(ws.add("scenes/zb", AssetType::Scene, makeScene(mA, mat).span()));
        REQUIRE(ws.add("scenes/npc", AssetType::Scene, makeScene(mB, mat).span()));
        REQUIRE(ws.add("animations/npc/idle", AssetType::Animation, Span<const u8>(blobT.data(), 200)));
        REQUIRE(ws.add("spawns/za", AssetType::SpawnTable, makeSpawn("za", npc, clip).span()));
        PakSetWriter::Output out;
        REQUIRE(ws.build("zones", out));
        CHECK(out.zones == 2); // za, zb (npc khong phai zone)
        REQUIRE(out.paks.size() == 3);
        CHECK(std::strcmp(out.paks[0].name, "za.pak") == 0);
        CHECK(out.paks[0].assets == 5); // scene za, spawn, scene npc, mesh b, clip
        CHECK(out.paks[1].assets == 1); // scene zb
        CHECK(out.paks[2].assets == 3); // mesh a, mat, tex (ca 2 zone)
        const ManifestView mv = ManifestView::parse(out.manifest.span());
        REQUIRE(mv.valid());
        CHECK(mv.header->sceneCount == 2);
        CHECK(mv.findScene(npc) == nullptr);
        const ManifestAsset* maN = mv.findAsset(npc);
        REQUIRE(maN);
        CHECK(maN->pak == 0);
        CHECK(mv.findAsset(makeAssetId("spawns/za"))->pak == 0);
        CHECK(mv.findAsset(clip)->pak == 0);
    }
    SUBCASE("nhieu zone: pak rieng + pak chung, manifest, mount/unmount theo scene") {
        const char* dir = "te_test_zones";
        std::filesystem::create_directories(dir);
        PakSetWriter::Output out;
        REQUIRE(w.writeFiles(dir, "zones", &out));
        REQUIRE(out.paks.size() == 3);
        CHECK(std::strcmp(out.paks[0].name, "za.pak") == 0);
        CHECK(std::strcmp(out.paks[1].name, "zb.pak") == 0);
        CHECK(std::strcmp(out.paks[2].name, "zones_shared.pak") == 0);
        CHECK(out.paks[0].assets == 2); // mesh a + scene za
        CHECK(out.paks[1].assets == 2);
        CHECK(out.paks[2].assets == 3); // mat, tex, orphan
        CHECK(out.sharedAssets == 3);
        const ManifestView mv = ManifestView::parse(out.manifest.span());
        REQUIRE(mv.valid());
        CHECK(mv.header->pakCount == 3);
        CHECK(mv.header->assetCount == 7);
        CHECK((mv.paks()[2].flags & ManifestPakFlag_Shared) != 0u);
        const ManifestScene* msA = mv.findScene(sA);
        REQUIRE(msA);
        CHECK(std::strcmp(mv.string(msA->nameOffset), "za") == 0);
        REQUIRE(mv.sceneDeps(*msA).size() == 2);
        CHECK(mv.sceneDeps(*msA)[0] == 0);
        CHECK(mv.sceneDeps(*msA)[1] == 2);
        const ManifestAsset* maT = mv.findAsset(tex);
        REQUIRE(maT);
        CHECK(maT->pak == 2);
        CHECK(maT->rawSize == 3000);

        JobSystem jobs;
        JobSystem::Config jc;
        jc.workerCount = 1;
        REQUIRE(jobs.init(jc));
        ResourceSystem rs;
        ResourceConfig cfg;
        cfg.jobs = &jobs;
        REQUIRE(rs.init(cfg));
        REQUIRE(rs.loadManifest("te_test_zones/zones.manifest"));
        CHECK(!rs.hasAsset(mA));
        ManifestAsset ma;
        CHECK(rs.findManifestAsset(mA, ma));
        CHECK(ma.pak == 0);
        CHECK(!rs.mountScenePaks(makeAssetId("scenes/khong")));
        // zone A: za.pak + shared
        REQUIRE(rs.mountScenePaks(sA));
        CHECK(rs.paksMounted() == 2);
        CHECK(rs.hasAsset(mA));
        CHECK(rs.hasAsset(tex));
        CHECK(!rs.hasAsset(mB));
        Vector<u8> blob;
        REQUIRE(rs.loadBlob(mA, blob, AssetType::Mesh));
        CHECK(blob.size() == 4000);
        // zone B them zb.pak; shared da co
        REQUIRE(rs.mountScenePaks(sB));
        CHECK(rs.paksMounted() == 3);
        CHECK(rs.stats().pakMounts == 3);
        CHECK(rs.hasAsset(mB));
        // go A: za.pak di, shared con (B dung)
        REQUIRE(rs.unmountScenePaks(sA));
        CHECK(rs.paksMounted() == 2);
        CHECK(!rs.hasAsset(mA));
        CHECK(rs.hasAsset(tex));
        CHECK(rs.hasAsset(mB));
        CHECK(!rs.unmountScenePaks(sA)); // da go
        // mount lai A: dung lai slot trong
        REQUIRE(rs.mountScenePaks(sA));
        CHECK(rs.paksMounted() == 3);
        CHECK(rs.pakCount() == 3);
        AssetInfo info;
        REQUIRE(rs.findAsset(mA, info));
        CHECK(info.rawSize == 4000);
        // unmount hoan khi con job doc: yeu cau async tu zb.pak roi go B
        LoadHandle h;
        REQUIRE(rs.requestLoad(mB, h) == LoadRequestResult::Ok);
        const bool immediate = rs.unmountScenePaks(sB); // true (da go hoac hoan)
        CHECK(immediate);
        rs.waitLoads();
        REQUIRE(rs.takeBlob(h, blob)); // blob van toan ven
        CHECK(blob.size() == 5000);
        rs.update(0.0f); // go hoan
        CHECK(rs.paksMounted() == 2);
        CHECK(!rs.hasAsset(mB));
        CHECK(rs.hasAsset(tex)); // A van dung shared
        REQUIRE(rs.unmountScenePaks(sA));
        rs.update(0.0f);
        CHECK(rs.paksMounted() == 0);
        CHECK(rs.stats().assetsRegistered == 0);
        CHECK(rs.stats().pakMappedBytes == 0);
        rs.shutdown();
        jobs.shutdown();
        std::filesystem::remove_all(dir);
    }
    SUBCASE("manifest: pak sai hash bi tu choi") {
        const char* dir = "te_test_zones2";
        std::filesystem::create_directories(dir);
        REQUIRE(w.writeFiles(dir, "zones"));
        // ghi de za.pak bang pak khac (hash table khac)
        PakWriter other;
        REQUIRE(other.add("meshes/a", AssetType::Mesh, Span<const u8>(blobA.data(), 10)));
        REQUIRE(other.writeFile("te_test_zones2/za.pak"));
        ResourceSystem rs;
        ResourceConfig cfg;
        REQUIRE(rs.init(cfg));
        REQUIRE(rs.loadManifest("te_test_zones2/zones.manifest"));
        CHECK(!rs.mountScenePaks(sA));
        CHECK(rs.paksMounted() == 0);
        REQUIRE(rs.mountScenePaks(sB)); // zb + shared van tot
        CHECK(rs.paksMounted() == 2);
        rs.shutdown();
        std::filesystem::remove_all(dir);
    }
}

#if defined(TE_ENABLE_HOTRELOAD)
namespace {
void writeHotPak(const char* path, u32 variant) {
    PakWriter w;
    w.setSourceClass(SourceClass::Production);
    Vector<u8> a, b, c;
    a.resize(3000);
    for (usize k = 0; k < a.size(); ++k) a[k] = static_cast<u8>(k * 7 + variant); // doi theo variant
    b.resize(2000 + variant * 100); // giu nguyen noi dung, chi doi kich thuoc? -> khong: b giu nguyen
    for (usize k = 0; k < 2000; ++k) b[k] = static_cast<u8>(k * 3);
    b.resize(2000);
    c.resize(64);
    for (usize k = 0; k < c.size(); ++k) c[k] = static_cast<u8>(k + variant);
    REQUIRE(w.add("h/a", AssetType::Unknown, a.span()));
    REQUIRE(w.add("h/b", AssetType::Unknown, b.span()));
    if (variant == 0) {
        REQUIRE(w.add("h/old", AssetType::Unknown, c.span())); // bi bo o ban 1
    } else {
        REQUIRE(w.add("h/new", AssetType::Unknown, c.span())); // them o ban 1
    }
    REQUIRE(w.writeFile(path));
}
bool hasId(Span<const AssetId> ids, AssetId id) {
    for (usize i = 0; i < ids.size(); ++i) {
        if (ids[i] == id) return true;
    }
    return false;
}
} // namespace

TEST_CASE("resource: hot-reload pak tu file (doi hash entry -> nhat ky doi, hoan khi con job)") {
    const char* path = "te_test_hot.pak";
    writeHotPak(path, 0);
    const AssetId idA = makeAssetId("h/a"), idB = makeAssetId("h/b"), idOld = makeAssetId("h/old"),
                  idNew = makeAssetId("h/new");
    SUBCASE("reloadPak ep + changesSince") {
        ResourceSystem rs;
        ResourceConfig rc;
        REQUIRE(rs.init(rc));
        REQUIRE(rs.mountPak(path) == 0);
        const u64 s0 = rs.changeSerial();
        CHECK(rs.changesSince(s0).empty());
        CHECK(rs.hasAsset(idOld));
        CHECK(!rs.hasAsset(idNew));
        Vector<u8> before;
        REQUIRE(rs.loadBlob(idA, before));
        writeHotPak(path, 1);
        REQUIRE(rs.reloadPak(0));
        CHECK(rs.stats().hotReloads == 1);
        const Span<const AssetId> ch = rs.changesSince(s0);
        CHECK(ch.size() == 3); // a doi, old bo, new them; b giu nguyen
        CHECK(hasId(ch, idA));
        CHECK(hasId(ch, idOld));
        CHECK(hasId(ch, idNew));
        CHECK(!hasId(ch, idB));
        CHECK(rs.changesSince(rs.changeSerial()).empty());
        CHECK(!rs.hasAsset(idOld));
        CHECK(rs.hasAsset(idNew));
        Vector<u8> after;
        REQUIRE(rs.loadBlob(idA, after));
        CHECK(after.size() == before.size());
        CHECK(std::memcmp(after.data(), before.data(), after.size()) != 0);
        CHECK(after[0] == static_cast<u8>(1));
        rs.shutdown();
    }
    SUBCASE("poll qua update(): doi phai on dinh 2 lan, hoan khi con slot async dang doc") {
        ResourceSystem rs;
        ResourceConfig rc;
        rc.hotReload = true;
        rc.hotReloadIntervalSec = 0.0f;
        REQUIRE(rs.init(rc));
        REQUIRE(rs.mountPak(path) == 0);
        const u64 s0 = rs.changeSerial();
        rs.update(0.016f);
        CHECK(rs.stats().hotReloads == 0);
        LoadHandle h;
        REQUIRE(rs.requestLoad(idB, h) == LoadRequestResult::Ok); // khong job -> xong ngay nhung slot con giu pak
        // ghi ban moi; file co the doi mtime trong cung tick -> ghi ban khac kich thuoc (them h/new 64 B, bo h/old 64 B
        // -> cung size, nhung a doi noi dung). Buoc 1: thay doi -> ghi nho; buoc 2: on dinh -> reload (nhung hoan vi
        // slot dang doc).
        writeHotPak(path, 1);
        rs.update(0.016f); // lan 1: ghi nhan size/mtime moi
        rs.update(0.016f); // lan 2: on dinh -> reloadPak -> hoan (inFlight)
        CHECK(rs.stats().hotReloads == 0);
        Vector<u8> blob;
        REQUIRE(rs.takeBlob(h, blob));
        CHECK(blob.size() == 2000);
        rs.update(0.016f); // slot da tra -> reload
        CHECK(rs.stats().hotReloads == 1);
        CHECK(rs.changesSince(s0).size() == 3);
        CHECK(rs.hasAsset(idNew));
        rs.update(0.016f);
        CHECK(rs.stats().hotReloads == 1); // khong doi nua
        rs.shutdown();
    }
    std::remove(path);
}
#endif
