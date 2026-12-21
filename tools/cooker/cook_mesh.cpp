#include "cook_mesh.h"

#include "cook_cache.h"

#include <te/core/hash.h>

#include <te/resource/vertex_packing.h>

#include <meshoptimizer.h>

#include <cmath>
#include <cstring>

namespace te::cook {

namespace {

struct FatVertex {
    float3 pos;
    float3 normal;
    float2 uv;
    float2 uv1;
    float4 color;
    u8 joints[4];
    f32 weights[4];
};

void generateNormals(std::vector<FatVertex>& v, const std::vector<u32>& idx) {
    for (FatVertex& fv : v) {
        fv.normal = {0, 0, 0};
    }
    for (usize i = 0; i + 2 < idx.size(); i += 3) {
        FatVertex& a = v[idx[i]];
        FatVertex& b = v[idx[i + 1]];
        FatVertex& c = v[idx[i + 2]];
        const float3 n = cross(b.pos - a.pos, c.pos - a.pos); // CCW -> huong ra (trong so theo dien tich)
        a.normal += n;
        b.normal += n;
        c.normal += n;
    }
    for (FatVertex& fv : v) {
        const f32 l = length(fv.normal);
        fv.normal = l > 1e-12f ? fv.normal / l : float3{0, 1, 0};
    }
}

// Nguong screenSize (ti le chieu cao bounding sphere / man hinh) toi thieu de dung LOD i.
constexpr f32 kLodScreenSize[resource::kMeshMaxLods] = {0.0f, 0.0f, 0.0f, 0.0f};

} // namespace

bool cookMesh(const ImportedPrimitive& prim, bool makeLods, MeshCookResult& out, const SkinCookInfo* skin, MeshLodMode lodMode) {
    using namespace resource;
    const usize vcount = prim.positions.size();
    if (vcount == 0 || prim.indices.size() < 3) {
        return false;
    }
    const bool hasNormal = !prim.normals.empty();
    const bool hasUv = !prim.uv0.empty();
    const bool hasUv1 = prim.uv1.size() == vcount; // lightmap (lacmap)
    const bool hasColor = !prim.colors.empty();
    const bool hasSkin = !prim.joints.empty();

    // 1. Fat vertex
    std::vector<FatVertex> fat(vcount);
    for (usize i = 0; i < vcount; ++i) {
        FatVertex& f = fat[i];
        f.pos = prim.positions[i];
        f.normal = hasNormal ? prim.normals[i] : float3{0, 0, 0};
        f.uv = hasUv ? prim.uv0[i] : float2{0, 0};
        f.uv1 = hasUv1 ? prim.uv1[i] : float2{0, 0};
        f.color = hasColor ? prim.colors[i] : float4{1, 1, 1, 1};
        for (usize k = 0; k < 4; ++k) {
            u8 j = hasSkin ? prim.joints[i * 4 + k] : 0;
            if (skin && j < skin->jointRemap.size()) {
                j = skin->jointRemap[j];
            }
            f.joints[k] = j;
            f.weights[k] = hasSkin ? prim.weights[i * 4 + k] : 0.0f;
        }
    }
    std::vector<u32> indices = prim.indices;
    // Bo index ngoai pham vi (du lieu hong)
    for (u32& i : indices) {
        if (i >= vcount) {
            i = 0;
        }
    }
    indices.resize(indices.size() - indices.size() % 3);
    if (!hasNormal) {
        generateNormals(fat, indices);
        out.generatedNormals = true;
    }

    // 2. Remap (gop dinh trung) + toi uu
    std::vector<u32> remap(vcount);
    const usize uniqueCount = meshopt_generateVertexRemap(remap.data(), indices.data(), indices.size(), fat.data(),
                                                          vcount, sizeof(FatVertex));
    std::vector<u32> idx(indices.size());
    meshopt_remapIndexBuffer(idx.data(), indices.data(), indices.size(), remap.data());
    std::vector<FatVertex> verts(uniqueCount);
    meshopt_remapVertexBuffer(verts.data(), fat.data(), vcount, sizeof(FatVertex), remap.data());
    meshopt_optimizeVertexCache(idx.data(), idx.data(), idx.size(), verts.size());
    meshopt_optimizeOverdraw(idx.data(), idx.data(), idx.size(), &verts[0].pos.x, verts.size(), sizeof(FatVertex),
                             1.05f);

    // 3. LOD (simplify tren index LOD0; dinh dung chung)
    std::vector<std::vector<u32>> lodIdx;
    std::vector<f32> lodErr;
    lodIdx.push_back(idx);
    lodErr.push_back(0.0f);
    const usize triangles = idx.size() / 3;
    // docs/06 §7.6: static >= 300 tri (zone tham chieu: 279/292 vat trong khung < 2000 tri nen nguong cu khong co tac dung),
    // Even small skinned meshes dominate the vertex cost when repeated across a crowded AOI.
    const usize minTrianglesForLod = hasSkin ? 600 : 300;
    if (makeLods && lodMode == MeshLodMode::Decimate && triangles >= minTrianglesForLod) {
        // Tan la / card alpha test: giu tung cap tam giac (quad) theo hash chi so cap -> LOD1 1/2, LOD2 1/4 so quad.
        // Khong doi hinh dang card nen khong sliver; o xa + suong thi tan thua chap nhan duoc.
        const u32 keepOf[] = {2u, 4u}; // giu 1/keepOf
        for (usize l = 0; l < 2 && lodIdx.size() < kMeshMaxLods; ++l) {
            std::vector<u32> dst;
            dst.reserve(idx.size() / keepOf[l] + 6);
            const usize pairs = idx.size() / 6;
            for (usize p = 0; p < pairs; ++p) {
                u32 h = static_cast<u32>(p) * 2654435761u;
                h ^= h >> 15;
                if ((h % keepOf[l]) == 0) {
                    dst.insert(dst.end(), idx.begin() + static_cast<std::ptrdiff_t>(p * 6),
                               idx.begin() + static_cast<std::ptrdiff_t>(p * 6 + 6));
                }
            }
            if (dst.size() < 12) {
                break;
            }
            lodIdx.push_back(std::move(dst));
            lodErr.push_back(static_cast<f32>(l + 1) * 0.05f);
        }
    } else if (makeLods && triangles >= minTrianglesForLod) {
        const f32 ratios[] = {0.5f, 0.25f, 0.1f};
        const f32 errors[] = {0.01f, 0.03f, 0.08f}; // tuong doi theo extent mesh
        for (usize l = 0; l < 3 && lodIdx.size() < kMeshMaxLods; ++l) {
            const std::vector<u32>& prev = lodIdx.back();
            usize target = static_cast<usize>(static_cast<f32>(idx.size()) * ratios[l]);
            target -= target % 3;
            if (target < 12) {
                break;
            }
            std::vector<u32> dst(prev.size());
            f32 err = 0.0f;
            // Only terrain and other static pieces need locked borders between neighbouring cells.
            const unsigned int flags = hasSkin ? 0u : static_cast<unsigned int>(meshopt_SimplifyLockBorder);
            const usize n = meshopt_simplify(dst.data(), prev.data(), prev.size(), &verts[0].pos.x, verts.size(),
                                             sizeof(FatVertex), target, errors[l], flags, &err);
            if (n == 0 || n >= prev.size() * 85 / 100) {
                break; // khong giam duoc nua
            }
            dst.resize(n);
            lodIdx.push_back(std::move(dst));
            lodErr.push_back(err);
        }
    }
    // Vertex fetch optimize theo LOD0 (LOD khac dung chung thu tu; chap nhan)
    {
        std::vector<u32> fetchRemap(verts.size());
        const usize used = meshopt_optimizeVertexFetchRemap(fetchRemap.data(), lodIdx[0].data(), lodIdx[0].size(),
                                                           verts.size());
        TE_UNUSED(used);
        // Dinh chi dung o LOD cao hon van phai giu: optimizeVertexFetchRemap gan ~0u cho dinh khong dung ->
        // gan chung vao cuoi.
        u32 next = static_cast<u32>(used);
        for (u32& r : fetchRemap) {
            if (r == ~0u) {
                r = next++;
            }
        }
        std::vector<FatVertex> reordered(verts.size());
        meshopt_remapVertexBuffer(reordered.data(), verts.data(), verts.size(), sizeof(FatVertex), fetchRemap.data());
        verts.swap(reordered);
        for (std::vector<u32>& li : lodIdx) {
            meshopt_remapIndexBuffer(li.data(), li.data(), li.size(), fetchRemap.data());
        }
    }

    // 4. Quantize
    AABB bounds;
    for (const FatVertex& v : verts) {
        bounds.expand(v.pos);
    }
    const float3 center = bounds.center();
    float3 ext = bounds.extents();
    ext.x = ext.x > 1e-6f ? ext.x : 1.0f;
    ext.y = ext.y > 1e-6f ? ext.y : 1.0f;
    ext.z = ext.z > 1e-6f ? ext.z : 1.0f;
    u32 flags = MeshFlag_HasNormal | (hasUv ? MeshFlag_HasUv0 : 0u) | (hasUv1 ? MeshFlag_HasUv1 : 0u) |
                (hasColor ? MeshFlag_HasColor : 0u) | (hasSkin ? MeshFlag_HasSkin : 0u);
    const bool index32 = verts.size() > 65535;
    if (index32) {
        flags |= MeshFlag_Index32;
    }
    const u32 stride = meshVertexStride(flags);
    Vector<u8> vb;
    vb.resize(verts.size() * stride, 0);
    for (usize i = 0; i < verts.size(); ++i) {
        const FatVertex& v = verts[i];
        u8* d = vb.data() + i * stride;
        const i16 p[4] = {packSnorm16((v.pos.x - center.x) / ext.x), packSnorm16((v.pos.y - center.y) / ext.y),
                          packSnorm16((v.pos.z - center.z) / ext.z), 0};
        std::memcpy(d, p, 8);
        i16 ox, oy;
        packOctNormal(v.normal, ox, oy);
        const i16 n[2] = {ox, oy};
        std::memcpy(d + 8, n, 4);
        const u16 uv[2] = {packHalf(v.uv.x), packHalf(v.uv.y)};
        std::memcpy(d + 12, uv, 4);
        u32 off = 16;
        if (hasUv1) {
            const u16 uv1[2] = {packHalf(v.uv1.x), packHalf(v.uv1.y)};
            std::memcpy(d + off, uv1, 4);
            off += 4;
        }
        if (hasColor) {
            const u8 c[4] = {packUnorm8(v.color.x), packUnorm8(v.color.y), packUnorm8(v.color.z),
                             packUnorm8(v.color.w)};
            std::memcpy(d + off, c, 4);
            off += 4;
        }
        if (hasSkin) {
            std::memcpy(d + off, v.joints, 4);
            // weights: chuan hoa tong = 255
            f32 sum = v.weights[0] + v.weights[1] + v.weights[2] + v.weights[3];
            if (sum <= 0.0f) {
                sum = 1.0f;
            }
            u8 w[4];
            i32 acc = 0;
            for (usize k = 0; k < 4; ++k) {
                w[k] = packUnorm8(v.weights[k] / sum);
                acc += w[k];
            }
            w[0] = static_cast<u8>(static_cast<i32>(w[0]) + (255 - acc)); // sua lech lam tron vao trong so lon nhat
            std::memcpy(d + off + 4, w, 4);
        }
    }
    // Index
    u32 totalIdx = 0;
    for (const std::vector<u32>& li : lodIdx) {
        totalIdx += static_cast<u32>(li.size());
    }
    const u32 isz = index32 ? 4u : 2u;
    Vector<u8> ib;
    ib.resize(static_cast<usize>(totalIdx) * isz);
    MeshHeader h;
    h.header.type = static_cast<u16>(AssetType::Mesh);
    h.header.flags = flags;
    h.posOffset = center;
    h.posScale = ext;
    if (hasSkin && skin && !skin->inverseBind.empty()) {
        // ban kinh skin: khoang cach lon nhat dinh -> joint anh huong manh nhat, do trong khong gian joint
        // (inverseBind * dinh), nen khong phu thuoc tu the bind cua node trong GLB (unity_extract doi bind = frame 0 clip)
        f32 r2 = 0.0f;
        for (const FatVertex& v : verts) {
            usize best = 0;
            for (usize k = 1; k < 4; ++k) {
                if (v.weights[k] > v.weights[best]) best = k;
            }
            const usize j = v.joints[best];
            if (j >= skin->inverseBind.size()) continue;
            const float3 d = transformPoint(skin->inverseBind[j], v.pos);
            const f32 dd = dot(d, d);
            if (dd > r2) r2 = dd;
        }
        h.skinRadius = std::sqrt(r2);
    }
    out.skinRadius = h.skinRadius;
    h.bounds = AABB(center - ext, center + ext);
    h.vertexCount = static_cast<u32>(verts.size());
    h.indexCount = totalIdx;
    h.vertexStride = static_cast<u16>(stride);
    h.lodCount = static_cast<u8>(lodIdx.size());
    u32 cursor = 0;
    for (usize l = 0; l < lodIdx.size(); ++l) {
        h.lods[l].indexOffset = cursor;
        h.lods[l].indexCount = static_cast<u32>(lodIdx[l].size());
        h.lods[l].error = lodErr[l];
        // screenSize: LOD cuoi = 0 (luon dung duoc), cac LOD truoc = nguong tang dan
        h.lods[l].screenSize = kLodScreenSize[l];
        for (usize i = 0; i < lodIdx[l].size(); ++i) {
            if (index32) {
                const u32 v = lodIdx[l][i];
                std::memcpy(ib.data() + (static_cast<usize>(cursor) + i) * 4, &v, 4);
            } else {
                const u16 v = static_cast<u16>(lodIdx[l][i]);
                std::memcpy(ib.data() + (static_cast<usize>(cursor) + i) * 2, &v, 2);
            }
        }
        cursor += static_cast<u32>(lodIdx[l].size());
    }
    // Nguong LOD: dua theo so LOD thuc te. 2 LOD: {0.2, 0}; 3: {0.3, 0.12, 0}; 4: {0.35, 0.18, 0.08, 0}
    {
        const u32 n = h.lodCount;
        static const f32 table[5][4] = {{0, 0, 0, 0}, {0, 0, 0, 0}, {0.2f, 0, 0, 0}, {0.3f, 0.12f, 0, 0},
                                        {0.35f, 0.18f, 0.08f, 0}};
        for (u32 l = 0; l < n; ++l) {
            h.lods[l].screenSize = table[n][l];
        }
    }
    h.vertexDataOffset = static_cast<u32>(alignUp(sizeof(MeshHeader), static_cast<usize>(16)));
    h.indexDataOffset = alignUp(h.vertexDataOffset + static_cast<u32>(vb.size()), 16u);
    h.header.size = alignUp(h.indexDataOffset + static_cast<u32>(ib.size()), 16u);
    out.blob.clear();
    out.blob.resize(h.header.size, 0);
    std::memcpy(out.blob.data(), &h, sizeof(h));
    std::memcpy(out.blob.data() + h.vertexDataOffset, vb.data(), vb.size());
    std::memcpy(out.blob.data() + h.indexDataOffset, ib.data(), ib.size());
    // hash hinh hoc = hash toan blob (header co bounds -> cung hinh hoc cung vi tri => trung)
    out.contentHash = hashBytes(out.blob.data(), out.blob.size());
    out.lodCount = h.lodCount;
    out.trianglesLod0 = static_cast<u32>(lodIdx[0].size() / 3);
    out.vertexCount = h.vertexCount;
    out.bounds = h.bounds;
    return true;
}

namespace {

template <class T>
u64 hashVec(u64 seed, const std::vector<T>& v) {
    seed = hashCombine(seed, v.size());
    return v.empty() ? seed : hashBytes(v.data(), v.size() * sizeof(T), seed);
}

// Meta ngoai blob can giu lai cho MeshCookResult (phan con lai doc tu MeshHeader trong blob).
struct MeshCacheMeta {
    u32 trianglesLod0 = 0;
    u8 generatedNormals = 0;
    u8 pad[3] = {};
};

} // namespace

u64 meshCookKey(const ImportedPrimitive& prim, bool makeLods, const SkinCookInfo* skin, MeshLodMode lodMode) {
    u64 k = hashCombine(0x6d65736800000002ull /* 'mesh' v2 */, static_cast<u64>(resource::kAssetVersion));
    k = hashVec(k, prim.positions);
    k = hashVec(k, prim.normals);
    k = hashVec(k, prim.uv0);
    k = hashVec(k, prim.uv1);
    k = hashVec(k, prim.colors);
    if (!prim.joints.empty()) k = hashCombine(k, 3); // skinned LOD policy v3
    k = hashVec(k, prim.joints);
    k = hashVec(k, prim.weights);
    k = hashVec(k, prim.indices);
    k = hashCombine(k, (static_cast<u64>(makeLods ? 1 : 0) << 8) | static_cast<u64>(lodMode));
    if (skin) {
        k = hashVec(k, skin->jointPositions);
        k = hashVec(k, skin->inverseBind);
        k = hashVec(k, skin->jointRemap);
    }
    return k;
}

bool cookMeshCached(CookCache* cache, const ImportedPrimitive& prim, bool makeLods, MeshCookResult& out, const SkinCookInfo* skin,
                    MeshLodMode lodMode, bool* fromCache) {
    using namespace resource;
    if (fromCache) *fromCache = false;
    if (!cache || !cache->enabled()) {
        return cookMesh(prim, makeLods, out, skin, lodMode);
    }
    const u64 key = meshCookKey(prim, makeLods, skin, lodMode);
    Vector<u8> file;
    if (cache->get(key, file) && file.size() >= sizeof(MeshCacheMeta) + sizeof(MeshHeader)) {
        MeshCacheMeta meta;
        std::memcpy(&meta, file.data(), sizeof(meta));
        const usize blobSize = file.size() - sizeof(meta);
        MeshHeader h;
        std::memcpy(&h, file.data() + sizeof(meta), sizeof(h));
        if (h.header.type == static_cast<u16>(AssetType::Mesh) && h.header.version == kAssetVersion && h.header.size == blobSize) {
            out.blob.resize(blobSize);
            std::memcpy(out.blob.data(), file.data() + sizeof(meta), blobSize);
            out.contentHash = hashBytes(out.blob.data(), out.blob.size());
            out.lodCount = h.lodCount;
            out.trianglesLod0 = meta.trianglesLod0;
            out.vertexCount = h.vertexCount;
            out.generatedNormals = meta.generatedNormals != 0;
            out.bounds = h.bounds;
            out.skinRadius = h.skinRadius;
            if (fromCache) *fromCache = true;
            return true;
        }
    }
    if (!cookMesh(prim, makeLods, out, skin, lodMode)) {
        return false;
    }
    MeshCacheMeta meta;
    meta.trianglesLod0 = out.trianglesLod0;
    meta.generatedNormals = out.generatedNormals ? 1 : 0;
    file.resize(sizeof(meta) + out.blob.size());
    std::memcpy(file.data(), &meta, sizeof(meta));
    std::memcpy(file.data() + sizeof(meta), out.blob.data(), out.blob.size());
    cache->put(key, file.span());
    return true;
}

} // namespace te::cook
