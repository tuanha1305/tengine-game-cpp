#pragma once
#include "cook_types.h"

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
// Tao blob TextureHeader + mip chain RGBA8 (sRGB neu srgb=true). Tra ve so mip.
u32 buildTextureBlob(const DecodedImage& img, bool srgb, Vector<u8>& outBlob);

} // namespace te::cook
