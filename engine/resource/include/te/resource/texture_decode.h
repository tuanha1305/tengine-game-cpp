#pragma once
#include <te/core/core.h>

// Giai nen texture nen bang phan mem. Chi cho desktop dev (TE_ASTC_DECODE): GPU PC (NVIDIA/AMD/Intel) khong co ASTC,
// nhung muon chay chung 1 pak voi mobile. Mobile: GPU co ASTC, khong bien dich astcenc vao runtime.
namespace te::resource {

// Co bo giai nen ASTC khong (false khi build voi TE_ASTC_DECODE=OFF, vd Android/iOS).
TE_API bool hasAstcDecoder();

// Giai nen 1 mip ASTC LDR (block blockW x blockH, 16 byte/block) -> RGBA8 (width*height*4 byte, hang lien tiep).
// srgb: du lieu ma hoa sRGB (gia tri ra giu nguyen ma hoa sRGB, khong tuyen tinh hoa).
// data phai du ceil(w/bw)*ceil(h/bh)*16 byte. Tra ve false neu khong co decoder hoac du lieu sai.
TE_API bool decodeAstcMip(u32 blockW, u32 blockH, bool srgb, const u8* data, usize size, u32 width, u32 height,
                          u8* outRgba);

} // namespace te::resource
