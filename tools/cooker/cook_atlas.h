#pragma once
// Gop material theo shader class -> atlas texture (docs/06 §7 buoc 7). Chay tren ImportedScene sau khi giai ma anh va
// phan loai material, truoc khi cook mesh: them anh trang atlas + material atlas vao scene, remap UV primitive sang
// material atlas. Material/anh cu khong con duoc tham chieu se bi bo o buoc cook (chi cook material/anh dang dung).
#include "cook_material.h"
#include "cook_texture.h"
#include "cook_types.h"

namespace te::cook {

struct AtlasOptions {
    u32 pageSize = 2048;  // canh trang atlas (pow2)
    u32 maxTile = 1024;   // texture lon hon khong atlas
    f32 uvEpsilon = 0.02f; // UV ngoai [-eps, 1+eps] = tiling -> khong atlas
    // HLOD atlas: chi xet/remap prim cua mesh co meshMask[i] != 0 (material goc van duoc prim khac dung); tile downscale
    // ve <= tileDownscale (0 = giu); mergeSideFlags: nhom chi theo template (ep 2 mat, ghi depth, cutoff 0.5).
    const std::vector<u8>* meshMask = nullptr;
    u32 tileDownscale = 0;
    bool mergeSideFlags = false;
    // Material UV tiling: thay vi bo, lap san texture vao tile theo vung UV [min,max] cua material (toi da maxRepeats
    // lan) roi remap UV ve [0,1] (proxy xa, chap nhan mat chi tiet).
    bool wrapTiledUv = false;
    f32 maxRepeats = 32.0f;
    const char* namePrefix = "atlas";
};

struct AtlasStats {
    u32 pages = 0, materialsIn = 0, materialsOut = 0, tiles = 0, primitivesRemapped = 0;
    u64 pagePixels = 0, tilePixels = 0; // de bao do day (fill)
};

// images: anh da giai ma (index = scene.images index; anh loi -> width 0). Them trang atlas vao images + scene.images,
// material atlas vao scene.materials (classes duoc noi them tuong ung).
void buildAtlases(ImportedScene& scene, std::vector<DecodedImage>& images, std::vector<MaterialClass>& classes,
                  const AtlasOptions& opt, AtlasStats& stats);

} // namespace te::cook
