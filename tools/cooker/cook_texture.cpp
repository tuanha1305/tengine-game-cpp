#include "cook_texture.h"

#include <te/rhi/rhi.h>

#include <stb_image.h>

#include <cstring>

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

u32 buildTextureBlob(const DecodedImage& img, bool srgb, Vector<u8>& outBlob) {
    using namespace resource;
    TextureHeader h;
    h.header.type = static_cast<u16>(AssetType::Texture);
    h.header.flags = (srgb ? TextureFlag_Srgb : 0u) | (img.hasAlpha ? TextureFlag_HasAlpha : 0u) |
                     ((!isPow2(img.width) || !isPow2(img.height)) ? TextureFlag_NonPow2 : 0u);
    h.width = static_cast<u16>(img.width);
    h.height = static_cast<u16>(img.height);
    h.format = static_cast<u8>(srgb ? rhi::Format::RGBA8_SRGB : rhi::Format::RGBA8_UNORM);
    // mip chain
    std::vector<std::vector<u8>> mips;
    mips.emplace_back(img.rgba);
    u32 w = img.width, hgt = img.height;
    while ((w > 1 || hgt > 1) && mips.size() < kTextureMaxMips) {
        const u32 dw = w > 1 ? w / 2 : 1, dh = hgt > 1 ? hgt / 2 : 1;
        std::vector<u8> dst(static_cast<usize>(dw) * dh * 4);
        halve(mips.back().data(), w, hgt, dst.data(), dw, dh);
        mips.emplace_back(std::move(dst));
        w = dw;
        hgt = dh;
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
