#pragma once
#include "cook_types.h"

namespace te::cook {

// Doc .glb/.gltf (cgltf) -> ImportedScene. Node theo thu tu cha truoc con.
bool importGltf(const char* path, ImportedScene& out);

} // namespace te::cook
