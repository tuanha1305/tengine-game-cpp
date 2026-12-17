// Giai nen ASTC phan mem (desktop dev) + helper format RHI.
#include <doctest/doctest.h>

#include <te/resource/texture_decode.h>
#include <te/rhi/rhi.h>

#include <cstring>

using namespace te;

TEST_CASE("rhi: formatBlockInfo / formatMipBytes / deviceSupportsFormat") {
    u32 bw, bh, bytes;
    rhi::formatBlockInfo(rhi::Format::RGBA8_SRGB, bw, bh, bytes);
    CHECK(bw == 1);
    CHECK(bytes == 4);
    rhi::formatBlockInfo(rhi::Format::ASTC_6x6_SRGB, bw, bh, bytes);
    CHECK(bw == 6);
    CHECK(bh == 6);
    CHECK(bytes == 16);
    CHECK(rhi::formatMipBytes(rhi::Format::ASTC_6x6_SRGB, 1024, 1024) == 171u * 171u * 16u);
    CHECK(rhi::formatMipBytes(rhi::Format::ASTC_6x6_SRGB, 1, 1) == 16u);
    CHECK(rhi::formatMipBytes(rhi::Format::ETC2_RGB8_SRGB, 5, 5) == 4u * 8u);
    CHECK(rhi::formatMipBytes(rhi::Format::RGBA8_UNORM, 3, 2) == 24u);
    CHECK(rhi::isSrgbFormat(rhi::Format::ASTC_4x4_SRGB));
    CHECK_FALSE(rhi::isSrgbFormat(rhi::Format::ASTC_4x4_UNORM));

    rhi::DeviceCaps caps;
    caps.astc = false;
    caps.etc2 = true;
    caps.bc = false;
    CHECK(rhi::deviceSupportsFormat(caps, rhi::Format::RGBA8_SRGB));
    CHECK(rhi::deviceSupportsFormat(caps, rhi::Format::ETC2_RGBA8_SRGB));
    CHECK_FALSE(rhi::deviceSupportsFormat(caps, rhi::Format::ASTC_6x6_SRGB));
    CHECK_FALSE(rhi::deviceSupportsFormat(caps, rhi::Format::BC7_RGBA_UNORM));
    caps.astc = true;
    CHECK(rhi::deviceSupportsFormat(caps, rhi::Format::ASTC_8x8_UNORM));
}

namespace {

// Block ASTC "void-extent" LDR: toan block 1 mau (R,G,B,A 16 bit UNORM). Bit 0-8 = 0x1FC, bit 9 = 0 (LDR),
// bit 10-11 = 11b, bit 12-63 = toa do extent (toan 1 = bo qua), bit 64-127 = mau.
void voidExtentBlock(u8 r, u8 g, u8 b, u8 a, u8 out[16]) {
    out[0] = 0xFC;
    out[1] = 0xFD;
    for (int i = 2; i < 8; ++i) {
        out[i] = 0xFF;
    }
    const u8 c[4] = {r, g, b, a};
    for (int i = 0; i < 4; ++i) {
        out[8 + i * 2] = c[i];     // 16 bit = c * 257 -> byte thap = c, byte cao = c
        out[8 + i * 2 + 1] = c[i];
    }
}

} // namespace

TEST_CASE("resource: decodeAstcMip void-extent") {
    if (!resource::hasAstcDecoder()) {
        MESSAGE("TE_ASTC_DECODE tat -> bo qua");
        return;
    }
    // 2 block 6x6 ngang (w=12, h=6) + anh le 7x5 (1 block du, 1 block thieu)
    u8 blocks[32];
    voidExtentBlock(200, 100, 50, 255, blocks);
    voidExtentBlock(10, 20, 30, 128, blocks + 16);
    u8 rgba[12 * 6 * 4];
    REQUIRE(resource::decodeAstcMip(6, 6, true, blocks, sizeof(blocks), 12, 6, rgba));
    CHECK(rgba[0] == 200);
    CHECK(rgba[1] == 100);
    CHECK(rgba[2] == 50);
    CHECK(rgba[3] == 255);
    const u8* p = rgba + (5 * 12 + 11) * 4; // goc duoi phai -> block 2
    CHECK(p[0] == 10);
    CHECK(p[1] == 20);
    CHECK(p[2] == 30);
    CHECK(p[3] == 128);

    u8 small[7 * 5 * 4];
    REQUIRE(resource::decodeAstcMip(6, 6, false, blocks, sizeof(blocks), 7, 5, small));
    CHECK(small[(4 * 7 + 6) * 4 + 0] == 10);
    CHECK(small[(0 * 7 + 0) * 4 + 0] == 200);

    // thieu du lieu -> false
    CHECK_FALSE(resource::decodeAstcMip(6, 6, true, blocks, 16, 12, 6, rgba));
}
