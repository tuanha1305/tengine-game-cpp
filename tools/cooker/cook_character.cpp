#include "cook_character.h"
#include <te/core/hash.h>
#include <te/core/log.h>
#include <te/resource/character.h>
#include <pugixml.hpp>
#include <cstring>
#include <string>

namespace te::cook {
using namespace resource;
namespace {
template <usize N>
u32 indexOf(const char* text, const char* const (&names)[N]) {
    for (u32 i = 0; i < N; ++i) if (!std::strcmp(text, names[i])) return i;
    return static_cast<u32>(N);
}
u64 hash(pugi::xml_attribute attr) {
    return *attr.value() ? fnv1a64(attr.value()) : 0;
}
AssetId asset(pugi::xml_attribute attr) {
    return *attr.value() ? makeAssetId(attr.value()) : 0;
}
} // namespace

bool cookCharacter(const char* filename, PakSetWriter& pak) {
    using namespace character;
    constexpr const char* states[] = {"idle", "walk", "run", "attack", "skill", "hit", "death"};
    constexpr const char* slots[] = {"body", "head", "face", "hair", "clothes", "weapon", "accessory"};
    constexpr const char* cues[] = {"footstep", "sound", "effect", "impact"};
    pugi::xml_document doc;
    if (!doc.load_file(filename)) return false;
    const auto root = doc.child("Character");
    if (!*root.attribute("name").value()) return false;
    Definition d;
    d.header.type = static_cast<u16>(AssetType::Character);
    d.header.size = sizeof(d);
    d.driver = asset(root.attribute("driver"));
    if (!pak.contains(d.driver)) return false;
    d.graph.walkSpeed = root.attribute("walkSpeed").as_float(d.graph.walkSpeed);
    d.graph.runSpeed = root.attribute("runSpeed").as_float(d.graph.runSpeed);
    for (const auto node : root.children()) {
        if (!std::strcmp(node.name(), "Motion")) {
            const u32 index = indexOf(node.attribute("state").value(), states);
            if (index >= kStates) return false;
            Motion& m = d.graph.motions[index];
            if (m.clip) return false;
            m.clip = asset(node.attribute("clip"));
            if (!pak.contains(m.clip)) {
                TE_LOG_ERROR("cooker", "missing animation '%s'", node.attribute("clip").value());
                return false;
            }
            m.maskRoot = hash(node.attribute("mask"));
            m.duration = node.attribute("duration").as_float();
            m.speed = node.attribute("speed").as_float(1);
            m.fade = node.attribute("fade").as_float(0.15f);
            m.loop = node.attribute("loop").as_bool(index < 3);
            m.rootMotion = node.attribute("rootMotion").as_bool();
            m.additive = node.attribute("additive").as_bool();
            for (const auto event : node.children()) {
                if (std::strcmp(event.name(), "Event") || m.markerCount >= kMaxMarkers) return false;
                Marker& marker = m.markers[m.markerCount++];
                marker.cue = static_cast<Cue>(indexOf(event.attribute("type").value(), cues));
                marker.phase = event.attribute("phase").as_float(-1);
                marker.asset = asset(event.attribute("asset"));
            }
        } else if (!std::strcmp(node.name(), "Part")) {
            if (d.count == kMaxItems) return false;
            auto& item = d.items[d.count++];
            item.key = hash(node.attribute("name"));
            item.slot = static_cast<PartSlot>(indexOf(node.attribute("slot").value(), slots));
            item.initial = node.attribute("initial").as_bool();
            item.part.scene = asset(node.attribute("scene"));
            if (!pak.contains(item.part.scene)) return false;
            item.part.socket = hash(node.attribute("socket"));
            const float3 pos(node.attribute("x").as_float(), node.attribute("y").as_float(), node.attribute("z").as_float());
            const quat rot = quat::fromEulerYXZ(radians(node.attribute("pitch").as_float()), radians(node.attribute("yaw").as_float()),
                                                radians(node.attribute("roll").as_float()));
            const f32 scale = node.attribute("scale").as_float(1);
            if (!(scale > 0)) return false;
            item.part.offset = float3x4::trs(pos, rot, float3(scale, scale, scale));
        } else return false;
    }
    const Span<const u8> bytes(reinterpret_cast<const u8*>(&d), sizeof(d));
    Definition check;
    if (!Definition::decode(bytes, check)) return false;
    const std::string path = std::string("characters/") + root.attribute("name").value();
    TE_LOG_INFO("cooker", "character '%s': %u parts", path.c_str(), d.count);
    return pak.add(path.c_str(), AssetType::Character, bytes);
}
} // namespace te::cook
