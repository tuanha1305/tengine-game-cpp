#pragma once
// Kieu trung gian cua cooker (sau import, truoc serialize). Tool offline: dung std::string/std::vector cho tien.
#include <te/core/core.h>
#include <te/resource/asset_format.h>

#include <string>
#include <vector>

namespace te::cook {

struct Options {
    std::string input;
    std::string output = "cooked";
    std::string platform = "android";
    std::string tier = "all";
    resource::SourceClass sourceClass = resource::SourceClass::Production;
    bool release = false;
    u32 maxTexture = 1024; // canh dai nhat sau cook
    bool lods = true;
    int zstdLevel = 9;
    bool verbose = false;
    std::string textureFormat = "auto"; // auto (android/ios: astc6x6, desktop: rgba8) | rgba8 | astc4x4 | astc6x6 | astc8x8
    std::string astcQuality = "medium"; // fastest | fast | medium | thorough
    u32 threads = 0;                   // 0 = so core
    std::string cache;                 // thu muc cache cook tang dan (rong = <output>/.cook_cache); --no-cache -> useCache=false
    bool useCache = true;
    bool atlas = true;           // gop material cung shader class vao atlas
    u32 atlasSize = 2048;        // canh trang atlas
    u32 mergeMaxInstances = 4;   // gop mesh tinh dung <= N lan (0 = tat)
    f32 mergeCell = 128.0f;      // canh o gop (don vi the gioi; 0 = ca zone)
    f32 cellSize = 64.0f;        // canh cell (cull/HLOD/streaming; 0 = khong chia)
    f32 hlodDistance = 0.0f;     // khoang cach chuyen sang proxy (0 = 2 x cell)
    f32 hlodRatio = 0.25f;       // ti le tam giac proxy
    bool hlod = true;
    u32 hlodTexture = 256;       // tile texture proxy HLOD (0 = khong atlas HLOD)
    u32 hlodLevels = 2;          // so muc HLOD (1 = chi proxy moi o; 2 = them o nhom 128 m...)
    bool pvs = true;             // PVS theo cell (raycast)
    u32 pvsRays = 256;           // doan thang moi cap cell
    bool singlePak = false;      // gop het vao 1 pak (manifest van ghi)
    f32 animFps = 30.0f;         // tan so lay mau clip animation (mau/giay)
    std::string overrides;  // file override theo ten node
    std::vector<std::string> spawns; // file bang spawn NPC (--spawns, lap lai duoc; export_spawns.py)
    std::vector<std::string> audio;  // file bank am thanh zone (--audio, lap lai duoc; export_audio.py)
    std::vector<std::string> scripts; // file/thu muc .luau (--script, lap lai duoc) -> asset scripts/<stem>
    std::vector<std::string> ui;      // file/thu muc XML UI (--ui, lap lai duoc) -> asset ui/<stem> (+ texture ui/<ten>)
    std::vector<std::string> fonts;   // file TTF/OTF (--font, lap lai duoc) -> asset fonts/<stem>; dau tien them fonts/default
    std::vector<std::string> characters;
    std::vector<std::string> vfx;     // file/thu muc XML hieu ung (--vfx, lap lai duoc) -> asset vfx/<stem> (+ texture vfx/<ten>, mesh vfx/mesh/<ten>)
    bool collision = true;       // collision/<zone> (BVH tam giac tinh)
    bool navmesh = true;         // navmesh/<zone> (Recast -> Detour)
    f32 navCell = 0.3f;          // canh o Recast (m)
    f32 navAgentRadius = 0.4f, navAgentHeight = 1.8f, navAgentClimb = 0.5f, navAgentSlope = 45.0f;
    bool bake = true;            // light/<zone>: bong mat troi tinh + probe SH (cook_light)
    float3 sunDir{0.4f, 1.0f, 0.3f}; // huong toi mat troi luc bake (--sun)
    f32 bakeTexel = 0.5f;        // m / texel bong tinh (--bake-texel)
    u32 bakeMaxSize = 2048;      // canh toi da ban do bong
    f32 probeSpacing = 8.0f;     // m giua 2 probe (--probe-spacing)
    u32 bakeRays = 64;           // tia moi probe (--bake-rays)
    std::string textureDir; // thu muc texture cho override (rong = <glb>/../textures/<stem>)
};

struct ImportedImage {
    std::string name;
    std::vector<u8> encoded; // PNG/JPG bytes (nhung hoac doc tu uri)
    bool linear = false;     // anh du lieu (lightmap, mask, control, lop nen troi): khong sRGB
    bool raw = false;        // giu RGBA8 khong nen (du lieu dong goi theo bit: bed depth hi/lo) du --texture-format astc
    bool colorLut = false;   // strip 32^3, khong thu nho theo tier
};

enum class AlphaMode : u8 { Opaque, Mask, Blend };

struct ImportedMaterial {
    std::string name;
    i32 baseColorImage = -1; // index vao images
    float4 baseColor{1, 1, 1, 1};
    AlphaMode alphaMode = AlphaMode::Opaque;
    f32 alphaCutoff = 0.5f;
    bool doubleSided = false;
    std::string forceTemplate; // tu override: opaque|alpha_test|alpha_blend|additive|unlit|water (rong = tu phan loai)
    i32 forceDoubleSided = -1; // -1 = theo template; 0/1 ep (atlas)
    i32 forceDepthWrite = -1;  // -1 = theo template; 0/1 ep (atlas)
    i32 splatLayers[4] = {-1, -1, -1, -1}; // terrain splat: baseColorImage = control map, layer image index
    float4 splatTiling{1, 1, 1, 1};
    bool hasTiling = false;    // override tiling= (splat: so lan lap moi lop; water: x = chu ky song/m, y = toc do)
    bool splat = false;
    // Cau noi lacduong (import_lacmap): lightmap Unity + co shader cua game goc (docs/02 §4.10)
    i32 lightmapImage = -1;     // trang lightmap (linear) -> MaterialFlag_Lightmap (uv1 * node.lightmapST)
    bool eventBake = false;     // atlas 3x2 theo nhom event
    i32 lightmapMaskImage = -1; // mask bong Unity -> MaterialFlag_LightmapMask
    i32 glowImage = -1;         // _Mask phat sang ban dem -> MaterialFlag_Glow
    bool wind = false;          // MaterialFlag_Wind
    bool backdrop = false;      // lop nen troi (nui): MaterialFlag_Backdrop + SceneRenderableFlag_Backdrop
    bool skybox = false;        // panorama troi: MaterialFlag_Skybox
    bool twoSidedLit = false;   // MaterialFlag_TwoSidedLit (terrain/apron: |n.l|)
    bool specular = false;      // MaterialFlag_LightmapSpecular (backdrops.json specular[mid]: gach lat san cua game goc)
    float3 specKey{0, 1, 0};    // huong den chinh (world, don vi)
    float3 specHighlight{0, 0, 0}; // mau lobe phan xa
    f32 specGloss = 16.0f;      // so mu lobe
    f32 specFill = 0.0f;        // cuong do den phu (chua dung trong shader; ghi de sau nay)
    i32 forceSky = -1;          // 1 = MaterialClass::sky (ve theo camera / xa vo cuc, khong tinh bounds)
    // bake thu hai (environment.groups[1]: dem) -> MaterialFlag_NightBake/NightMask (layerTextures[0..1])
    i32 nightLightmapImage = -1;
    i32 nightMaskImage = -1;
    // nuoc do sau mau (water/profiles.json kind "depth" -> FX/Water_WithColorDepth): MaterialFlag_WaterDepth
    bool waterDepth = false;
    i32 waveAImage = -1, waveBImage = -1; // normal map song (linear)
    i32 bedImage = -1;                    // do sau day (RG hi/lo depth16, raster tu terrain trong importer) -> WaterBed
    i32 waterCubeImage = -1;              // atlas sRGB 3x2 (WaterCube)
    float4 waveST1{0.02f, 0.02f, 0, 0}, waveST2{0.02f, 0.02f, 0, 0}; // xy scale world, zw toc do
    float4 wavePower{0.3f, -0.6f, -0.65f, 1.0f};   // bump: x,y trong so 2 lop, z he so phan xa, w (khong dung)
    float4 depthPower{2.1f, 3.43f, 0.0f, 600.0f};  // optical: x reflection path, y tint path, z fresnel power (0 = 1), w spec power
    float4 reflectTint{1, 1, 1, 1};
    float4 bedRect{0, 0, 1, 0};           // x0, z0, canh (m), cao do thap nhat
    f32 bedHigh = 0.0f;                   // cao do cao nhat (z=0 trong bed)
};

struct ImportedPrimitive {
    std::vector<float3> positions;
    std::vector<float3> normals;  // rong = thieu
    std::vector<float2> uv0;      // rong = thieu
    std::vector<float2> uv1;      // rong = thieu (lightmap)
    std::vector<float4> colors;   // rong = thieu
    std::vector<u8> joints;       // 4/dinh, rong = khong skin
    std::vector<f32> weights;     // 4/dinh
    std::vector<u32> indices;
    i32 material = -1;
    std::string debugName;
};

struct ImportedMesh {
    std::string name;
    std::vector<ImportedPrimitive> primitives;
};

struct ImportedNode {
    std::string name;
    float3x4 local;
    i32 parent = -1; // index node (cha truoc con)
    i32 mesh = -1;
    i32 skin = -1;   // index vao skins (node mesh skinned)
    float4 lightmapST{1, 1, 0, 0}; // uv1 * xy + zw (Unity lightmapScaleOffset cua renderer) -> SceneRenderable::lightmapST
};

struct ImportedSkin {
    std::string name;
    std::vector<i32> joints;          // index node, thu tu = index joint trong vertex
    std::vector<float3x4> inverseBind; // cung so voi joints (identity neu thieu)
};

enum class AnimPath : u8 { Translation, Rotation, Scale };
enum class AnimInterp : u8 { Linear, Step, CubicSpline };

struct ImportedChannel {
    i32 node = -1;
    AnimPath path = AnimPath::Rotation;
    AnimInterp interp = AnimInterp::Linear;
    std::vector<f32> times;  // tang dan
    std::vector<f32> values; // comps/key: 3 (T/S) hoac 4 (R); CubicSpline: 3 x comps/key (in, value, out)
};

struct ImportedAnimation {
    std::string name;
    f32 duration = 0.0f;
    std::vector<ImportedChannel> channels;
};

// Moi truong zone (ZoneEnv) truoc khi serialize: anh panorama troi cua profile tro theo index anh (AssetId dien luc cook).
struct ImportedEnvironment {
    bool present = false;
    resource::ZoneEnvHeader header; // profileCount/profilesOffset dien luc cook
    std::vector<resource::ZoneEnvProfile> profiles;
    std::vector<i32> profileSkyImage; // cung so voi profiles; -1 = khong
    std::vector<i32> profileLutImage;
};

struct ImportedScene {
    std::string name; // stem file
    ImportedEnvironment environment; // present = co asset env/<zone> + SceneHeader::environment
    std::vector<ImportedImage> images;
    std::vector<ImportedMaterial> materials;
    std::vector<ImportedMesh> meshes;
    std::vector<ImportedNode> nodes;
    std::vector<ImportedSkin> skins;
    std::vector<ImportedAnimation> animations;
    std::vector<i32> nodeRemap; // index node cgltf -> index trong nodes (-1 = khong trong scene)
    u32 skinnedPrimitives = 0;
};

// Ket qua cook 1 asset: blob + duong dan logic.
struct CookedAsset {
    std::string path;
    resource::AssetType type = resource::AssetType::Unknown;
    Vector<u8> blob;
};

struct TextureStats {
    u32 decoded = 0, unique = 0, downscaled = 0, nonPow2 = 0, withAlpha = 0;
    u64 pixelBytes = 0; // byte texture da ma hoa (+ mip), truoc nen pak
    u32 encodeFailed = 0;
    u32 cacheHits = 0; // texture lay tu cache cook (khong nen lai)
};
struct MeshStats {
    u32 primitives = 0, unique = 0, withLods = 0, generatedNormals = 0;
    u32 mergedGroups = 0, mergedInstances = 0;
    u32 atlasPages = 0, atlasMaterialsIn = 0;
    u32 cells = 0, hlodMeshes = 0, hlodInstances = 0, globalNodes = 0, hlodAtlasPages = 0;
    u64 hlodTrianglesIn = 0, hlodTrianglesOut = 0;
    u32 groupCells = 0, groupMeshes = 0, hlodLevels = 0; // HLOD muc >= 2
    u64 groupTrianglesOut = 0;
    u32 pvsCells = 0, pvsPairs = 0, pvsVisiblePairs = 0, pvsTriangles = 0; // PVS
    f64 pvsMs = 0.0;
    u64 trianglesLod0 = 0, verticesLod0 = 0, vertexBytes = 0, indexBytes = 0;
    u32 skeletons = 0, skinnedRenderables = 0, animations = 0, animTracks = 0, animFrames = 0; // skin
    u64 animBytes = 0;
    u32 jointsMax = 0;
    u32 cacheHits = 0; // primitive lay tu cache cook
    f64 meshMs = 0.0;  // thoi gian cook mesh (song song)
};

std::string hex16(u64 v);

} // namespace te::cook
