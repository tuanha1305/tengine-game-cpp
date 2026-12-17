#include "cook_atlas.h"

#include <te/core/hash.h>

#include <algorithm>
#include <cstring>
#include <map>

namespace te::cook {

namespace {

struct GroupKey {
    u8 tmpl;
    bool doubleSided, depthWrite;
    u32 cutoffQ; // alpha cutoff * 100 (chi AlphaTest)
    bool operator<(const GroupKey& o) const {
        if (tmpl != o.tmpl) return tmpl < o.tmpl;
        if (doubleSided != o.doubleSided) return doubleSided < o.doubleSided;
        if (depthWrite != o.depthWrite) return depthWrite < o.depthWrite;
        return cutoffQ < o.cutoffQ;
    }
};

struct TileKey {
    i32 image;
    u32 colorQ[4]; // baseColor * 255
    bool operator<(const TileKey& o) const {
        if (image != o.image) return image < o.image;
        return std::lexicographical_compare(colorQ, colorQ + 4, o.colorQ, o.colorQ + 4);
    }
};

struct Tile {
    TileKey key;
    u32 size = 0;        // canh block (pow2, = max(w,h))
    u32 w = 0, h = 0;    // kich thuoc that
    u32 page = 0, x = 0, y = 0;
    std::vector<usize> materials;
};

// Buddy allocator cho block pow2 trong trang pow2: block con nam o offset boi so cua size -> mip chain cua trang
// khong tron texel giua cac tile cho den khi tile con 1 texel.
struct PagePacker {
    u32 pageSize;
    std::map<u32, std::vector<std::pair<u32, u32>>> freeBySize; // size -> (x,y)
    explicit PagePacker(u32 ps) : pageSize(ps) { freeBySize[ps].push_back({0, 0}); }
    bool alloc(u32 size, u32& x, u32& y) {
        auto it = freeBySize.find(size);
        if (it != freeBySize.end() && !it->second.empty()) {
            std::tie(x, y) = it->second.back();
            it->second.pop_back();
            return true;
        }
        if (size >= pageSize) {
            return false;
        }
        u32 px, py;
        if (!alloc(size * 2, px, py)) {
            return false;
        }
        // chia 4: dung goc (px,py), 3 goc con lai vao free list
        auto& fl = freeBySize[size];
        fl.push_back({px + size, py});
        fl.push_back({px, py + size});
        fl.push_back({px + size, py + size});
        x = px;
        y = py;
        return true;
    }
};

const char* templateString(resource::MaterialTemplate t) {
    using resource::MaterialTemplate;
    switch (t) {
    case MaterialTemplate::Opaque: return "opaque";
    case MaterialTemplate::AlphaTest: return "alpha_test";
    case MaterialTemplate::AlphaBlend: return "alpha_blend";
    case MaterialTemplate::Additive: return "additive";
    case MaterialTemplate::Unlit: return "unlit";
    case MaterialTemplate::Count: break;
    }
    return "opaque";
}

} // namespace

void buildAtlases(ImportedScene& scene, std::vector<DecodedImage>& images, std::vector<MaterialClass>& classes,
                  const AtlasOptions& opt, AtlasStats& stats) {
    using resource::MaterialTemplate;
    const usize matCount = scene.materials.size();
    // UV range + co prim dung material (chi xet prim khong skin: skinned khong gop)
    struct MatUse {
        bool used = false, skinned = false, uvOutside = false;
    };
    std::vector<MatUse> use(matCount);
    for (const ImportedMesh& m : scene.meshes) {
        for (const ImportedPrimitive& p : m.primitives) {
            if (p.material < 0 || static_cast<usize>(p.material) >= matCount) continue;
            MatUse& u = use[static_cast<usize>(p.material)];
            u.used = true;
            if (!p.joints.empty()) u.skinned = true;
            for (const float2& uv : p.uv0) {
                if (uv.x < -opt.uvEpsilon || uv.x > 1.0f + opt.uvEpsilon || uv.y < -opt.uvEpsilon ||
                    uv.y > 1.0f + opt.uvEpsilon) {
                    u.uvOutside = true;
                    break;
                }
            }
        }
    }
    // Nhom material ung vien theo shader class
    std::map<GroupKey, std::vector<usize>> groups;
    for (usize i = 0; i < matCount; ++i) {
        const ImportedMaterial& m = scene.materials[i];
        const MaterialClass& c = classes[i];
        if (!use[i].used || use[i].skinned || use[i].uvOutside || m.splat || c.sky) continue;
        if (m.baseColorImage < 0 || static_cast<usize>(m.baseColorImage) >= images.size()) continue;
        const DecodedImage& img = images[static_cast<usize>(m.baseColorImage)];
        if (img.width == 0 || !isPow2(img.width) || !isPow2(img.height)) continue;
        const u32 big = img.width > img.height ? img.width : img.height;
        if (big > opt.maxTile || big > opt.pageSize / 2) continue;
        GroupKey k{static_cast<u8>(c.tmpl), c.doubleSided, c.depthWrite,
                   c.tmpl == MaterialTemplate::AlphaTest ? static_cast<u32>(m.alphaCutoff * 100.0f + 0.5f) : 0u};
        groups[k].push_back(i);
    }

    std::vector<i32> matRemap(matCount, -1); // material cu -> material atlas
    std::vector<float4> uvXform(matCount);   // (offsetU, offsetV, scaleU, scaleV) trong atlas
    u32 pageIndexGlobal = 0;
    for (auto& [key, mats] : groups) {
        if (mats.size() < 2) continue;
        // tile = (anh, mau) duy nhat
        std::map<TileKey, usize> tileIndex;
        std::vector<Tile> tiles;
        for (usize mi : mats) {
            const ImportedMaterial& m = scene.materials[mi];
            TileKey tk{m.baseColorImage, {}};
            for (u32 c = 0; c < 4; ++c) {
                tk.colorQ[c] = static_cast<u32>(clamp(m.baseColor[c], 0.0f, 1.0f) * 255.0f + 0.5f);
            }
            auto it = tileIndex.find(tk);
            if (it == tileIndex.end()) {
                const DecodedImage& img = images[static_cast<usize>(m.baseColorImage)];
                Tile t;
                t.key = tk;
                t.w = img.width;
                t.h = img.height;
                t.size = t.w > t.h ? t.w : t.h;
                it = tileIndex.emplace(tk, tiles.size()).first;
                tiles.push_back(t);
            }
            tiles[it->second].materials.push_back(mi);
        }
        if (tiles.size() < 2) continue; // 1 texture dung chung nhieu material: khong can atlas
        // xep lon -> nho vao cac trang
        std::vector<usize> order(tiles.size());
        for (usize i = 0; i < order.size(); ++i) order[i] = i;
        std::sort(order.begin(), order.end(), [&](usize a, usize b) { return tiles[a].size > tiles[b].size; });
        std::vector<PagePacker> pages;
        for (usize ti : order) {
            Tile& t = tiles[ti];
            bool placed = false;
            for (usize p = 0; p < pages.size() && !placed; ++p) {
                if (pages[p].alloc(t.size, t.x, t.y)) {
                    t.page = static_cast<u32>(p);
                    placed = true;
                }
            }
            if (!placed) {
                pages.emplace_back(opt.pageSize);
                pages.back().alloc(t.size, t.x, t.y);
                t.page = static_cast<u32>(pages.size() - 1);
            }
        }
        // tao anh trang + material atlas
        const usize firstPageImage = images.size();
        for (usize p = 0; p < pages.size(); ++p) {
            DecodedImage page;
            page.width = page.height = opt.pageSize;
            page.rgba.assign(static_cast<usize>(opt.pageSize) * opt.pageSize * 4, 0);
            bool anyAlpha = false;
            u64 covered = 0, total = 0;
            for (const Tile& t : tiles) {
                if (t.page != p) continue;
                const DecodedImage& src = images[static_cast<usize>(t.key.image)];
                const bool tint = t.key.colorQ[0] != 255 || t.key.colorQ[1] != 255 || t.key.colorQ[2] != 255 ||
                                  t.key.colorQ[3] != 255;
                for (u32 y = 0; y < t.h; ++y) {
                    const u8* s = src.rgba.data() + static_cast<usize>(y) * t.w * 4;
                    u8* d = page.rgba.data() + (static_cast<usize>(t.y + y) * opt.pageSize + t.x) * 4;
                    if (!tint) {
                        std::memcpy(d, s, static_cast<usize>(t.w) * 4);
                    } else {
                        for (u32 x = 0; x < t.w * 4; x += 4) {
                            for (u32 c = 0; c < 4; ++c) {
                                d[x + c] = static_cast<u8>((static_cast<u32>(s[x + c]) * t.key.colorQ[c] + 127) / 255);
                            }
                        }
                    }
                }
                anyAlpha = anyAlpha || src.hasAlpha || t.key.colorQ[3] != 255;
                const u64 px = static_cast<u64>(t.w) * t.h;
                covered += static_cast<u64>(static_cast<f64>(px) * static_cast<f64>(src.alphaCoverage));
                total += px;
                stats.tilePixels += px;
                ++stats.tiles;
            }
            page.hasAlpha = anyAlpha;
            page.alphaCoverage = total ? static_cast<f32>(static_cast<f64>(covered) / static_cast<f64>(total)) : 1.0f;
            page.pixelHash = hashCombine(hashBytes(page.rgba.data(), page.rgba.size()),
                                         (static_cast<u64>(page.width) << 32) | page.height);
            images.push_back(std::move(page));
            ImportedImage ii;
            ii.name = "atlas_" + std::string(templateString(static_cast<MaterialTemplate>(key.tmpl))) + "_" +
                      std::to_string(pageIndexGlobal);
            scene.images.push_back(ii);

            ImportedMaterial am;
            am.name = ii.name + (key.doubleSided ? "_2s" : "");
            am.baseColorImage = static_cast<i32>(firstPageImage + p);
            am.alphaMode = key.tmpl == static_cast<u8>(MaterialTemplate::AlphaTest) ? AlphaMode::Mask
                           : key.tmpl == static_cast<u8>(MaterialTemplate::AlphaBlend) ? AlphaMode::Blend
                                                                                      : AlphaMode::Opaque;
            am.alphaCutoff = key.cutoffQ ? static_cast<f32>(key.cutoffQ) / 100.0f : 0.5f;
            am.doubleSided = key.doubleSided;
            am.forceTemplate = templateString(static_cast<MaterialTemplate>(key.tmpl));
            am.forceDoubleSided = key.doubleSided ? 1 : 0;
            am.forceDepthWrite = key.depthWrite ? 1 : 0;
            const usize newMat = scene.materials.size();
            scene.materials.push_back(am);
            MaterialClass ac;
            ac.tmpl = static_cast<MaterialTemplate>(key.tmpl);
            ac.doubleSided = key.doubleSided;
            ac.depthWrite = key.depthWrite;
            ac.reason = "atlas";
            classes.push_back(ac);
            for (const Tile& t : tiles) {
                if (t.page != p) continue;
                // inset nua texel de bilinear khong lay texel tile ben canh (mip xa van co the loang nhe)
                const f32 inv = 1.0f / static_cast<f32>(opt.pageSize);
                const float4 xf{(static_cast<f32>(t.x) + 0.5f) * inv, (static_cast<f32>(t.y) + 0.5f) * inv,
                                (static_cast<f32>(t.w) - 1.0f) * inv, (static_cast<f32>(t.h) - 1.0f) * inv};
                for (usize mi : t.materials) {
                    matRemap[mi] = static_cast<i32>(newMat);
                    uvXform[mi] = xf;
                    ++stats.materialsIn;
                }
            }
            ++stats.materialsOut;
            ++stats.pages;
            ++pageIndexGlobal;
            stats.pagePixels += static_cast<u64>(opt.pageSize) * opt.pageSize;
        }
    }
    // remap UV + material cua primitive
    for (ImportedMesh& m : scene.meshes) {
        for (ImportedPrimitive& p : m.primitives) {
            if (p.material < 0 || static_cast<usize>(p.material) >= matCount) continue;
            const i32 nm = matRemap[static_cast<usize>(p.material)];
            if (nm < 0) continue;
            const float4 xf = uvXform[static_cast<usize>(p.material)];
            if (p.uv0.empty()) {
                p.uv0.assign(p.positions.size(), float2{0, 0});
            }
            for (float2& uv : p.uv0) {
                uv.x = xf.x + clamp(uv.x, 0.0f, 1.0f) * xf.z;
                uv.y = xf.y + clamp(uv.y, 0.0f, 1.0f) * xf.w;
            }
            p.material = nm;
            ++stats.primitivesRemapped;
        }
    }
}

} // namespace te::cook
