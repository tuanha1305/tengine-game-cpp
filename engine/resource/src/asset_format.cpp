#include <te/resource/asset_format.h>
#include <te/resource/character.h>

#include <te/core/hash.h>

namespace te::resource {

bool character::Definition::decode(Span<const u8> blob, Definition& out) noexcept {
    if (blob.size() != sizeof(Definition) || !detail::checkHeader(blob, AssetType::Character, sizeof(Definition)))
        return false;
    Definition d;
    std::memcpy(&d, blob.data(), sizeof(d));
    if (!d.driver || d.count > kMaxItems || !d.graph.get(State::Idle).clip ||
        !(d.graph.walkSpeed > 0 && d.graph.runSpeed > d.graph.walkSpeed && std::isfinite(d.graph.runSpeed))) return false;
    for (const Motion& m : d.graph.motions) {
        if (!(m.duration >= 0.001f && m.duration <= 86400 && m.speed > 0 && m.speed <= 100 &&
              m.fade >= 0 && m.fade <= 60) || m.markerCount > kMaxMarkers || m.loop > 1 || m.additive > 1 ||
              m.rootMotion > 1) return false;
        f32 before = 0;
        for (u32 i = 0; i < m.markerCount; ++i) {
            const Marker& e = m.markers[i];
            if (e.cue >= Cue::Count || !(e.phase >= before && e.phase < 1)) return false;
            before = e.phase;
        }
    }
    for (u32 i = 0; i < d.count; ++i) {
        const Item& item = d.items[i];
        if (!item.key || !item.part.scene || item.slot >= PartSlot::Count || item.initial > 1) return false;
        for (const float4& r : item.part.offset.r)
            if (!std::isfinite(r.x) || !std::isfinite(r.y) || !std::isfinite(r.z) || !std::isfinite(r.w)) return false;
        for (u32 j = 0; j < i; ++j) {
            const Item& prev = d.items[j];
            if (item.key == prev.key || (item.initial && prev.initial && prev.slot == item.slot)) return false;
        }
    }
    out = d;
    return true;
}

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
    case AssetType::Character: return "character";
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
