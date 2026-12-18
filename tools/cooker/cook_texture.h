#pragma once
#include "cook_types.h"

struct astcenc_context;

namespace te::cook {
class CookCache;
}

namespace te::cook {

// Anh da giai ma RGBA8.
struct DecodedImage {
    u32 width = 0, height = 0;
    std::vector<u8> rgba;
    bool hasAlpha = false; // co pixel alpha < 250
    f32 alphaCoverage = 1.0f; // ti le pixel alpha >= 128
    u64 pixelHash = 0;
};

bool decodeImage(const ImportedImage& img, DecodedImage& out);
// Thu nho (box, moi lan /2) cho den khi canh dai <= maxSize.
void downscaleToFit(DecodedImage& img, u32 maxSize);

// Dinh dang GPU dich cua texture (docs/06 §7 buoc 2: ASTC 6x6 albedo mac dinh; 4x4 chi tiet; 8x8 fx/lightmap).
enum class TexEncoding : u8 { Rgba8, Astc4x4, Astc6x6, Astc8x8 };
const char* texEncodingName(TexEncoding e);
bool parseTexEncoding(const std::string& s, TexEncoding& out); // "rgba8" | "astc4x4" | "astc6x6" | "astc8x8"

// Ma hoa texture -> blob TextureHeader + mip chain. Giu 2 context astcenc (sRGB / linear) dung lai cho moi texture;
// nen song song theo threads (astcenc chia block dong).
class TextureEncoder {
public:
    TextureEncoder(TexEncoding enc, f32 astcQuality, u32 threads);
    ~TextureEncoder();
    TextureEncoder(const TextureEncoder&) = delete;
    TextureEncoder& operator=(const TextureEncoder&) = delete;

    TexEncoding encoding() const { return m_enc; }
    // srgb=true: mau (albedo) -> format _SRGB; false: du lieu tuyen tinh (control map, mask) -> _UNORM, nen khong alpha weight.
    // Tra ve so mip; 0 neu loi.
    u32 encode(const DecodedImage& img, bool srgb, Vector<u8>& outBlob);
    // Cache cook tang dan: key = pixelHash + kich thuoc + srgb + dinh dang + chat luong; hit -> khong nen lai.
    void setCache(CookCache* cache) { m_cache = cache; }
    u32 cacheHits() const { return m_cacheHits; }

private:
    bool encodeAstcMip(bool srgb, const u8* rgba, u32 w, u32 h, u8* out, usize outSize);
    u32 encodeUncached(const DecodedImage& img, bool srgb, Vector<u8>& outBlob);
    TexEncoding m_enc;
    f32 m_quality;
    u32 m_threads;
    astcenc_context* m_ctx[2] = {nullptr, nullptr}; // [0] linear, [1] sRGB
    CookCache* m_cache = nullptr;
    u32 m_cacheHits = 0;
};

} // namespace te::cook
