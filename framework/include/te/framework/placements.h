#pragma once
// Bang dat object cua editor (roadmap 64): danh sach scene prefab dat them vao zone, file text de doc/diff:
//   teplace 1 <zone>
//   <scene path> <x> <y> <z> <yaw rad> <scale> [ten]
// Viewer/game nap luc vao zone (--placements <file>), editor ghi khi "Luu". Scene path = ten asset ("scenes/npc_x").
#include <te/core/containers/span.h>
#include <te/core/containers/vector.h>
#include <te/core/math/vec.h>
#include <te/core/types.h>
#include <te/resource/asset_format.h>

namespace te::framework {

struct Placement {
    char scene[96] = {};
    char name[32] = {};
    float3 pos{0, 0, 0};
    f32 yaw = 0.0f;
    f32 scale = 1.0f;
    resource::AssetId sceneId() const noexcept;
};

struct PlacementTable {
    char zone[64] = {};
    Vector<Placement> items;
    TE_API bool parse(Span<const u8> text);  // bo qua dong hong (dem skipped)
    TE_API void write(Vector<u8>& out) const; // text UTF-8, LF
    TE_API bool load(const char* path);
    TE_API bool save(const char* path) const; // writeFileAtomic
    u32 skipped = 0;
};

} // namespace te::framework
