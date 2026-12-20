#pragma once
#include "cook_light.h"
#include "cook_physics.h"
#include "cook_spawns.h"
#include "cook_texture.h"
#include "cook_types.h"

#include <te/resource/manifest.h>
#include <te/resource/pak.h>

namespace te::cook {

class CookCache;
// So thread cook (0 = so core may, toi thieu 4 khi khong biet).
u32 cookThreadCount(u32 requested);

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
    SceneCooker(const Options& opt, TextureEncoder& texEncoder) : m_opt(opt), m_texEncoder(texEncoder) {}
    // scene bi sua tai cho (atlas/merge them anh, material, mesh, node).
    bool cook(ImportedScene& scene, resource::PakSetWriter& pak, CookReport& report);
    // Bang spawn (--spawns): zone trung ten scene -> cook ngay trong cook() (do nen bang tam giac cua zone).
    void setSpawns(const std::vector<SpawnSource>* spawns) { m_spawns = spawns; }
    bool spawnCooked(const std::string& zone) const {
        for (const std::string& z : m_spawnZonesDone) if (z == zone) return true;
        return false;
    }
    SpawnCookStats& spawnStats() { return m_spawnStats; }
    const PhysicsCookStats& physicsStats() const { return m_physicsStats; }
    const LightBakeStats& lightStats() const { return m_lightStats; }
    // Cache cook tang dan cho mesh (texture qua TextureEncoder::setCache).
    void setCache(CookCache* cache) { m_cache = cache; }

private:
    const Options& m_opt;
    const std::vector<SpawnSource>* m_spawns = nullptr;
    std::vector<std::string> m_spawnZonesDone;
    SpawnCookStats m_spawnStats;
    PhysicsCookStats m_physicsStats;
    LightBakeStats m_lightStats;
    TextureEncoder& m_texEncoder;
    TextureEncoder m_rawEncoder{TexEncoding::Rgba8, 0.0f, 1}; // ImportedImage::raw (bed depth hi/lo): RGBA8 khong nen
    CookCache* m_cache = nullptr;
    HashMap<u64, resource::AssetId> m_textureByHash; // pixelHash -> asset id
    HashMap<u64, resource::AssetId> m_meshByHash;    // contentHash -> asset id
    HashMap<u64, resource::AssetId> m_skeletonByHash;
    HashMap<u64, resource::AssetId> m_animationByHash;
};

} // namespace te::cook
