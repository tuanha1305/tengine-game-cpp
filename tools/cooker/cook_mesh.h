#pragma once
#include "cook_skeleton.h"
#include "cook_types.h"

namespace te::cook {

struct MeshCookResult {
    Vector<u8> blob;
    u64 contentHash = 0; // hash hinh hoc sau cook (dedupe)
    u32 lodCount = 1;
    u32 trianglesLod0 = 0;
    u32 vertexCount = 0;
    bool generatedNormals = false;
    AABB bounds;
    f32 skinRadius = 0.0f; // skinned: MeshHeader::skinRadius (bounds theo joint)
};

// Cach sinh LOD: Simplify = meshopt_simplify (mesh kin); Decimate = bo bot cap tam giac (quad) theo hash — cho tan la /
// alpha test (card roi, simplify tao sliver), LOD1 giu 1/2, LOD2 giu 1/4 so quad.
enum class MeshLodMode : u8 { Simplify, Decimate };

// meshoptimizer: remap/dedupe dinh -> vertex cache/overdraw/fetch -> LOD -> quantize -> blob MeshHeader.
// skin (skinned): remap index joint theo skeleton + inverse bind (dinh -> khong gian joint) -> MeshHeader::skinRadius.
// LOD: static >= 300 tri, skinned >= 3000 tri (docs/06 §7.6).
bool cookMesh(const ImportedPrimitive& prim, bool makeLods, MeshCookResult& out, const SkinCookInfo* skin = nullptr,
              MeshLodMode lodMode = MeshLodMode::Simplify);

// Cache cook tang dan: key tu toan bo du lieu dinh/index + tham so; cookMeshCached = cookMesh nhung lay/ghi cache.
class CookCache;
u64 meshCookKey(const ImportedPrimitive& prim, bool makeLods, const SkinCookInfo* skin, MeshLodMode lodMode);
bool cookMeshCached(CookCache* cache, const ImportedPrimitive& prim, bool makeLods, MeshCookResult& out, const SkinCookInfo* skin,
                    MeshLodMode lodMode, bool* fromCache);

} // namespace te::cook
