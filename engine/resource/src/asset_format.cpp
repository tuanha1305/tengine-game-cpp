#include <te/resource/asset_format.h>

#include <te/core/hash.h>

namespace te::resource {

const char* assetTypeName(AssetType t) {
    switch (t) {
    case AssetType::Texture: return "texture";
    case AssetType::Mesh: return "mesh";
    case AssetType::Material: return "material";
    case AssetType::Scene: return "scene";
    case AssetType::Skeleton: return "skeleton";
    case AssetType::Animation: return "animation";
    case AssetType::SpawnTable: return "spawn_table";
    case AssetType::Collision: return "collision";
    case AssetType::NavMesh: return "navmesh";
    case AssetType::AudioClip: return "audioclip";
    case AssetType::AudioBank: return "audiobank";
    case AssetType::Script: return "script";
    case AssetType::Font: return "font";
    case AssetType::UiLayout: return "uilayout";
    case AssetType::VfxEffect: return "vfx";
    case AssetType::LightBake: return "light";
    case AssetType::ZoneEnv: return "env";
    default: return "unknown";
    }
}

const char* materialTemplateName(MaterialTemplate t) {
    switch (t) {
    case MaterialTemplate::Opaque: return "opaque";
    case MaterialTemplate::AlphaTest: return "alpha_test";
    case MaterialTemplate::AlphaBlend: return "alpha_blend";
    case MaterialTemplate::Additive: return "additive";
    case MaterialTemplate::Unlit: return "unlit";
    case MaterialTemplate::Water: return "water";
    default: return "?";
    }
}

AssetId makeAssetId(const char* logicalPath, usize len) {
    u64 h = kFnvOffset64;
    for (usize i = 0; i < len; ++i) {
        char c = logicalPath[i];
        if (c == '\\') {
            c = '/';
        } else if (c >= 'A' && c <= 'Z') {
            c = static_cast<char>(c - 'A' + 'a');
        }
        h ^= static_cast<u8>(c);
        h *= kFnvPrime64;
    }
    return h == 0 ? 1 : h;
}

AssetId makeAssetId(const char* logicalPath) { return makeAssetId(logicalPath, cstrLen(logicalPath)); }

} // namespace te::resource
