#pragma once
// File override theo ten node: gan texture/material cho mesh thieu material (Unity Terrain, water, skybox...).
#include "cook_types.h"

namespace te::cook {

struct NodeOverride {
    std::string node;
    std::string texture; // ten file trong textureDir (rong = khong doi)
    std::string tmpl;    // opaque|alpha_test|alpha_blend|additive|unlit|water (rong = tu phan loai)
    float4 color{1, 1, 1, 1};
    bool hasColor = false;
    bool skip = false;
    std::string layers[4]; // splat: texture= la control map, layers=a,b,c,d tiling=x,y,z,w
    float4 tiling{16, 16, 16, 16};
    bool hasTiling = false;
    bool splat = false;
};

bool loadOverrides(const char* path, std::vector<NodeOverride>& out);
// Ap dung vao scene da import: tao material/image moi, gan cho primitive cua mesh node (clone mesh neu dung chung).
void applyOverrides(const std::vector<NodeOverride>& ov, const std::string& textureDir, ImportedScene& scene);

} // namespace te::cook
