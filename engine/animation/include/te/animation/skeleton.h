#pragma once
// Skinning runtime toi thieu (Phase 2, truoc ozz): pose cuc bo TRS theo skeleton da cook, lay mau clip (noi suy frame),
// blend 2 pose, ma tran model (cha * con) va palette GPU (world * model * inverseBind). Khong cap phat: caller cap mang
// theo jointCount().
#include <te/core/containers/span.h>
#include <te/core/containers/vector.h>
#include <te/core/math/all.h>
#include <te/resource/asset_views.h>

namespace te::animation {

struct JointPose {
    float3 translation{0, 0, 0};
    quat rotation;
    float3 scale{1, 1, 1};
};

// Bind pose cuc bo cua moi joint.
TE_API void bindPose(const resource::SkeletonView& skel, Span<JointPose> out) noexcept;

// Map track clip -> joint skeleton theo nameHash (kSkeletonNoParent = khong co joint). out.size() = trackCount.
TE_API void buildTrackMap(const resource::AnimationView& clip, const resource::SkeletonView& skel, Vector<u16>& out);

// Thoi gian trong [0, duration]: loop -> wrap, khong loop -> clamp.
TE_API f32 wrapTime(f32 t, f32 duration, bool loop) noexcept;

// Lay mau clip tai time (giay, da wrap) vao pose (joint khong co track giu nguyen). trackMap tu buildTrackMap.
TE_API void sampleClip(const resource::AnimationView& clip, Span<const u16> trackMap, f32 time,
                       Span<JointPose> inout) noexcept;

// out = lerp(a, b, t) (nlerp rotation). Cung so joint.
TE_API void blendPose(Span<const JointPose> a, Span<const JointPose> b, f32 t, Span<JointPose> out) noexcept;

// model[j] = model[parent] * trs(local[j]) (goc = khong gian model skeleton).
TE_API void computeModel(const resource::SkeletonView& skel, Span<const JointPose> local,
                         Span<float3x4> outModel) noexcept;

// palette[j] = world * model[j] * inverseBind[j].
TE_API void computePalette(const resource::SkeletonView& skel, const float3x4& world, Span<const float3x4> model,
                           Span<float3x4> outPalette) noexcept;

// Hop bao cac goc joint (model space, da nhan world) mo rong radius.
TE_API AABB jointBounds(const float3x4& world, Span<const float3x4> model, f32 radius) noexcept;

} // namespace te::animation
