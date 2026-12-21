#pragma once
#include "cook_types.h"

namespace te::cook {

struct MaterialClass {
    resource::MaterialTemplate tmpl = resource::MaterialTemplate::Opaque;
    bool doubleSided = false;
    bool depthWrite = true;
    bool sky = false; // doi tuong bau troi (dome, sao, mat troi/trang): renderer ve theo camera, xa vo cuc
    const char* reason = "";
};

// Phan loai theo quy uoc ten (docs/06 §5, §6.5) + thong tin alpha cua texture.
// textureHasAlpha/alphaCoverage: tu DecodedImage (coverage = ti le pixel alpha >= 128), -1 neu khong co texture.
MaterialClass classifyMaterial(const ImportedMaterial& m, bool textureHasAlpha, f32 alphaCoverage);

// Texture phu (lacmap): lightmap/mask/glow; kInvalidAssetId = khong co.
struct MaterialExtraTextures {
    resource::AssetId lightmap = resource::kInvalidAssetId;
    resource::AssetId mask = resource::kInvalidAssetId;
    resource::AssetId glow = resource::kInvalidAssetId;
    resource::AssetId nightLightmap = resource::kInvalidAssetId; // bake dem (NightBake)
    resource::AssetId nightMask = resource::kInvalidAssetId;
    resource::AssetId waveA = resource::kInvalidAssetId; // nuoc do sau mau (WaterDepth)
    resource::AssetId waveB = resource::kInvalidAssetId;
    resource::AssetId bed = resource::kInvalidAssetId;   // do sau day (WaterBed)
    resource::AssetId waterCube = resource::kInvalidAssetId;
};

// Serialize MaterialHeader.
void buildMaterialBlob(const ImportedMaterial& m, const MaterialClass& cls, resource::AssetId baseColorTexture,
                       const resource::AssetId* layerTextures, bool textureHasAlpha, Vector<u8>& outBlob,
                       const MaterialExtraTextures& extra = {});

} // namespace te::cook
