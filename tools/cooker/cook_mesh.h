#pragma once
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
};

// meshoptimizer: remap/dedupe dinh -> vertex cache/overdraw/fetch -> LOD -> quantize -> blob MeshHeader.
bool cookMesh(const ImportedPrimitive& prim, bool makeLods, MeshCookResult& out);

} // namespace te::cook
