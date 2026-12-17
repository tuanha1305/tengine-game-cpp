#include <doctest/doctest.h>
#include <te/resource/asset_views.h>
#include <te/resource/pak.h>
#include <te/resource/resource.h>
#include <te/resource/vertex_packing.h>

#include <cmath>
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
