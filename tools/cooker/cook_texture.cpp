#include "cook_texture.h"

#include "cook_cache.h"

#include <te/core/hash.h>

#include <te/rhi/rhi.h>

#include <astcenc.h>
#include <stb_image.h>

#include <cstring>
#include <thread>

namespace te::cook {

bool decodeImage(const ImportedImage& img, DecodedImage& out) {
    if (img.encoded.empty()) {
        return false;
    }
    int w = 0, h = 0, comp = 0;
    stbi_uc* px = stbi_load_from_memory(img.encoded.data(), static_cast<int>(img.encoded.size()), &w, &h, &comp, 4);
    if (!px || w <= 0 || h <= 0) {
        TE_LOG_WARN("cooker", "stb_image khong giai ma duoc '%s': %s", img.name.c_str(), stbi_failure_reason());
        return false;
    }
    out.width = static_cast<u32>(w);
    out.height = static_cast<u32>(h);
    const usize n = static_cast<usize>(w) * static_cast<usize>(h) * 4;
    out.rgba.assign(px, px + n);
    stbi_image_free(px);
    u64 opaque = 0, covered = 0;
    const usize count = n / 4;
    for (usize i = 0; i < count; ++i) {
        const u8 a = out.rgba[i * 4 + 3];
        opaque += a >= 250 ? 1u : 0u;
        covered += a >= 128 ? 1u : 0u;
    }
    out.hasAlpha = opaque != count;
    out.alphaCoverage = count ? static_cast<f32>(covered) / static_cast<f32>(count) : 1.0f;
    out.pixelHash = hashCombine(hashBytes(out.rgba.data(), out.rgba.size()),
                                (static_cast<u64>(out.width) << 32) | out.height);
    return true;
}

namespace {

// Box filter 2x2 (canh le: pixel cuoi lap lai). Khong gamma-correct (du cho albedo mobile; sRGB-aware sau).
void halve(const u8* src, u32 sw, u32 sh, u8* dst, u32 dw, u32 dh) {
    for (u32 y = 0; y < dh; ++y) {
        const u32 sy0 = y * 2, sy1 = sy0 + 1 < sh ? sy0 + 1 : sy0;
        for (u32 x = 0; x < dw; ++x) {
            const u32 sx0 = x * 2, sx1 = sx0 + 1 < sw ? sx0 + 1 : sx0;
            const u8* p00 = src + (sy0 * sw + sx0) * 4;
            const u8* p01 = src + (sy0 * sw + sx1) * 4;
            const u8* p10 = src + (sy1 * sw + sx0) * 4;
            const u8* p11 = src + (sy1 * sw + sx1) * 4;
            u8* d = dst + (y * dw + x) * 4;
            for (u32 c = 0; c < 4; ++c) {
                d[c] = static_cast<u8>((static_cast<u32>(p00[c]) + p01[c] + p10[c] + p11[c] + 2) / 4);
            }
        }
    }
}

} // namespace

void downscaleToFit(DecodedImage& img, u32 maxSize) {
    while (img.width > maxSize || img.height > maxSize) {
        const u32 dw = img.width > 1 ? img.width / 2 : 1, dh = img.height > 1 ? img.height / 2 : 1;
        std::vector<u8> dst(static_cast<usize>(dw) * dh * 4);
        halve(img.rgba.data(), img.width, img.height, dst.data(), dw, dh);
        img.rgba.swap(dst);
        img.width = dw;
        img.height = dh;
    }
}

const char* texEncodingName(TexEncoding e) {
    switch (e) {
    case TexEncoding::Rgba8: return "rgba8";
    case TexEncoding::Astc4x4: return "astc4x4";
    case TexEncoding::Astc6x6: return "astc6x6";
    case TexEncoding::Astc8x8: return "astc8x8";
    }
    return "?";
}

bool parseTexEncoding(const std::string& s, TexEncoding& out) {
    if (s == "rgba8") out = TexEncoding::Rgba8;
    else if (s == "astc4x4") out = TexEncoding::Astc4x4;
    else if (s == "astc6x6") out = TexEncoding::Astc6x6;
    else if (s == "astc8x8") out = TexEncoding::Astc8x8;
    else return false;
    return true;
}

namespace {

u32 blockDim(TexEncoding e) {
    switch (e) {
    case TexEncoding::Astc4x4: return 4;
    case TexEncoding::Astc6x6: return 6;
    case TexEncoding::Astc8x8: return 8;
    case TexEncoding::Rgba8: break;
    }
    return 1;
}

rhi::Format gpuFormat(TexEncoding e, bool srgb) {
    switch (e) {
    case TexEncoding::Astc4x4: return srgb ? rhi::Format::ASTC_4x4_SRGB : rhi::Format::ASTC_4x4_UNORM;
    case TexEncoding::Astc6x6: return srgb ? rhi::Format::ASTC_6x6_SRGB : rhi::Format::ASTC_6x6_UNORM;
    case TexEncoding::Astc8x8: return srgb ? rhi::Format::ASTC_8x8_SRGB : rhi::Format::ASTC_8x8_UNORM;
    case TexEncoding::Rgba8: break;
    }
    return srgb ? rhi::Format::RGBA8_SRGB : rhi::Format::RGBA8_UNORM;
}

} // namespace

TextureEncoder::TextureEncoder(TexEncoding enc, f32 astcQuality, u32 threads)
    : m_enc(enc), m_quality(astcQuality), m_threads(threads == 0 ? 1u : threads) {
    if (m_enc == TexEncoding::Rgba8) {
        return;
    }
    const u32 b = blockDim(m_enc);
    for (u32 i = 0; i < 2; ++i) {
        astcenc_config cfg{};
        // [1] albedo sRGB: sai so tinh trong khong gian sRGB; alpha weight -> uu tien RGB noi alpha cao (bien la/luoi).
        // [0] du lieu linear (control map splat, sau nay normal/mask): KHONG alpha weight, vi kenh A la du lieu
        //     (alpha weight lam RGB sup ve 0 o block alpha ~ 0 -> trong so lop sai).
        astcenc_error err = astcenc_config_init(i ? ASTCENC_PRF_LDR_SRGB : ASTCENC_PRF_LDR, b, b, 1, m_quality,
                                                i ? ASTCENC_FLG_USE_ALPHA_WEIGHT : 0u, &cfg);
        if (err == ASTCENC_SUCCESS) {
            err = astcenc_context_alloc(&cfg, m_threads, &m_ctx[i]);
        }
        if (err != ASTCENC_SUCCESS) {
            TE_LOG_ERROR("cooker", "astcenc %ux%u: %s", b, b, astcenc_get_error_string(err));
            m_ctx[i] = nullptr;
        }
    }
}

TextureEncoder::~TextureEncoder() {
    for (astcenc_context* c : m_ctx) {
        if (c) {
            astcenc_context_free(c);
        }
    }
}

bool TextureEncoder::encodeAstcMip(bool srgb, const u8* rgba, u32 w, u32 h, u8* out, usize outSize) {
    astcenc_context* ctx = m_ctx[srgb ? 1 : 0];
    if (!ctx) {
        return false;
    }
    void* slices[1] = {const_cast<u8*>(rgba)};
    astcenc_image img{};
    img.dim_x = w;
    img.dim_y = h;
    img.dim_z = 1;
    img.data_type = ASTCENC_TYPE_U8;
    img.data = slices;
    const astcenc_swizzle swz{ASTCENC_SWZ_R, ASTCENC_SWZ_G, ASTCENC_SWZ_B, ASTCENC_SWZ_A};
    // Mip nho: 1 thread (tranh chi phi tao thread lon hon viec nen).
    const u32 n = (static_cast<u64>(w) * h >= 64 * 64) ? m_threads : 1u;
    astcenc_error errs[64] = {};
    const u32 count = n > 64 ? 64 : n;
    if (count == 1) {
        errs[0] = astcenc_compress_image(ctx, &img, &swz, out, outSize, 0);
    } else {
        std::vector<std::thread> workers;
        workers.reserve(count - 1);
        for (u32 t = 1; t < count; ++t) {
            workers.emplace_back([&, t] { errs[t] = astcenc_compress_image(ctx, &img, &swz, out, outSize, t); });
        }
        errs[0] = astcenc_compress_image(ctx, &img, &swz, out, outSize, 0);
        for (std::thread& th : workers) {
            th.join();
        }
    }
    astcenc_compress_reset(ctx);
    for (u32 t = 0; t < count; ++t) {
        if (errs[t] != ASTCENC_SUCCESS) {
            TE_LOG_ERROR("cooker", "astcenc nen %ux%u: %s", w, h, astcenc_get_error_string(errs[t]));
            return false;
        }
    }
    return true;
}

u32 TextureEncoder::encode(const DecodedImage& img, bool srgb, Vector<u8>& outBlob) {
    using namespace resource;
    u64 cacheKey = 0;
    if (m_cache && m_cache->enabled()) {
        cacheKey = hashCombine(img.pixelHash, (static_cast<u64>(img.width) << 32) | img.height);
        cacheKey = hashCombine(cacheKey, (static_cast<u64>(srgb ? 1 : 0) << 16) | (static_cast<u64>(m_enc) << 8) |
                                             static_cast<u64>(img.hasAlpha ? 1 : 0));
        cacheKey = hashCombine(cacheKey, static_cast<u64>(m_quality * 1000.0f));
        cacheKey = hashCombine(cacheKey, (static_cast<u64>(kAssetVersion) << 32) | 0x7465780000000001ull); // 'tex' v1
        if (m_cache->get(cacheKey, outBlob) && outBlob.size() >= sizeof(TextureHeader)) {
            TextureHeader cached;
            std::memcpy(&cached, outBlob.data(), sizeof(cached));
            if (cached.header.type == static_cast<u16>(AssetType::Texture) && cached.header.version == kAssetVersion) {
                ++m_cacheHits;
                return cached.mipCount;
            }
        }
    }
    const u32 mips = encodeUncached(img, srgb, outBlob);
    if (mips && cacheKey) {
        m_cache->put(cacheKey, outBlob.span());
    }
    return mips;
}

u32 TextureEncoder::encodeUncached(const DecodedImage& img, bool srgb, Vector<u8>& outBlob) {
    using namespace resource;
    TextureHeader h;
    h.header.type = static_cast<u16>(AssetType::Texture);
    h.header.flags = (srgb ? TextureFlag_Srgb : 0u) | (img.hasAlpha ? TextureFlag_HasAlpha : 0u) |
                     ((!isPow2(img.width) || !isPow2(img.height)) ? TextureFlag_NonPow2 : 0u);
    h.width = static_cast<u16>(img.width);
    h.height = static_cast<u16>(img.height);
    const rhi::Format fmt = gpuFormat(m_enc, srgb);
    h.format = static_cast<u8>(fmt);
    // mip chain RGBA8
    std::vector<std::vector<u8>> mips;
    mips.emplace_back(img.rgba);
    std::vector<u32> mw{img.width}, mh{img.height};
    u32 w = img.width, hgt = img.height;
    while ((w > 1 || hgt > 1) && mips.size() < kTextureMaxMips) {
        const u32 dw = w > 1 ? w / 2 : 1, dh = hgt > 1 ? hgt / 2 : 1;
        std::vector<u8> dst(static_cast<usize>(dw) * dh * 4);
        halve(mips.back().data(), w, hgt, dst.data(), dw, dh);
        mips.emplace_back(std::move(dst));
        mw.push_back(dw);
        mh.push_back(dh);
        w = dw;
        hgt = dh;
    }
    // ma hoa
    if (m_enc != TexEncoding::Rgba8) {
        for (usize i = 0; i < mips.size(); ++i) {
            const usize bytes = static_cast<usize>(rhi::formatMipBytes(fmt, mw[i], mh[i]));
            std::vector<u8> enc(bytes);
            if (!encodeAstcMip(srgb, mips[i].data(), mw[i], mh[i], enc.data(), bytes)) {
                return 0;
            }
            mips[i].swap(enc);
        }
    }
    h.mipCount = static_cast<u8>(mips.size());
    u32 offset = static_cast<u32>(alignUp(sizeof(TextureHeader), static_cast<usize>(16)));
    for (usize i = 0; i < mips.size(); ++i) {
        h.mipOffset[i] = offset;
        h.mipSize[i] = static_cast<u32>(mips[i].size());
        offset = alignUp(offset + h.mipSize[i], 16u);
        h.dataSize += h.mipSize[i];
    }
    h.header.size = offset;
    outBlob.clear();
    outBlob.resize(offset, 0);
    std::memcpy(outBlob.data(), &h, sizeof(h));
    for (usize i = 0; i < mips.size(); ++i) {
        std::memcpy(outBlob.data() + h.mipOffset[i], mips[i].data(), mips[i].size());
    }
    return h.mipCount;
}

} // namespace te::cook
