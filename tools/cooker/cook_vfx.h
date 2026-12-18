#pragma once
// VFX XML -> asset VfxEffect (docs/02 §4.9): <Effect name> chua nhieu <Emitter .../>; thuoc tinh -> VfxEmitterData
// (pham vi "a,b", gradient mau "#RRGGBBAA > #RRGGBBAA > ...", flipbook "CxR@fps"). texture="@tex/<ten>" -> file
// <thu muc>/<ten>.png -> asset Texture "vfx/<ten>" (RGBA8 + mip). mesh="<file.glb>" (tuong doi thu muc XML) -> primitive
// dau tien -> asset Mesh "vfx/mesh/<stem>". Asset hieu ung: "vfx/<stem xml>".
#include "cook_texture.h"
#include "cook_types.h"

#include <te/resource/manifest.h>

#include <string>

namespace te::cook {

struct VfxCookStats {
    u32 effects = 0, emitters = 0, textures = 0, meshes = 0, missing = 0, errors = 0;
    u64 bytes = 0;
    f64 ms = 0.0;
};

// path = file .xml hoac thu muc (quet 1 cap). false = co loi.
bool cookVfx(const std::string& path, resource::PakSetWriter& pak, TextureEncoder& rgba8, VfxCookStats& stats);

} // namespace te::cook
