#pragma once
#include <te/resource/asset_views.h>
#include <cmath>

namespace te::resource::character {

enum class State : u8 { Idle, Walk, Run, Attack, Skill, Hit, Death, Count };
enum class Cue : u8 { Footstep, Sound, Effect, Impact, Count };
inline constexpr u32 kStates = static_cast<u32>(State::Count);
inline constexpr u32 kMaxMarkers = 12;
struct Marker {
    resource::AssetId asset = 0;
    f32 phase = 0; // [0,1), sorted, emitted once on crossing
    Cue cue = Cue::Footstep;
    u8 reserved[3]{};
};
struct Motion {
    resource::AssetId clip = 0;
    u64 maskRoot = 0; // zero: whole skeleton
    f32 duration = 1, speed = 1, fade = 0.15f;
    u8 markerCount = 0;
    u8 loop = 0, additive = 0, rootMotion = 0;
    Marker markers[kMaxMarkers]{};
};
struct Graph {
    Motion motions[kStates]{};
    f32 walkSpeed = 1.5f, runSpeed = 5;
    const Motion& get(State state) const { return motions[static_cast<u32>(state)]; }
};

enum class PartSlot : u8 { Body, Head, Face, Hair, Clothes, Weapon, Accessory, Count };
struct Equipment {
    resource::AssetId scene = 0;
    u64 socket = 0; // fnv1a64, 0 = skinned
    float3x4 offset = float3x4::identity();
};

inline constexpr u32 kMaxItems = 32;
struct Item {
    Equipment part;
    u64 key = 0;
    PartSlot slot = PartSlot::Body;
    u8 initial = 0;
    u8 reserved[6]{};
};

struct Definition {
    AssetHeader header;
    AssetId driver = 0;
    u32 count = 0;
    u32 reserved = 0;
    Graph graph;
    u64 padding = 0;
    Item items[kMaxItems]{};

    TE_API static bool decode(Span<const u8> blob, Definition& out) noexcept;
    const Item* find(u64 key) const noexcept {
        for (u32 i = 0; i < count; ++i) if (items[i].key == key) return &items[i];
        return nullptr;
    }
};
static_assert(sizeof(Marker) == 16 && sizeof(Motion) == 224 && sizeof(Item) == 80);
static_assert(sizeof(Definition) == 32 + 224 * kStates + 8 + 8 + kMaxItems * 80);
} // namespace te::resource::character
