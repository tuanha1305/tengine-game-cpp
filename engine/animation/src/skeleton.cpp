#include <te/animation/skeleton.h>

#include <te/resource/vertex_packing.h>

#include <cmath>

namespace te::animation {

using namespace te::resource;

void bindPose(const SkeletonView& skel, Span<JointPose> out) noexcept {
    const Span<const SkeletonJoint> joints = skel.joints();
    const usize n = out.size() < joints.size() ? out.size() : joints.size();
    for (usize i = 0; i < n; ++i) {
        const SkeletonJoint& j = joints[i];
        out[i].translation = {j.bindTranslation.x, j.bindTranslation.y, j.bindTranslation.z};
        out[i].rotation = {j.bindRotation.x, j.bindRotation.y, j.bindRotation.z, j.bindRotation.w};
        out[i].scale = {j.bindScale.x, j.bindScale.y, j.bindScale.z};
    }
}

void buildTrackMap(const AnimationView& clip, const SkeletonView& skel, Vector<u16>& out) {
    const Span<const AnimationTrack> tracks = clip.tracks();
    const Span<const SkeletonJoint> joints = skel.joints();
    out.resize(tracks.size());
    for (usize t = 0; t < tracks.size(); ++t) {
        out[t] = kSkeletonNoParent;
        for (usize j = 0; j < joints.size(); ++j) {
            if (joints[j].nameHash == tracks[t].jointNameHash) {
                out[t] = static_cast<u16>(j);
                break;
            }
        }
    }
}

f32 wrapTime(f32 t, f32 duration, bool loop) noexcept {
    if (duration <= 0.0f) {
        return 0.0f;
    }
    if (loop) {
        t = std::fmod(t, duration);
        if (t < 0.0f) {
            t += duration;
        }
        return t;
    }
    return t < 0.0f ? 0.0f : (t > duration ? duration : t);
}

namespace {
inline quat unpackQuat(const i16 q[4]) noexcept {
    return normalize(quat(unpackSnorm16(q[0]), unpackSnorm16(q[1]), unpackSnorm16(q[2]), unpackSnorm16(q[3])));
}
} // namespace

void sampleClip(const AnimationView& clip, Span<const u16> trackMap, f32 time, Span<JointPose> inout) noexcept {
    const AnimationHeader& h = *clip.header;
    const Span<const AnimationTrack> tracks = clip.tracks();
    // frame = time * fps, noi suy f0..f1
    f32 pos = time * h.frameRate;
    const f32 maxFrame = static_cast<f32>(h.frameCount - 1);
    if (pos < 0.0f) pos = 0.0f;
    if (pos > maxFrame) pos = maxFrame;
    const u32 f0 = static_cast<u32>(pos);
    const u32 f1 = f0 + 1 < h.frameCount ? f0 + 1 : f0;
    const f32 a = pos - static_cast<f32>(f0);
    for (usize t = 0; t < tracks.size() && t < trackMap.size(); ++t) {
        const u16 j = trackMap[t];
        if (j == kSkeletonNoParent || j >= inout.size()) {
            continue;
        }
        const AnimationTrack& tr = tracks[t];
        JointPose& p = inout[j];
        if (tr.flags & AnimTrack_Translation) {
            p.translation = lerp(clip.translation(tr, f0), clip.translation(tr, f1), a);
        }
        if (tr.flags & AnimTrack_Rotation) {
            i16 q0[4], q1[4];
            clip.rotationRaw(tr, f0, q0);
            if (f1 != f0 && a > 0.0f) {
                clip.rotationRaw(tr, f1, q1);
                p.rotation = nlerp(unpackQuat(q0), unpackQuat(q1), a);
            } else {
                p.rotation = unpackQuat(q0);
            }
        }
        if (tr.flags & AnimTrack_Scale) {
            p.scale = lerp(clip.scale(tr, f0), clip.scale(tr, f1), a);
        }
    }
}

void blendPose(Span<const JointPose> a, Span<const JointPose> b, f32 t, Span<JointPose> out) noexcept {
    const usize n = out.size();
    for (usize i = 0; i < n && i < a.size() && i < b.size(); ++i) {
        out[i].translation = lerp(a[i].translation, b[i].translation, t);
        out[i].rotation = nlerp(a[i].rotation, b[i].rotation, t);
        out[i].scale = lerp(a[i].scale, b[i].scale, t);
    }
}

void computeModel(const SkeletonView& skel, Span<const JointPose> local, Span<float3x4> outModel) noexcept {
    const Span<const SkeletonJoint> joints = skel.joints();
    const usize n = outModel.size() < joints.size() ? outModel.size() : joints.size();
    for (usize i = 0; i < n && i < local.size(); ++i) {
        const float3x4 m = float3x4::trs(local[i].translation, local[i].rotation, local[i].scale);
        const u16 parent = joints[i].parent;
        outModel[i] = (parent == kSkeletonNoParent || parent >= i) ? m : outModel[parent] * m;
    }
}

void computePalette(const SkeletonView& skel, const float3x4& world, Span<const float3x4> model,
                    Span<float3x4> outPalette) noexcept {
    const Span<const float3x4> inv = skel.inverseBind();
    const usize n = outPalette.size();
    for (usize i = 0; i < n && i < model.size() && i < inv.size(); ++i) {
        outPalette[i] = world * model[i] * inv[i];
    }
}

AABB jointBounds(const float3x4& world, Span<const float3x4> model, f32 radius) noexcept {
    AABB b;
    for (usize i = 0; i < model.size(); ++i) {
        b.expand(transformPoint(world, model[i].translation()));
    }
    if (b.isValid()) {
        b.min -= float3(radius, radius, radius);
        b.max += float3(radius, radius, radius);
    }
    return b;
}

} // namespace te::animation
