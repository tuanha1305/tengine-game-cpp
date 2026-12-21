#pragma once
// Dinh dang asset runtime cua TEngine (docs/02 §4.5, docs/06 §7). POD, little-endian, doc bang memcpy/cast.
// Moi asset bat dau bang AssetHeader. Moi offset tinh tu dau blob asset. Phien ban tang khi layout doi.
#include <te/core/math/aabb.h>
#include <te/core/types.h>

namespace te::resource {

// AssetId = fnv1a64 cua duong dan logic (chu thuong, '/' lam dau phan cach, khong phan mo rong):
// vd "scenes/008_SZ", "textures/<hash16>", "meshes/008_SZ/<name>".
using AssetId = u64;
inline constexpr AssetId kInvalidAssetId = 0;

constexpr u32 fourcc(char a, char b, char c, char d) noexcept {
    return static_cast<u32>(static_cast<u8>(a)) | (static_cast<u32>(static_cast<u8>(b)) << 8) |
           (static_cast<u32>(static_cast<u8>(c)) << 16) | (static_cast<u32>(static_cast<u8>(d)) << 24);
}

enum class AssetType : u16 {
    Unknown = 0, Texture = 1, Mesh = 2, Material = 3, Scene = 4, Skeleton = 5, Animation = 6, SpawnTable = 7,
    Collision = 8, NavMesh = 9, AudioClip = 10, AudioBank = 11, Script = 12, Font = 13, UiLayout = 14, VfxEffect = 15, LightBake = 16,
    ZoneEnv = 17, Character = 18, Count
};
TE_API const char* assetTypeName(AssetType t);

// Nguon goc asset (docs/06 §0). Reference khong bao gio duoc vao build Release: cooker chan khi --release,
// runtime Release tu choi mount pak co sourceClass == Reference.
enum class SourceClass : u8 { Production = 0, Licensed = 1, Reference = 2 };

inline constexpr u32 kAssetMagic = fourcc('T', 'E', 'A', 'S');
inline constexpr u16 kAssetVersion = 16; // 2: scene co bang cell + HLOD; 3: cell nhieu muc (level/parent) + PVS; 4: skeleton/animation,
                                         //    SceneRenderable::skeleton, MeshHeader::skinRadius; 5: SpawnTable; 6: SpawnEntry 64 B
                                         //    (dieu kien nhiem vu); 7: Collision + NavMesh; 8: AudioClip + AudioBank; 9: Script (bytecode Luau)
                                         //    10: Font (TTF) + UiLayout (.uib tu XML); 11: VfxEffect (emitter particle tu XML)
                                         //    12: LightBake (bong tinh mat troi + probe SH L1), SceneHeader::lightBake
                                         //    13: VfxEffect cay node kieu Effekseer (VfxNodeData, curve) + VfxEffectHeader::nodesOffset
                                         //    14: Mesh uv1 (MeshFlag_HasUv1), Material lightmap/mask/glow + co wind/backdrop/skybox,
                                         //        SceneRenderable::lightmapST, SceneHeader::environment, ZoneEnv (moi truong zone bac
                                         //        tu Unity: profile gio/mua, suong, mat troi, nen troi) - cau noi lacduong-threejs
                                         //    15: Material bake dem (NightBake/NightMask) + nuoc do sau mau (WaterDepth/WaterBed:
                                         //        extra2..extra5, MaterialHeader 288 B)
                                         //    16: constant animation channels stored once (v15 still readable)

struct AssetHeader {
    u32 magic = kAssetMagic;
    u16 version = kAssetVersion;
    u16 type = 0;  // AssetType
    u32 size = 0;  // tong byte blob (ke ca header)
    u32 flags = 0; // theo loai
};
static_assert(sizeof(AssetHeader) == 16);

// ---------------------------------------------------------------------------
// Texture: 2D, mip chain lien tiep theo thu tu mip 0..n-1, moi mip bat dau tai mipOffset[i] (tu dau blob).
// format = te::rhi::Format (u8). Kich thuoc mip i = max(1, w >> i) x max(1, h >> i).
// ---------------------------------------------------------------------------
inline constexpr u32 kTextureMaxMips = 16;
enum TextureFlags : u32 { TextureFlag_Srgb = 1u << 0, TextureFlag_HasAlpha = 1u << 1, TextureFlag_NonPow2 = 1u << 2 };

struct TextureHeader {
    AssetHeader header;
    u16 width = 0, height = 0;
    u8 mipCount = 0;
    u8 format = 0; // rhi::Format
    u16 pad = 0;
    u32 dataSize = 0; // tong byte mip
    u32 mipOffset[kTextureMaxMips] = {};
    u32 mipSize[kTextureMaxMips] = {};
};
static_assert(sizeof(TextureHeader) == 16 + 8 + 4 + 128);

// ---------------------------------------------------------------------------
// Mesh: 1 primitive = 1 material slot. Vertex interleaved, stride theo flags:
//   pos     RGBA16_SNORM  8 B  (xyz snorm trong [-1,1] -> world = posOffset + snorm * posScale; w = 0)
//   normal  RG16_SNORM    4 B  (oct-encoded)
//   uv0     RG16_FLOAT    4 B  (f16)
//   uv1     RG16_FLOAT    4 B  (MeshFlag_HasUv1: lightmap, nhan SceneRenderable::lightmapST, shader lat y)
//   color   RGBA8_UNORM   4 B  (MeshFlag_HasColor)
//   joints  RGBA8_UINT    4 B  (MeshFlag_HasSkin)
//   weights RGBA8_UNORM   4 B  (MeshFlag_HasSkin)
// Index u16 (hoac u32 neu MeshFlag_Index32). LOD i dung index [lod[i].indexOffset, +indexCount) tren cung
// vertex buffer. screenSize = ti le chieu cao bounding sphere / chieu cao man hinh toi thieu de dung LOD nay.
// ---------------------------------------------------------------------------
inline constexpr u32 kMeshMaxLods = 4;
enum MeshFlags : u32 {
    MeshFlag_HasNormal = 1u << 0,
    MeshFlag_HasUv0 = 1u << 1,
    MeshFlag_HasColor = 1u << 2,
    MeshFlag_HasSkin = 1u << 3,
    MeshFlag_Index32 = 1u << 4,
    MeshFlag_HasUv1 = 1u << 5,
};
inline constexpr u32 kMeshBaseStride = 16; // pos + normal + uv0 (luon co, dien 0 neu nguon thieu)
// Offset uv1 / color trong vertex (sau pos+normal+uv0); joints/weights luon o cuoi (stride - 8, stride - 4).
constexpr u32 meshUv1Offset(u32 /*flags*/) noexcept { return 16; }
constexpr u32 meshColorOffset(u32 flags) noexcept { return 16 + ((flags & MeshFlag_HasUv1) ? 4u : 0u); }

struct MeshLod {
    u32 indexOffset = 0; // tinh bang so index (khong phai byte)
    u32 indexCount = 0;
    f32 screenSize = 0.0f;
    f32 error = 0.0f; // sai so simplify (don vi mesh) de debug
};

struct MeshHeader {
    AssetHeader header; // flags = MeshFlags
    float3 posOffset;
    f32 skinRadius = 0; // MeshFlag_HasSkin: khoang cach lon nhat tu dinh toi joint anh huong manh nhat (bind pose) -> bounds
    float3 posScale;
    f32 pad1 = 0;
    AABB bounds; // local, chua dequant (= posOffset ± posScale)
    u32 vertexCount = 0;
    u32 indexCount = 0; // tong moi LOD
    u16 vertexStride = 0;
    u8 lodCount = 0;
    u8 pad2 = 0;
    u32 vertexDataOffset = 0;
    u32 indexDataOffset = 0;
    MeshLod lods[kMeshMaxLods];
};

constexpr u32 meshVertexStride(u32 flags) noexcept {
    u32 s = kMeshBaseStride;
    if (flags & MeshFlag_HasUv1) s += 4;
    if (flags & MeshFlag_HasColor) s += 4;
    if (flags & MeshFlag_HasSkin) s += 8;
    return s;
}

// ---------------------------------------------------------------------------
// Material: template (lop shader) + tham so + texture. Phan loai theo ten o cooker (docs/06 §6.5).
// ---------------------------------------------------------------------------
enum class MaterialTemplate : u8 {
    Opaque = 0,    // lit, single-sided
    AlphaTest = 1, // lit, discard < cutoff (la, luoi, hang rao)
    AlphaBlend = 2, // unlit/lit, src-alpha blend, ve sau opaque, sort xa->gan
    Additive = 3,  // fx: one + one, khong ghi depth
    Unlit = 4,     // sky, emissive
    Water = 5,     // nuoc don gian: blend, song thu tuc theo world XZ + thoi gian, fresnel mau troi, spec mat troi;
                   // layerTiling.x = ti le song (chu ky/m), .y = toc do, .z = bien do (m); baseColor = mau nuoc (a = do duc)
    Count
};
TE_API const char* materialTemplateName(MaterialTemplate t);

enum MaterialFlags : u32 {
    MaterialFlag_DoubleSided = 1u << 0,
    MaterialFlag_NoDepthWrite = 1u << 1,
    MaterialFlag_AlphaTest = 1u << 2, // discard < alphaCutoff ke ca khi template khong phai AlphaTest (sky co alpha)
    MaterialFlag_Splat = 1u << 3,     // terrain: baseColorTexture = control map RGBA, layerTextures[4] tiling theo layerTiling
    // Che do env (zone co ZoneEnv; cong thuc cua game goc qua lacduong-threejs map-render.js):
    //   lit = albedo * (0.60 + lightmap*0.86 + 0.115*mask) * (ambient + sun*(0.28 + 0.72*n.l))
    MaterialFlag_Lightmap = 1u << 4,     // lightmapTexture (linear) tai uv1 * lightmapST (y lat)
    MaterialFlag_LightmapMask = 1u << 5, // maskTexture.r = mask bong Unity (them 0.115*mask)
    MaterialFlag_Glow = 1u << 6,         // glowTexture rgb * night * (2, .83, .24): den/cua so sang ban dem
    MaterialFlag_Wind = 1u << 7,         // VS lac theo gio: x += .035*sin(t*1.3 + x*.41 + z*.26) * uv.y
    MaterialFlag_Backdrop = 1u << 8,     // lop nen troi (nui): albedo(gamma) * mau dinh * tint env; xa vo cuc, khong theo camera
    MaterialFlag_Skybox = 1u << 9,       // panorama troi: cuon U theo thoi gian, tron haze o chan troi
    MaterialFlag_TwoSidedLit = 1u << 10, // incidence = |n.l| (terrain, apron)
    // Pass "LightMapSpecular" cua game goc (gach lat san): tinh trong gamma: diffuse = albedo_gamma * (lightmap*2 + max(0, n.key))
    // + spec(eye, key)^gloss * alpha * highlight * lightmap*2; suong tron trong gamma. Can MaterialFlag_Lightmap.
    // layerTiling = (keyLight xyz don vi, gloss), extra = (highlight rgb, fillPower (chua dung))
    MaterialFlag_LightmapSpecular = 1u << 11,
    // Bake thu hai (dem; lacduong environment.groups[1]): layerTextures[0] = lightmap dem, [1] = mask dem (NightMask).
    //   other = 0.36 + litNight*1.55 (+ 0.115*maskNight); bake = mix(bake, other, night); lightmap cho specular cung tron.
    MaterialFlag_NightBake = 1u << 12,
    MaterialFlag_NightMask = 1u << 13,
    // Nuoc co do sau mau (shader FX/Water_WithColorDepth cua game goc, map-render.js COLOR_DEPTH): template Water +
    //   layerTextures[0] = waveA (normal, linear), [1] = waveB, [2] = bed (do sau day: RG hi/lo depth16, WaterBed);
    //   layerTiling = waveST1 (xy scale, zw toc do), extra = waveST2, extra2 = wavePower (bump), extra3 = depthPower (optical),
    //   extra4 = (reflectTint rgb, w = cao do bed cao nhat), extra5 = (bed x0, z0, canh, cao do thap nhat); baseColor = deep (linear).
    MaterialFlag_WaterDepth = 1u << 14,
    MaterialFlag_WaterBed = 1u << 15,
    MaterialFlag_WaterCube = 1u << 16, // WaterDepth: layerTextures[3] = atlas sRGB 3x2 (+X -X +Y / -Y +Z -Z)
    MaterialFlag_EventBake = 1u << 17, // lightmap va mask la atlas 3x2 theo ZoneEnvProfile::bakeGroup
};

inline constexpr u32 kMaterialMaxLayers = 4;

struct MaterialHeader {
    AssetHeader header; // flags = MaterialFlags
    AssetId baseColorTexture = kInvalidAssetId;
    u32 pad0[2] = {}; // padding truoc float4 (alignas 16) viet ro de blob/hash cook on dinh (khong de byte rac)
    float4 baseColor{1, 1, 1, 1};
    f32 alphaCutoff = 0.5f;
    u8 templateId = 0; // MaterialTemplate
    u8 pad[3] = {};
    char name[64] = {}; // debug (NUL-terminated, cat ngan)
    AssetId layerTextures[kMaterialMaxLayers] = {}; // MaterialFlag_Splat
    u32 pad1[2] = {};
    float4 layerTiling{1, 1, 1, 1};                 // so lan lap UV moi lop
    AssetId lightmapTexture = kInvalidAssetId;      // MaterialFlag_Lightmap
    AssetId maskTexture = kInvalidAssetId;          // MaterialFlag_LightmapMask
    AssetId glowTexture = kInvalidAssetId;          // MaterialFlag_Glow
    u32 pad2[2] = {};
    float4 extra{0, 0, 0, 0};                       // LightmapSpecular: highlight rgb, w fillPower; WaterDepth: waveST2
    float4 extra2{0, 0, 0, 0};                      // WaterDepth: wavePower; con lai du phong
    float4 extra3{0, 0, 0, 0};                      // WaterDepth: depthPower
    float4 extra4{0, 0, 0, 0};                      // WaterDepth: reflectTint rgb, w = bed cao nhat
    float4 extra5{0, 0, 0, 0};                      // WaterDepth: bed x0, z0, canh (m), bed thap nhat
};
static_assert(sizeof(MaterialHeader) == 288);
// Khong co padding ngam: blob ghi tu `MaterialHeader h;` (cooker/test) khong mang byte rac -> hash entry pak on dinh
static_assert(sizeof(AssetHeader) + sizeof(AssetId) + sizeof(u32) * 2 + sizeof(float4) + sizeof(f32) + sizeof(u8) * 4 + 64 +
                  sizeof(AssetId) * kMaterialMaxLayers + sizeof(u32) * 2 + sizeof(float4) + sizeof(AssetId) * 3 +
                  sizeof(u32) * 2 + sizeof(float4) * 5 ==
              sizeof(MaterialHeader));

// ---------------------------------------------------------------------------
// Scene (zone): node phan cap + renderable. Node sap xep cha truoc con (parent < index) de tinh world 1 luot.
// ---------------------------------------------------------------------------
inline constexpr u32 kSceneNoParent = 0xFFFFFFFFu;

struct SceneNode {
    float3x4 local;          // transform cuc bo theo cha (hang)
    u32 parent = kSceneNoParent;
    u32 nameOffset = 0;      // vao string table (NUL-terminated)
    u32 pad[2] = {};
};
static_assert(sizeof(SceneNode) == 64);

enum SceneRenderableFlags : u32 {
    SceneRenderableFlag_Sky = 1u << 0,  // sky/billboard troi hoac object khong lo: khong tinh vao bounds canh
    SceneRenderableFlag_Hlod = 1u << 1, // proxy HLOD cua 1 cell (mesh gop + simplify, world space): ve khi cell xa
    // Skinned: mesh co joints/weights, skeleton != 0. Theo glTF, transform cua node mesh bi bo qua: dinh (bind pose)
    // nam trong khong gian goc scene, palette[j] = world * model[j] * inverseBind[j]. worldBounds = hop bind pose.
    SceneRenderableFlag_Skinned = 1u << 2,
    // Lop nen troi (cung voi Sky): depth xa vo cuc nhung KHONG di theo camera (nui nen dat co dinh trong the gioi)
    SceneRenderableFlag_Backdrop = 1u << 3,
};

struct SceneRenderable {
    u32 node = 0;
    u32 flags = 0; // SceneRenderableFlags
    AssetId mesh = kInvalidAssetId;
    AssetId material = kInvalidAssetId;
    AssetId skeleton = kInvalidAssetId; // SceneRenderableFlag_Skinned
    AABB worldBounds; // da nhan world transform (tinh o cooker)
    u32 pad[2] = {};  // 56: padding truoc float4 viet ro (hash blob on dinh)
    float4 lightmapST{1, 1, 0, 0}; // 64: uv1 * xy + zw (Unity lightmapScaleOffset theo renderer); float4 can 16 -> 80 B
};
static_assert(sizeof(SceneRenderable) == 80);
static_assert(sizeof(u32) * 2 + sizeof(AssetId) * 3 + sizeof(AABB) + sizeof(u32) * 2 + sizeof(float4) == sizeof(SceneRenderable)); // khong padding ngam

// Cell (o luoi cellSize x cellSize tren XZ) de cull theo khoi, HLOD va streaming chi tiet theo khoang cach:
// renderable chi tiet [firstRenderable, +renderableCount) va proxy HLOD [firstHlod, +hlodCount) deu nam trong mang
// renderables. Camera xa bounds hon hlodDistance -> chi ve proxy (chi tiet co the khong nap). hlodDistance = 0 ->
// luon chi tiet. Cell Global (sky, blend/additive, skin, object khong lo, prim khong HLOD duoc) luon chi tiet.
// HLOD nhieu muc: cell level >= 1 la o nhom (2^level o level 0, canh cellSize * 2^level), khong co chi tiet, chi co
// proxy gop + simplify tu proxy cua con; parent = index cell cha (kSceneNoCell = goc). Camera xa cell nhom hon
// hlodDistance cua no -> ve proxy nhom, moi cell con (de quy) bi che: khong ve, khong nap.
// PVS (SceneHeader::pvsOffset != 0): hang i (pvsStride byte) cua cell level 0 i, bit j = tu trong cell i co the thay
// cell j (Global luon 1, cell nhom = OR cua con). Camera trong o luoi (cx, cz) cua cell i -> cell j bit 0 khong ve.
enum SceneCellFlags : u32 { SceneCellFlag_Global = 1u << 0 };
inline constexpr u32 kSceneNoCell = 0xFFFFFFFFu;

struct SceneCell {
    AABB bounds; // world, hop cua renderable chi tiet (co the lon hon o luoi); cell nhom: hop cac con
    u32 firstRenderable = 0, renderableCount = 0;
    u32 firstHlod = 0, hlodCount = 0;
    f32 hlodDistance = 0.0f;
    u32 flags = 0;
    i32 cx = 0, cz = 0; // toa do o theo don vi cua level (level 0: cellSize; level k: cellSize * 2^k)
    u32 level = 0;
    u32 parent = kSceneNoCell;
};
static_assert(sizeof(SceneCell) == 64);

struct SceneHeader {
    AssetHeader header;
    AABB bounds; // toan canh (world), khong tinh renderable co SceneRenderableFlag_Sky
    u32 nodeCount = 0;
    u32 renderableCount = 0;
    u32 nodesOffset = 0;
    u32 renderablesOffset = 0;
    u32 stringsOffset = 0;
    u32 stringsSize = 0;
    u32 triangleCount = 0; // LOD0, de thong ke
    u32 cellCount = 0;     // 0 = khong chia cell (moi renderable chi tiet)
    u32 cellsOffset = 0;
    f32 cellSize = 0.0f;
    u32 pvsOffset = 0; // 0 = khong PVS; khoi cellCount hang x pvsStride byte (bitset, xem SceneCell)
    u32 pvsStride = 0;
    AssetId lightBake = kInvalidAssetId; // asset LightBake "light/<zone>" (bong tinh + probe); 0 = khong co
    AssetId environment = kInvalidAssetId; // asset ZoneEnv "env/<zone>" (profile gio/mua, suong, nen troi); 0 = khong co
};
static_assert(sizeof(SceneHeader) == 104);

// ---------------------------------------------------------------------------
// Skeleton: joint theo thu tu skin glTF (index trong vertex joints), cha truoc con (parent < index), bind pose cuc bo
// (TRS, da gop cac node to tien khong phai joint) + inverse bind (float3x4). Khong gian model = goc scene nguon.
// nameHash = fnv1a64 ten joint (map clip theo ten -> dung chung clip giua cac nhan vat cung rig).
// ---------------------------------------------------------------------------
inline constexpr u32 kSkeletonMaxJoints = 160; // palette 160 x 48 B = 7680 B < 16 KB (UBO toi thieu GLES3)
inline constexpr u16 kSkeletonNoParent = 0xFFFFu;

struct SkeletonJoint {
    float4 bindTranslation; // xyz
    float4 bindRotation;    // quat xyzw
    float4 bindScale;       // xyz
    u64 nameHash;
    u16 parent = kSkeletonNoParent;
    u16 pad = 0;
    u32 nameOffset = 0; // vao string table (debug)
};
static_assert(sizeof(SkeletonJoint) == 64);

struct SkeletonHeader {
    AssetHeader header;
    u32 jointCount = 0;
    u32 jointsOffset = 0;      // SkeletonJoint[jointCount]
    u32 inverseBindOffset = 0; // float3x4[jointCount]
    u32 stringsOffset = 0;
    u32 stringsSize = 0;
    u32 pad[3] = {};
};
static_assert(sizeof(SkeletonHeader) == 48);

// ---------------------------------------------------------------------------
// Animation (clip): track theo ten joint (nameHash), lay mau deu frameRate fps, frameCount mau (frame cuoi = duration).
// Rotation: 4 x snorm16 (xyzw) moi frame; translation/scale: float3 moi frame (chi khi co kenh). Joint khong co track
// giu bind pose. Noi suy tuyen tinh giua 2 frame (nlerp cho rotation).
// ---------------------------------------------------------------------------
enum AnimationTrackFlags : u32 {
    AnimTrack_Translation = 1u << 0,
    AnimTrack_Rotation = 1u << 1,
    AnimTrack_Scale = 1u << 2,
    AnimTrack_ConstantTranslation = 1u << 3,
    AnimTrack_ConstantRotation = 1u << 4,
    AnimTrack_ConstantScale = 1u << 5,
};

struct AnimationTrack {
    u64 jointNameHash = 0;
    u32 flags = 0;             // AnimationTrackFlags
    u32 translationOffset = 0; // float3 x frameCount (tu dau blob)
    u32 rotationOffset = 0;    // i16 x4 x frameCount
    u32 scaleOffset = 0;       // float3 x frameCount
    u32 nameOffset = 0;        // ten joint (debug)
    u32 pad = 0;
};
static_assert(sizeof(AnimationTrack) == 32);

struct AnimationHeader {
    AssetHeader header;
    f32 duration = 0.0f;  // giay
    f32 frameRate = 30.0f; // mau/giay
    u32 frameCount = 1;   // >= 1
    u32 trackCount = 0;
    u32 tracksOffset = 0; // AnimationTrack[trackCount]
    u32 stringsOffset = 0;
    u32 stringsSize = 0;
    u32 nameOffset = 0;   // ten clip
};
static_assert(sizeof(AnimationHeader) == 48);

// ---------------------------------------------------------------------------
// SpawnTable: bang dat NPC/vat the cua 1 zone ("spawns/<zone>"): moi entry = scene con (prefab da cook, "scenes/<ten>")
// dat tai position (world cua zone, y da do nen trong cooker) xoay yaw quanh +Y, scale deu, clip phat vong
// ("animations/<scene>/<clip>", kInvalidAssetId = bind pose). world/ NpcSpawner doc bang nay -> addScene(scene, root).
// Dieu kien nhiem vu (ClientSceneNpc conditions [start, startMode, end, endMode]; quy tac world::spawnVisible):
// questStart = 0 -> luon hien; startMode 1..7 quyet dinh khi nao NPC xuat hien theo trang thai quest start (da nop /
// dang lam / xong chua nop / quest chinh), endMode 1..8 khi nao bien mat theo quest end.
// ---------------------------------------------------------------------------
enum SpawnFlags : u32 {
    SpawnFlag_Grounded = 1u << 0, // y lay tu ray do nen (khong co: y tu file / 0)
    SpawnFlag_Static = 1u << 1,   // mo hinh tinh (khong skin/clip)
};

struct SpawnEntry {
    float3 position;
    f32 yaw = 0.0f; // radian quanh +Y
    AssetId scene = kInvalidAssetId;
    AssetId clip = kInvalidAssetId;
    f32 scale = 1.0f;
    u32 flags = 0;        // SpawnFlags
    u32 nameOffset = 0;   // ten hien thi (UTF-8, debug/UI)
    u32 uid = 0;          // id NPC trong bang game (0 = khong)
    u32 questStart = 0;   // id nhiem vu bat dau (0 = khong dieu kien)
    u32 questEnd = 0;     // id nhiem vu ket thuc (0 = khong bien mat)
    u8 startMode = 0;     // 1..7
    u8 endMode = 0;       // 1..8
    u8 pad[2] = {};
    u32 reserved = 0;
};
static_assert(sizeof(SpawnEntry) == 64);

struct SpawnHeader {
    AssetHeader header;
    u32 count = 0;
    u32 entriesOffset = 0; // SpawnEntry[count]
    u32 stringsOffset = 0;
    u32 stringsSize = 0;
    u32 zoneNameOffset = 0; // ten zone
    u32 pad[3] = {};
};
static_assert(sizeof(SpawnHeader) == 48);

// ---------------------------------------------------------------------------
// Collision "collision/<zone>": tam giac tinh (opaque + alpha_test, khong skin, khong troi) cua zone, 2 muc:
// shape = mesh duy nhat trong khong gian cuc bo (dinh i16 chuan hoa theo hop shape, chi so u32, BVH tam giac),
// instance = (shape, world, inverse) + BVH instance. Truy van ray/capsule o te/physics/collision_mesh.h.
// ---------------------------------------------------------------------------
enum CollisionLayer : u32 {
    CollisionLayer_Static = 1u << 0,
    CollisionLayer_Terrain = 1u << 1, // material splat (dat): uu tien lam nen
};

struct CollisionBvhNode { // 32 B; count > 0: la [first, first+count) (tam giac theo shape / instance theo muc tren)
    float3 min;
    u32 left = 0; // node trong: con trai (con phai = left + 1)
    float3 max;
    u32 count = 0;
};
static_assert(sizeof(CollisionBvhNode) == 32);

struct CollisionVertex { // i16 chuan hoa trong hop shape: p = min + q / 32767 * size
    i16 x = 0, y = 0, z = 0, pad = 0;
};
static_assert(sizeof(CollisionVertex) == 8);

struct CollisionShape {
    float3 boundsMin;
    u32 vertexOffset = 0; // index vao CollisionVertex[]
    float3 boundsMax;
    u32 vertexCount = 0;
    u32 indexOffset = 0; // index vao u32[] (3/tam giac, index cuc bo trong shape)
    u32 triangleCount = 0;
    u32 nodeOffset = 0; // BVH tam giac cua shape (index vao CollisionBvhNode[])
    u32 nodeCount = 0;
};
static_assert(sizeof(CollisionShape) == 48);

struct CollisionInstance { // 128 B
    float3x4 world;
    float3x4 inverse;
    float3 boundsMin; // hop the gioi
    u32 shape = 0;
    float3 boundsMax;
    u32 layers = CollisionLayer_Static;
};
static_assert(sizeof(CollisionInstance) == 128);

struct CollisionHeader {
    AssetHeader header;
    float3 boundsMin; // ca zone
    u32 shapeCount = 0;
    float3 boundsMax;
    u32 instanceCount = 0;
    u32 shapesOffset = 0;    // CollisionShape[shapeCount]
    u32 instancesOffset = 0; // CollisionInstance[instanceCount]
    u32 verticesOffset = 0;  // CollisionVertex[vertexCount]
    u32 vertexCount = 0;
    u32 indicesOffset = 0; // u32[indexCount]
    u32 indexCount = 0;
    u32 nodesOffset = 0; // CollisionBvhNode[nodeCount]: BVH cac shape noi tiep nhau
    u32 nodeCount = 0;
    u32 topNodesOffset = 0; // CollisionBvhNode[topNodeCount]: BVH instance (la = instance theo instanceOrder)
    u32 topNodeCount = 0;
    u32 instanceOrderOffset = 0; // u32[instanceCount]
    u32 triangleCount = 0;       // tong tam giac shape (thong ke)
    u32 pad[4] = {};
};
static_assert(sizeof(CollisionHeader) == 112);

// ---------------------------------------------------------------------------
// NavMesh "navmesh/<zone>": du lieu tile Detour (dtCreateNavMeshData, 1 tile) dung bang Recast trong cooker.
// ---------------------------------------------------------------------------
struct NavMeshHeader {
    AssetHeader header;
    u32 dataOffset = 0; // byte tile Detour (align 8)
    u32 dataSize = 0;
    f32 cellSize = 0.3f, cellHeight = 0.2f;
    f32 agentRadius = 0.4f, agentHeight = 1.8f, agentMaxClimb = 0.5f, agentMaxSlopeDeg = 45.0f;
    float3 boundsMin;
    u32 polyCount = 0;
    float3 boundsMax;
    u32 vertexCount = 0;
};
static_assert(sizeof(NavMeshHeader) == 80);

// ---------------------------------------------------------------------------
// AudioClip "audio/<zone>/<ten>" (hoac "audio/<ten>"): du lieu nen giu nguyen (Ogg Vorbis / WAV PCM); runtime giai ma
// bang miniaudio (te/audio). Metadata doc truoc o cooker de runtime biet kenh/tan so/do dai khong can mo decoder.
// ---------------------------------------------------------------------------
enum AudioCodec : u8 { AudioCodec_Ogg = 0, AudioCodec_Wav = 1 };
enum AudioClipFlags : u32 {
    AudioClipFlag_Stream = 1u << 0, // dai (BGM/moi truong): giai ma dan, khong giai nen san
};
struct AudioClipHeader {
    AssetHeader header; // flags = AudioClipFlags
    u32 dataOffset = 0; // byte du lieu nen (align 16)
    u32 dataSize = 0;
    u32 sampleRate = 0;
    u32 frames = 0; // so frame PCM (0 = chua biet)
    u8 codec = AudioCodec_Ogg;
    u8 channels = 1;
    u8 pad[2] = {};
    u32 reserved[3] = {};
};
static_assert(sizeof(AudioClipHeader) == 48);

// ---------------------------------------------------------------------------
// AudioBank "audio/<zone>": nhac nen + am moi truong + nguon am dat trong canh (vi tri, near/far) cua zone.
// Cook tu file text "audio/<zone>.txt" (tools/unity_extract/export_audio.py) qua te_cooker --audio.
// ---------------------------------------------------------------------------
enum AudioSourceFlags : u32 {
    AudioSourceFlag_Loop = 1u << 0,
    AudioSourceFlag_Auto = 1u << 1, // tu phat khi nguoi nghe vao tam (far * 1,5)
};
struct AudioSourceEntry {
    float3 position;
    f32 nearDistance = 5.0f; // trong near: am luong day du
    f32 farDistance = 10.0f; // ngoai far: im
    f32 volume = 1.0f;
    AssetId clip = kInvalidAssetId;
    f32 pitch = 1.0f;
    u32 flags = 0;      // AudioSourceFlags
    u32 nameOffset = 0; // ten (UTF-8, debug)
    u32 id = 0;         // id trong bang game (0 = khong)
};
static_assert(sizeof(AudioSourceEntry) == 48);

struct AudioBankHeader {
    AssetHeader header;
    AssetId music = kInvalidAssetId;   // BGM lap (audio/<zone>/<id>), kInvalidAssetId = khong
    AssetId ambient = kInvalidAssetId; // am moi truong lap
    u32 count = 0;
    u32 entriesOffset = 0; // AudioSourceEntry[count] (align 16)
    u32 stringsOffset = 0;
    u32 stringsSize = 0;
    u32 zoneNameOffset = 0;
    u32 pad[3] = {};
};
static_assert(sizeof(AudioBankHeader) == 64);

// ---------------------------------------------------------------------------
// Script "scripts/<ten>": bytecode Luau (luau_compile offline trong cooker, te_cooker --script). Runtime luau_load,
// khong can compiler (docs/02 §4.12: khong loadstring luc chay). sourceHash = FNV-1a 64 cua ma nguon (hot-reload so khac).
// ---------------------------------------------------------------------------
struct ScriptHeader {
    AssetHeader header;
    u32 bytecodeOffset = 0; // align 16
    u32 bytecodeSize = 0;
    u64 sourceHash = 0;
    u32 nameOffset = 0; // ten module (chuoi NUL sau bytecode)
    u32 nameSize = 0;
    u32 reserved[2] = {};
};
static_assert(sizeof(ScriptHeader) == 48);

// ---------------------------------------------------------------------------
// Font (docs/07 §4): file TTF/OTF giu nguyen byte (FreeType doc tu bo nho). Asset "fonts/<stem>"; --font dau tien
// cung ghi them "fonts/default".
// ---------------------------------------------------------------------------
struct FontHeader {
    AssetHeader header;
    u32 dataOffset = 0; // align 16
    u32 dataSize = 0;
    u32 nameOffset = 0; // ten font (chuoi NUL)
    u32 nameSize = 0;
    u32 reserved[4] = {};
};
static_assert(sizeof(FontHeader) == 48);

// ---------------------------------------------------------------------------
// UI layout .uib (docs/07 §3): cay widget POD da flatten tu XML, thu tu DFS (con sau cha, anh em lien tiep theo
// parent). Template (mau item List) la cay con tach rieng: goc co parent = kUiNoNode + co UiNodeFlag_Template, List
// tro toi qua templateNode. Kich thuoc la dp (720p = 1.0). Chuoi UTF-8 NUL trong bang string (offset 0 = "").
// ---------------------------------------------------------------------------
inline constexpr u16 kUiNoNode = 0xFFFFu;
enum class UiNodeType : u8 { Panel = 0, Image, Text, Button, List, Spacer, Template, Input, Count };
enum UiUnit : u8 { UiUnit_Undefined = 0, UiUnit_Point, UiUnit_Percent, UiUnit_Auto };
struct UiDim {
    f32 value = 0.0f;
    u8 unit = UiUnit_Undefined;
    u8 pad[3] = {};
};
static_assert(sizeof(UiDim) == 8);
enum UiNodeFlags : u16 {
    UiNodeFlag_Visible = 1u << 0,
    UiNodeFlag_Clip = 1u << 1,
    UiNodeFlag_HitTest = 1u << 2,    // nhan tap (Button, List)
    UiNodeFlag_Virtualized = 1u << 3, // List: chi tao widget cho item nhin thay
    UiNodeFlag_Ellipsis = 1u << 4,   // Text: cat "..." khi qua maxLines
    UiNodeFlag_Template = 1u << 5,
    UiNodeFlag_Horizontal = 1u << 6, // List cuon ngang
    UiNodeFlag_Wrap = 1u << 7,       // flexWrap
    UiNodeFlag_Password = 1u << 8,   // Input: hien * thay chu
};
// Gia tri enum khop Yoga: flexDirection 0 column,1 column-reverse,2 row,3 row-reverse; justify 0 flex-start,1 center,
// 2 flex-end,3 space-between,4 space-around,5 space-evenly; align 0 auto,1 flex-start,2 center,3 flex-end,4 stretch;
// position 0 static,1 relative,2 absolute; textAlign 0 left,1 center,2 right.
struct UiNodeData {
    u8 type = 0; // UiNodeType
    u8 flexDirection = 0;
    u8 justify = 0;
    u8 alignItems = 4; // stretch
    u8 alignSelf = 0;
    u8 position = 1;
    u8 textAlign = 0;
    u8 valign = 0;    // Text: 0 top, 1 middle, 2 bottom
    u16 flags = UiNodeFlag_Visible;
    u16 parent = kUiNoNode;
    // Input: textOffset = placeholder, onTapOffset = onSubmit, onItemTapOffset = onChange, maxLength = so byte UTF-8 toi da
    u32 idOffset = 0, textOffset = 0, fontOffset = 0, onTapOffset = 0, onItemTapOffset = 0;
    UiDim width, height, minWidth, minHeight, maxWidth, maxHeight, flexBasis, left, top, right, bottom;
    f32 margin[4] = {};  // L T R B (dp)
    f32 padding[4] = {}; // L T R B
    f32 flexGrow = 0.0f, flexShrink = 0.0f, gap = 0.0f, fontSize = 16.0f, opacity = 1.0f, spacing = 0.0f, aspectRatio = 0.0f;
    u32 color = 0xFFFFFFFFu;           // chu (RGBA8, R o byte thap)
    u32 tint = 0xFFFFFFFFu;            // nhan anh/background
    u32 backgroundColor = 0;           // mau nen dac (0 = khong)
    AssetId background = kInvalidAssetId; // texture nen (Panel/Button), 9-slice theo slice
    AssetId image = kInvalidAssetId;      // Image.src
    u16 slice = 0;                        // px bien 9-slice (0 = keo gian)
    u16 maxLines = 0;                     // 0 = khong gioi han
    u16 templateNode = kUiNoNode;         // List: goc Template
    u16 maxLength = 0;                    // Input: 0 = 255
};
static_assert(sizeof(UiNodeData) == 216);

enum class UiBindAttr : u8 { Text = 0, Visible, Image, Items, Color, Opacity, Count };
struct UiBindingData {
    u32 pathOffset = 0; // "hud.fps", "item.name" (trong template)
    u16 node = 0;
    u8 attr = 0; // UiBindAttr
    u8 pad = 0;
};
static_assert(sizeof(UiBindingData) == 8);

struct UiLayoutHeader {
    AssetHeader header;
    u32 nodeCount = 0;
    u32 nodesOffset = 0; // UiNodeData[nodeCount], align 16
    u32 bindingCount = 0;
    u32 bindingsOffset = 0;
    u32 stringsOffset = 0;
    u32 stringsSize = 0;
    u32 nameOffset = 0; // ten man hinh (trong bang string)
    u32 layer = 0;      // 0 hud, 1 window, 2 popup, 3 toast
    u32 reserved[4] = {};
};
static_assert(sizeof(UiLayoutHeader) == 64);
static_assert(sizeof(ScriptHeader) == 48);

// ---------------------------------------------------------------------------
// VfxEffect (docs/02 §4.9): 1 hieu ung = mang emitter cook tu XML (tools/cooker --vfx). Moi emitter mo ta sinh hat
// (shape, rate/burst, doi song, toc do), chuyen dong (gravity/drag), hinh ve (billboard/stretched/mesh/trail), mau theo
// doi song = LUT 8 mau RGBA8 (cooker lay mau gradient), flipbook, uv scroll. Runtime (te::vfx) sim CPU SoA, khong parse.
// ---------------------------------------------------------------------------
enum class VfxRenderMode : u8 { Billboard = 0, Stretched = 1, Mesh = 2, Trail = 3, Ring = 4 }; // Ring: vanh khuyen/quat trong mat phang XY cua node (v13)
enum class VfxBlend : u8 { Additive = 0, Alpha = 1 };
enum class VfxShape : u8 { Point = 0, Sphere = 1, Cone = 2, Box = 3, Circle = 4 };
enum VfxEmitterFlags : u32 {
    VfxFlag_Loop = 1u << 0,            // lap sau duration (khong co: phat 1 lan roi het)
    VfxFlag_Local = 1u << 1,           // hat sim trong khong gian emitter (di theo instance)
    VfxFlag_Soft = 1u << 2,            // soft particle (mo khi gan be mat; chi khi pass co depth)
    VfxFlag_Upright = 1u << 3,         // billboard dung thang theo +Y (cay lua, cot sang)
    VfxFlag_RandomRotation = 1u << 4,  // goc xoay ban dau ngau nhien
    VfxFlag_Prewarm = 1u << 5,         // sim truoc 1 chu ky khi spawn (khoi/lua da chay san)
    VfxFlag_InheritVelocity = 1u << 6, // hat them van toc cua instance * inheritVelocity
    VfxFlag_Shell = 1u << 7,           // Sphere/Circle: chi tren vo (ban kinh = radius), khong trong long
};
struct VfxEmitterData {
    AssetId texture = kInvalidAssetId; // 0: Texture "vfx/<ten>" (RGBA8 co mip); kInvalid = trang
    AssetId mesh = kInvalidAssetId;    // 8: Mesh "vfx/mesh/<ten>" (renderMode Mesh)
    u32 flags = 0;                     // 16: VfxEmitterFlags
    u32 maxParticles = 64;             // 20
    u8 renderMode = 0;                 // 24: VfxRenderMode
    u8 blend = 0;                      // 25: VfxBlend
    u8 shape = 0;                      // 26: VfxShape
    u8 priority = 128;                 // 27: 0 thap .. 255 cao; vuot ngan sach fill -> tat emitter uu tien thap truoc
    f32 duration = 2.0f;               // 28: chu ky (s); Loop: lap; khong Loop: ngung sinh sau duration
    f32 delay = 0.0f;                  // 32: bat dau sinh sau (s) tinh tu spawn
    f32 rate = 10.0f;                  // 36: hat/s
    u32 burstCount = 0;                // 40: so hat sinh 1 luc tai burstTime (moi chu ky)
    f32 burstTime = 0.0f;              // 44
    f32 lifeMin = 1.0f, lifeMax = 1.0f;       // 48
    f32 speedMin = 1.0f, speedMax = 1.0f;     // 56
    float3 direction{0.0f, 1.0f, 0.0f};       // 64: truc phat (local), chuan hoa
    f32 spread = 0.0f;                        // 76: goc non (do) quanh direction (Cone) / lech ngau nhien
    float3 shapeExtents{0.0f, 0.0f, 0.0f};    // 80: Box: nua canh
    f32 shapeRadius = 0.0f;                   // 92: Sphere/Cone/Circle
    float3 gravity{0.0f, 0.0f, 0.0f};         // 96: m/s^2 (world)
    f32 drag = 0.0f;                          // 108: v *= 1 - drag*dt
    f32 sizeMin = 0.5f, sizeMax = 0.5f;       // 112: kich thuoc dau (m, canh billboard / scale mesh)
    f32 sizeEndScale = 1.0f;                  // 120: kich thuoc cuoi = dau * sizeEndScale (tuyen tinh theo doi song)
    f32 stretch = 1.0f;                       // 124: Stretched: dai theo van toc = speed * stretch (m/(m/s))
    f32 rotMin = 0.0f, rotMax = 0.0f;         // 128: toc do xoay (do/s) ngau nhien trong [min, max]
    f32 inheritVelocity = 0.0f;               // 136
    f32 softDistance = 0.5f;                  // 140: khoang cach (m) mo soft particle
    u32 colorLut[8] = {0xFFFFFFFFu, 0xFFFFFFFFu, 0xFFFFFFFFu, 0xFFFFFFFFu,
                       0xFFFFFFFFu, 0xFFFFFFFFu, 0xFFFFFFFFu, 0xFFFFFFFFu}; // 144: RGBA8 (R byte thap) theo t = age/life
    u16 flipCols = 1, flipRows = 1;           // 176: flipbook (frame theo doi song hoac flipFps)
    f32 flipFps = 0.0f;                       // 180: 0 = frame = t * so frame; > 0 = theo thoi gian (lap)
    float2 uvScroll{0.0f, 0.0f};              // 184: uv += uvScroll * tuoi (mesh/trail: lieu quang)
    f32 trailLife = 0.3f;                     // 192: Trail: duoi dai theo thoi gian (s)
    f32 trailMinDist = 0.05f;                 // 196: Trail: khoang cach toi thieu giua 2 diem duoi
    f32 fillCost = 0.0f;                      // 200: cooker uoc luong: rate*life*size^2 (m^2 trung binh tren man)
    u32 reserved = 0;                         // 204
};
static_assert(sizeof(VfxEmitterData) == 208);

// --- v13: cay node kieu Effekseer (docs/02 §4.9). Moi emitter i co them VfxNodeData i: cha (node khac trong cung
// hieu ung hoac goc = instance), cach bam cha (vi tri/xoay/scale), sinh con theo cha (interval/offset/burst/maxGeneration),
// quy tac xoa, vi tri/xoay/scale theo PVA (gia tri + van toc + gia toc ngau nhien) / Easing (dau -> cuoi) / Curve
// (bang 16 mau theo t = tuoi/doi song), luc truong (vortex/turbulence/hut/gio), kill rule, trigger, tham so dong,
// fade in/out, ring, billboard co dinh, am thanh khi sinh. Phan VfxEmitterData cu van la "sinh hat co ban".
// ---------------------------------------------------------------------------
enum class VfxBind : u8 { NotBind = 0, WhenCreating = 1, Always = 2 }; // khong bam cha (theo goc instance) / lay khung cha luc sinh / bam cha lien tuc
enum class VfxParamType : u8 { None = 0, PVA = 1, Easing = 2, Curve = 3 };
enum class VfxEase : u8 {
    Linear = 0, InQuad = 1, OutQuad = 2, InOutQuad = 3, InCubic = 4, OutCubic = 5, InOutCubic = 6, InQuart = 7, OutQuart = 8,
    InOutQuart = 9, InBack = 10, OutBack = 11, InOutBack = 12, OutBounce = 13, InOutSine = 14, Count
};
enum class VfxBillboard : u8 { Billboard = 0, YAxis = 1, Fixed = 2 }; // luon nhin camera / dung thang theo +Y / mat phang XY cua node (xoay theo rot)
enum class VfxForceType : u8 { None = 0, Gravity = 1, Drag = 2, Vortex = 3, Turbulence = 4, Attract = 5, Wind = 6 };
enum class VfxKillType : u8 { None = 0, Plane = 1, Box = 2, Sphere = 3 };
enum class VfxTrigger : u8 { None = 0, External1 = 1, External2 = 2, External3 = 3, External4 = 4, ParentRemoved = 5 };
enum class VfxDynTarget : u8 { None = 0, Scale = 1, Speed = 2, Life = 3, Rate = 4, Alpha = 5, Length = 6 };
enum VfxNodeFlags : u32 {
    VfxNode_RemoveOnLife = 1u << 0,     // het doi song thi xoa (tat = song den khi cha xoa / het con / stop)
    VfxNode_RemoveOnParent = 1u << 1,   // cha bi xoa -> xoa theo
    VfxNode_RemoveOnChildren = 1u << 2, // xoa khi moi con da xoa va khong sinh them duoc
    VfxNode_UniformScale = 1u << 3,     // scale PVA: 1 so ngau nhien cho ca 3 truc
    VfxNode_NoDepth = 1u << 4,          // khong depth test (ve xuyen tuong: UI the gioi, chi dan)
    VfxNode_Aim = 1u << 5,              // truc phat huong ve muc tieu instance (setTarget); param 3 = khoang cach
    VfxNode_KillInside = 1u << 6,       // kill rule: giet ben trong (mac dinh: ben ngoai)
    VfxNode_LegacyRate = 1u << 7,       // sinh theo rate/burst/duration/loop/delay cua VfxEmitterData (XML cu); tat = interval/offset/burst
    VfxNode_RingUvRadial = 1u << 8,     // ring: v theo ban kinh (mac dinh u theo goc, v theo ban kinh)
    VfxNode_SoundOnce = 1u << 9,        // am thanh 1 lan khi node bat dau (mac dinh: moi hat sinh ra)
};
inline constexpr u32 kVfxCurveSamples = 16;
inline constexpr u16 kVfxNoCurve = 0xFFFFu;
inline constexpr u8 kVfxNoParent = 0xFFu;
inline constexpr u32 kVfxDynParams = 4;

struct VfxVec3Param {
    u8 type = 0;          // 0: VfxParamType
    u8 ease = 0;          // 1: VfxEase (Easing)
    u16 curve = 0xFFFFu;  // 2: Curve: chi so curve dau trong bang (x, y, z = 3 curve lien tiep)
    u32 pad = 0;          // 4
    float3 aMin, aMax;    // 8: PVA gia tri dau / Easing dau / Curve: cong them (ngau nhien trong [min, max] tung truc)
    float3 bMin, bMax;    // 32: PVA van toc / Easing cuoi
    float3 cMin, cMax;    // 56: PVA gia toc
};
static_assert(sizeof(VfxVec3Param) == 80);

struct VfxForce {
    u8 type = 0;          // 0: VfxForceType
    u8 falloff = 0;       // 1: 0 khong; 1 sphere: manh trong minDist, giam ve 0 tai maxDist
    u16 pad = 0;
    f32 power = 0.0f;     // 4: gravity/wind: m/s^2; drag: 1/s; vortex: rad/s (ConstantAngle); turbulence: m/s^2; attract: m/s^2
    f32 minDist = 0.0f;   // 8
    f32 maxDist = 0.0f;   // 12
    float3 center;        // 16: khong gian instance (goc hieu ung); attract + VfxNode_Aim: muc tieu instance thay center
    float3 axis{0.0f, 1.0f, 0.0f}; // 28: vortex truc; wind/gravity huong
    f32 extra = 0.0f;     // 40: turbulence tan so (1/m); attract control (0..1: 1 = lai han huong ve tam)
    u32 reserved = 0;     // 44
};
static_assert(sizeof(VfxForce) == 48);

struct VfxNodeData {
    u32 flags = VfxNode_RemoveOnLife | VfxNode_LegacyRate; // 0: VfxNodeFlags
    u8 parent = kVfxNoParent;    // 4: chi so emitter cha (< chi so minh) hoac 0xFF = goc (cha = instance)
    u8 bindPos = 1, bindRot = 1, bindScale = 1; // 5: VfxBind
    u8 billboard = 0;            // 8: VfxBillboard
    u8 lodMask = 7;              // 9: bit tier duoc sinh (1 Low, 2 Mid, 4 High)
    u8 startTrigger = 0;         // 10: VfxTrigger: bat dau sinh khi
    u8 stopTrigger = 0;          // 11: ngung sinh khi
    u8 killTrigger = 0;          // 12: giet het hat khi
    u8 killType = 0;             // 13: VfxKillType
    u8 ringSegments = 24;        // 14
    u8 flipLoop = 1;             // 15: flipbook theo flipFps: 0 mot lan (dung o frame cuoi), 1 lap, 2 di-ve
    u32 maxGeneration = 0;       // 16: so lan sinh toi da cho moi cha (0 = vo han); khong LegacyRate
    f32 genIntervalMin = 0.0f, genIntervalMax = 0.0f; // 20: s giua 2 lan sinh (0 = chi sinh 1 lan tai offset)
    f32 genOffsetMin = 0.0f, genOffsetMax = 0.0f;     // 28: s tu khi cha sinh toi lan sinh dau
    u16 genBurstMin = 1, genBurstMax = 1;             // 36: so hat moi lan sinh
    u8 dynBind[kVfxDynParams] = {};                   // 40: (VfxDynTarget << 4) | (chi so param + 1); 0 = khong
    f32 fadeIn = 0.0f, fadeOut = 0.0f;                // 44: s: alpha tang dan luc sinh / giam dan truoc khi chet
    f32 depthOffset = 0.0f;      // 52: m: dich ve phia camera khi ve (tranh z-fight voi mat dat)
    f32 ringInner = 0.0f;        // 56: ban kinh trong = ringInner * (scale.x/2); ngoai = scale.x/2
    f32 ringCenter = 0.5f;       // 60: vi tri vong giua (0 = trong, 1 = ngoai)
    f32 ringAngleStart = 0.0f, ringAngleEnd = 360.0f; // 64: do (quat < 360 = hinh quat)
    u32 ringColorInner = 0xFFFFFFFFu, ringColorCenter = 0xFFFFFFFFu, ringColorOuter = 0xFFFFFFFFu; // 72: RGBA8 nhan voi LUT
    f32 trailWidthFront = 1.0f, trailWidthMid = 1.0f, trailWidthBack = 0.0f; // 84: he so rong duoi (dau/giua/cuoi) x scale.x
    float4 uvRect{0.0f, 0.0f, 1.0f, 1.0f}; // 96: vung UV (x, y, w, h); flipbook/scroll ap trong vung nay
    float3 killMin, killMax;     // 112: Plane: y = killMin.y; Box: min/max; Sphere: tam = killMin, ban kinh = killMax.x (khong gian instance)
    AssetId sound = kInvalidAssetId;              // 136: AudioClip phat khi sinh hat (hoac SoundOnce)
    f32 soundVolumeMin = 1.0f, soundVolumeMax = 1.0f, soundPitchMin = 1.0f, soundPitchMax = 1.0f; // 144
    VfxVec3Param pos;            // 160: m, trong khung cha (None = chi van toc phat tu VfxEmitterData)
    VfxVec3Param rot;            // 240: do (Euler YXZ); None = roll theo rotMin/rotMax cu
    VfxVec3Param scale;          // 320: he so (quad: x rong, y cao; mesh: xyz); None = size/sizeEnd cu
    VfxForce force[2];           // 400
    float2 pivot{0.0f, 0.0f};    // 496: tam quad theo don vi scale (0,0 giua; 0,-0.5 = day quad tai hat: chum tia tu goc)
    u32 reserved[2] = {};        // 504
};
static_assert(sizeof(VfxNodeData) == 512);

struct VfxEffectHeader {
    AssetHeader header;
    u32 emitterCount = 0;
    u32 emittersOffset = 0; // VfxEmitterData[emitterCount], align 16
    u32 nameOffset = 0;     // chuoi ten (NUL) tu dau blob
    u32 nameSize = 0;       // ke ca NUL
    f32 boundsRadius = 1.0f; // ban kinh uoc luong quanh goc instance (cull)
    f32 duration = 0.0f;     // lon nhat trong emitter khong Loop; 0 = co emitter lap (song den khi stop)
    u32 nodesOffset = 0;     // VfxNodeData[emitterCount], align 16 (v13; 0 = khong co -> mac dinh)
    u32 curvesOffset = 0;    // f32[curveCount * kVfxCurveSamples], align 16
    u32 curveCount = 0;
    u32 reserved[3] = {};
};
static_assert(sizeof(VfxEffectHeader) == 64);

// ---------------------------------------------------------------------------
// LightBake (docs/03 §4, roadmap 54): ket qua bake anh sang tinh cua 1 zone, cooker tinh bang raycast tren tam giac
// opaque/alpha test tinh (cook_light): (1) ban do bong mat troi tinh (ortho theo huong mat troi, depth 16 bit RG8
// hi/lo [0,1] theo sunDepthRange) -> renderer so sanh depth cua fragment (PCF 2x2 thu cong); (2) luoi probe SH L1 RGB
// tren mat phang XZ (y = mat dat + cao probe), moi probe 12 he so + skyVisibility -> renderer danh gia ambient theo
// instance (len/xuong), nhan voi sky/ground color cua SceneLighting. Scene dat theo root != identity (NPC) dung
// probe cua zone chua no; khong co probe -> hemisphere nhu cu.
struct LightProbe {
    float3 position;      // 0: world
    f32 skyVisibility;    // 12: ti le tia len nua cau tren khong bi chan (0..1); < 0 = probe khong hop le (khong co dat)
    f32 sh[12];           // 16: SH L1 RGB: [L00 rgb][L1-1 (y) rgb][L10 (z) rgb][L11 (x) rgb], radiance troi = 1
};
static_assert(sizeof(LightProbe) == 64);

struct LightBakeHeader {
    AssetHeader header;         // 0
    float3 sunDir;              // 16: huong TOI mat troi (world, chuan hoa) luc bake
    f32 texelSize;              // 28: canh 1 texel bong (m)
    float4x4 sunViewProj;       // 32: world -> clip bong tinh (x,y trong [-1,1], z trong [0,1] = depth doc tu RG8)
    AABB bounds;                // 96: hop zone (world) da bake
    u32 shadowWidth = 0;        // 120
    u32 shadowHeight = 0;       // 124
    u32 shadowOffset = 0;       // 128: RG8 (hi, lo): depth16 = hi*256 + lo; 65535 = khong co gi (troi); 0 = khong co ban do
    u32 probeCount = 0;         // 132: gridX * gridZ
    u32 probesOffset = 0;       // 136: LightProbe[probeCount], hang theo z, cot theo x
    u32 gridX = 0, gridZ = 0;   // 140, 144
    f32 probeSpacing = 8.0f;    // 148: buoc luoi (m)
    float3 gridOrigin;          // 152: world xz cua probe (0,0) (y = min bounds)
    f32 probeHeight = 1.2f;     // 164: probe cach mat dat (m)
    f32 depthBias = 0.0f;       // 168: bias so sanh (don vi depth [0,1]) de xuat
    u32 reserved[5] = {};       // 172 -> 192
};
static_assert(sizeof(LightBakeHeader) == 192);

// ---------------------------------------------------------------------------
// ZoneEnv: moi truong zone bac tu Unity (RenderSettings + WeatherManager) qua bo du lieu lacduong-threejs
// (assets/maps/environment/<zone>.json + backdrops.json). Profile theo khung gio: slot 0 dem, 1 binh minh, 2 ngay,
// 3 hoang hon; +12 = troi mua. Lich (schedule) chuyen slot theo gio. Runtime: renderer::evalZoneEnv(hour, weather, tier,
// khoang cach camera) -> SceneLighting che do env (mat troi quay theo gio, ambient palette, haze, suong Unity exp2 co he so
// "aerial" cho camera tren cao, tint lop nui nen). Cong thuc giong map-environment.js / map-render.js cua demo.
// ---------------------------------------------------------------------------
enum ZoneEnvFlags : u32 {
    ZoneEnvFlag_Cycle = 1u << 0,         // mode "cycle": blend profile theo lich; tat = co dinh (profile slot 2)
    ZoneEnvFlag_Fog = 1u << 1,           // RenderSettings.fog bat
    ZoneEnvFlag_RainSupported = 1u << 2, // co profile mua (slot 12..15)
    ZoneEnvFlag_SnowSupported = 1u << 3, // co profile tuyet (slot 16..19)
    ZoneEnvFlag_Event = 1u << 4,         // profile do su kien chon, mac dinh slot 0
};
enum ZoneEnvProfileFlags : u32 { ZoneEnvProfileFlag_Night = 1u << 0 };

struct ZoneEnvProfile {
    u32 slot = 0;            // 0..3 troi quang, 12..15 mua, 16..19 tuyet
    u32 flags = 0;           // ZoneEnvProfileFlags
    f32 night = 0.0f;        // 0..1 theo slot (1, .31, 0, .16)
    u32 bakeGroup = 0;       // chi so o cua atlas event, truoc day de trong
    float4 sun;              // rgb mau mat troi (gia tri Unity, dung truc tiep = linear), w = cuong do
    float4 haze;             // rgb mau suong = nen troi (linear), w = 1
    float4 ambient;          // rgb palette theo slot (linear; chua nhan (.8 - .36*night)), w = 0
    float4 mountains;        // rgba tint lop nui nen (gia tri Unity, nhan trong gamma)
    float4 fogHigh;          // x density, y start (m), z end (m), w = 0 (tier High/Medium)
    float4 fogLow;           // tier Low
    AssetId sky = kInvalidAssetId; // texture panorama troi cua profile (0 = khong)
    AssetId lut = kInvalidAssetId; // LUT 32^3 dang strip 1024x32 UNORM, truoc day de trong
};
static_assert(sizeof(ZoneEnvProfile) == 128);

struct ZoneEnvHeader {
    AssetHeader header;      // 0: flags = ZoneEnvFlags
    float3 sunDir;           // 16: huong TOI mat troi luc trua (world, = -forward cua Directional light)
    f32 sunIntensity;        // 28
    float4 sunColor;         // 32: rgb Directional light (dung truc tiep), w = 0
    float4 fog;              // 48: RenderSettings: x mode (1 linear, 2 exp, 3 exp2), y start, z end, w density
    float4 fogColor;         // 64: RenderSettings fog color (sRGB), w = 1
    float4 ambient;          // 80: RenderSettings ambient (sRGB), w = intensity
    float4 schedule;         // 96: gio ket thuc chuyen tiep, tang dan (vd 4, 8, 16, 20)
    u32 scheduleSlot[4];     // 112: slot dat toi tai moc tuong ung (vd 1, 2, 3, 0)
    u32 profileCount = 0;    // 128
    u32 profilesOffset = 0;  // 132: ZoneEnvProfile[profileCount]
    u32 reserved[6] = {};    // 136 -> 160
};
static_assert(sizeof(ZoneEnvHeader) == 160);

// ---------------------------------------------------------------------------
// Pak: container nhieu asset, moi entry nen zstd rieng (hoac khong nen). Table + string table o cuoi file.
// ---------------------------------------------------------------------------
inline constexpr u32 kPakMagic = fourcc('T', 'P', 'A', 'K');
inline constexpr u16 kPakVersion = 1;
enum class PakCompression : u8 { None = 0, Zstd = 1 };

struct PakHeader {
    u32 magic = kPakMagic;
    u16 version = kPakVersion;
    u8 sourceClass = 0; // SourceClass
    u8 pad = 0;
    u32 entryCount = 0;
    u32 stringsSize = 0;
    u64 tableOffset = 0;   // mang PakEntry[entryCount]
    u64 stringsOffset = 0; // string table (duong dan logic, debug)
    u64 contentHash = 0;   // hash toan bo table (de so sanh phien ban)
};
static_assert(sizeof(PakHeader) == 40);

struct PakEntry {
    AssetId id = kInvalidAssetId;
    u64 offset = 0; // byte tu dau file
    u32 compressedSize = 0;
    u32 rawSize = 0;
    u16 type = 0; // AssetType
    u8 compression = 0; // PakCompression
    u8 pad = 0;
    u32 pathOffset = 0; // vao string table
    u64 contentHash = 0; // fnv1a64 du lieu raw
};
static_assert(sizeof(PakEntry) == 40);

// ---------------------------------------------------------------------------
// Manifest: danh sach pak + asset + scene (zone) va pak moi scene can (docs/02 §4.5). Cooker ghi 1 manifest cho
// 1 bo pak (1 pak/zone + 1 pak chung cho asset >= 2 zone dung). Runtime doc manifest de biet mount pak nao cho
// zone, kiem tra hash pak, tim asset chua mount.
// Layout: [ManifestHeader][ManifestPak * pakCount][ManifestAsset * assetCount][ManifestScene * sceneCount]
//         [u16 deps * depCount][strings]
inline constexpr u32 kManifestMagic = fourcc('T', 'E', 'M', 'F');
inline constexpr u16 kManifestVersion = 1;

struct ManifestHeader {
    u32 magic = kManifestMagic;
    u16 version = kManifestVersion;
    u8 sourceClass = 0; // SourceClass cua ca bo
    u8 pad = 0;
    u32 pakCount = 0;
    u32 assetCount = 0;
    u32 sceneCount = 0;
    u32 depCount = 0;
    u32 stringsSize = 0;
    u32 paksOffset = 0;
    u32 assetsOffset = 0;
    u32 scenesOffset = 0;
    u32 depsOffset = 0;
    u32 stringsOffset = 0;
    u64 contentHash = 0; // hash bang asset (so sanh phien ban manifest)
};
static_assert(sizeof(ManifestHeader) == 56);

struct ManifestPak {
    u32 nameOffset = 0;  // ten file pak (cung thu muc voi manifest), vd "008_SZ.pak"
    u32 entryCount = 0;
    u64 size = 0;        // byte file
    u64 contentHash = 0; // = PakHeader::contentHash (hash bang entry) de kiem tra pak dung phien ban
    u32 flags = 0;       // ManifestPakFlag
    u32 pad = 0;
};
static_assert(sizeof(ManifestPak) == 32);
enum ManifestPakFlags : u32 { ManifestPakFlag_Shared = 1u << 0 };

struct ManifestAsset {
    AssetId id = kInvalidAssetId;
    u32 pathOffset = 0;
    u32 rawSize = 0;
    u16 type = 0; // AssetType
    u16 pak = 0;  // index vao bang pak
    u32 pad = 0;
};
static_assert(sizeof(ManifestAsset) == 24);

struct ManifestScene {
    AssetId id = kInvalidAssetId; // asset Scene
    u32 nameOffset = 0;           // ten zone (stem), vd "008_SZ"
    u16 firstDep = 0, depCount = 0; // pak can mount (pak rieng + pak chung), index vao bang deps
};
static_assert(sizeof(ManifestScene) == 16);

// Hash duong dan logic -> AssetId. Chuan hoa: chu thuong, '\\' -> '/'.
TE_API AssetId makeAssetId(const char* logicalPath);
TE_API AssetId makeAssetId(const char* logicalPath, usize len);

} // namespace te::resource
