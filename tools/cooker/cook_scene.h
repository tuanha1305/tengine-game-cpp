#pragma once
#include "cook_types.h"

#include <te/resource/pak.h>

namespace te::cook {

struct CookReport {
    TextureStats tex;
    MeshStats mesh;
    u32 nodes = 0, renderables = 0, materials = 0;
    u32 materialsByTemplate[static_cast<usize>(resource::MaterialTemplate::Count)] = {};
    u64 pakBytes = 0, rawBytes = 0;
};

// Cook 1 glTF -> cac asset (texture/mesh/material/scene) them vao pak writer.
// Dedupe texture (theo hash pixel) va mesh (theo hash blob) qua cache dung chung nhieu file.
class SceneCooker {
public:
    explicit SceneCooker(const Options& opt) : m_opt(opt) {}
    bool cook(const ImportedScene& scene, resource::PakWriter& pak, CookReport& report);

private:
    const Options& m_opt;
    HashMap<u64, resource::AssetId> m_textureByHash; // pixelHash -> asset id
    HashMap<u64, resource::AssetId> m_meshByHash;    // contentHash -> asset id
};

} // namespace te::cook
