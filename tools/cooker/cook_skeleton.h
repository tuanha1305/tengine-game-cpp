#pragma once
#include "cook_types.h"

namespace te::cook {

// Joint cua skin glTF co the dat con truoc cha (Unity): skeleton sap lai theo thu tu node (cha truoc con), mesh
// skinned phai remap index joint trong vertex theo jointRemap.
struct SkinCookInfo {
    std::vector<float3> jointPositions;   // theo thu tu MOI: vi tri bind cua joint trong khong gian goc scene (bounds)
    std::vector<float3x4> inverseBind;    // theo thu tu MOI: dinh mesh-space -> khong gian joint (skinRadius)
    std::vector<u8> jointRemap;           // index joint skin glTF -> index joint skeleton
};

struct SkeletonCookResult {
    Vector<u8> blob;
    u64 contentHash = 0;
    u32 jointCount = 0;
    SkinCookInfo skin;
    std::string name;
};

struct AnimationCookResult {
    Vector<u8> blob;
    u64 contentHash = 0;
    u32 trackCount = 0, frameCount = 0;
    f32 duration = 0.0f;
    std::string name;
};

// Skeleton tu skin: joint sap theo thu tu node (cha truoc con), parent = joint to tien gan nhat (gop node khong phai
// joint vao bind pose cuc bo), inverse bind tu glTF. world = ma tran the gioi cua tung node (cha truoc con).
bool cookSkeleton(const ImportedScene& scene, const std::vector<float3x4>& world, usize skinIndex,
                  SkeletonCookResult& out);

// Clip: lay mau deu fps mau/giay moi kenh (linear/step/cubic -> gia tri tai mau), track theo ten node (nameHash).
bool cookAnimation(const ImportedScene& scene, const ImportedAnimation& anim, f32 fps, AnimationCookResult& out);

} // namespace te::cook
