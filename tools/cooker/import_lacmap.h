#pragma once
// Cau noi lacduong-threejs (docs/02 §4.10): doc bo du lieu map da boc tu Unity cua demo three.js
// (assets/maps/<zone>.json + .bin + tex/ + environment/<zone>.json + environment/backdrops.json + cutouts.json + sky.json)
// -> ImportedScene giong nhu importGltf, nhung co them: uv1 + lightmap ST theo instance, material theo (material, trang
// lightmap) voi co cut/wind/glow, terrain splat + apron bo canh, nuoc, lop nui nen (backdrop), panorama troi va asset
// moi truong (ZoneEnv). Chi doc; khong ghi gi vao thu muc demo.
#include "cook_types.h"

namespace te::cook {

struct LacMapStats {
    u32 draws = 0, instances = 0, meshes = 0, materials = 0, lightmapped = 0, cut = 0, wind = 0, glow = 0, specular = 0;
    u32 skySkipped = 0, backdropLayers = 0, apron = 0, images = 0, missingImages = 0;
    u32 nightBake = 0, waterDepth = 0, waterCube = 0; // material co bake dem; nuoc do sau mau; trong do co cube (chua ho tro)
    bool environment = false, skybox = false, bed = false;
};

// jsonPath = <dir>/<zone>.json (zone = stem). false = loi doc/parse (da log).
bool importLacMap(const char* jsonPath, ImportedScene& out, LacMapStats& stats);

// Ten file la ban do lacduong? (<...>/assets/maps/<zone>.json co <zone>.bin canh ben)
bool isLacMapInput(const char* path);

} // namespace te::cook
