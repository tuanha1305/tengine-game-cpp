#include "cook_skeleton.h"

#include <te/core/hash.h>
#include <te/resource/vertex_packing.h>

#include <algorithm>
#include <cmath>
#include <cstring>
#include <map>
#include <set>

namespace te::cook {

using namespace resource;

namespace {

struct Strings {
    Vector<char> data;
    u32 add(const std::string& s) {
        const u32 off = static_cast<u32>(data.size());
        for (char c : s) data.pushBack(c);
        data.pushBack('\0');
        return off;
    }
};

} // namespace

bool cookSkeleton(const ImportedScene& scene, const std::vector<float3x4>& world, usize skinIndex,
                  SkeletonCookResult& out) {
    if (skinIndex >= scene.skins.size()) return false;
    const ImportedSkin& skin = scene.skins[skinIndex];
    const usize nSkin = skin.joints.size();
    if (nSkin == 0) return false;
    for (usize j = 0; j < nSkin; ++j) {
        if (skin.joints[j] < 0 || static_cast<usize>(skin.joints[j]) >= scene.nodes.size()) {
            TE_LOG_WARN("cooker", "  skin '%s': joint %zu khong co node -> bo", skin.name.c_str(), j);
            return false;
        }
    }
    // Node to tien cua joint: binh thuong gop vao bind pose cuc bo (tinh). Nhung neu co clip dieu khien mot to tien
    // (vd `Bip01` cua rig Biped: huong dung + root motion, GLB tham chieu da bo node nay, unity_extract dung lai) thi
    // ca chuoi to tien cua joint do thanh joint khong trong so, de chuyen dong ap dung dung va phan tinh khong mat.
    std::set<i32> animated;
    for (const ImportedAnimation& an : scene.animations) {
        for (const ImportedChannel& ch : an.channels) {
            if (ch.node >= 0 && !ch.times.empty()) animated.insert(ch.node);
        }
    }
    std::set<i32> jointNodes(skin.joints.begin(), skin.joints.end());
    usize extra = 0;
    for (usize j = 0; j < nSkin; ++j) {
        bool anyAnimated = false;
        for (i32 p = scene.nodes[static_cast<usize>(skin.joints[j])].parent; p >= 0; p = scene.nodes[static_cast<usize>(p)].parent) {
            anyAnimated = anyAnimated || animated.count(p) != 0;
        }
        if (!anyAnimated) continue;
        for (i32 p = scene.nodes[static_cast<usize>(skin.joints[j])].parent; p >= 0; p = scene.nodes[static_cast<usize>(p)].parent) {
            if (jointNodes.insert(p).second) ++extra;
        }
    }
    const usize n = jointNodes.size();
    if (n > kSkeletonMaxJoints) {
        TE_LOG_WARN("cooker", "  skin '%s': %zu joint (%zu skin + %zu to tien; toi da %u) -> bo", skin.name.c_str(), n, nSkin,
                    extra, kSkeletonMaxJoints);
        return false;
    }
    // sap joint theo index node (DFS cha truoc con) -> cha luon truoc con trong skeleton; std::set da sap theo node
    std::vector<i32> nodeOf(jointNodes.begin(), jointNodes.end());
    std::map<i32, u16> jointOfNode; // node -> index joint MOI
    for (usize k = 0; k < n; ++k) jointOfNode[nodeOf[k]] = static_cast<u16>(k);
    out.skin.jointRemap.assign(nSkin, 0);
    std::vector<usize> skinIndexOfNode(n, ~usize{0}); // index joint skin glTF (inverse bind) cua tung joint moi
    for (usize j = 0; j < nSkin; ++j) {
        const u16 k = jointOfNode[skin.joints[j]];
        out.skin.jointRemap[j] = static_cast<u8>(k);
        skinIndexOfNode[k] = j;
    }
    if (extra > 0) {
        TE_LOG_INFO("cooker", "  skin '%s': them %zu node to tien co animation lam joint (%zu joint)", skin.name.c_str(), extra, n);
    }
    Strings strings;
    strings.add("");
    Vector<SkeletonJoint> joints;
    Vector<float3x4> inv;
    joints.resize(n);
    inv.resize(n);
    out.skin.jointPositions.resize(n);
    out.skin.inverseBind.resize(n);
    for (usize k = 0; k < n; ++k) {
        const usize j = skinIndexOfNode[k]; // index skin goc (~0 = joint to tien, khong trong so)
        const i32 node = nodeOf[k];
        // to tien gan nhat la joint
        i32 p = scene.nodes[static_cast<usize>(node)].parent;
        u16 parentJoint = kSkeletonNoParent;
        i32 parentNode = -1;
        while (p >= 0) {
            auto it = jointOfNode.find(p);
            if (it != jointOfNode.end()) {
                parentJoint = it->second;
                parentNode = p;
                break;
            }
            p = scene.nodes[static_cast<usize>(p)].parent;
        }
        TE_ASSERT(parentJoint == kSkeletonNoParent || parentJoint < k);
        // bind cuc bo so voi joint cha (gop node khong phai joint): inverse(world[cha]) * world[node]
        const float3x4 w = world[static_cast<usize>(node)];
        const float3x4 local = parentNode < 0 ? w : inverse(world[static_cast<usize>(parentNode)]) * w;
        SkeletonJoint& sj = joints[k];
        const float3 t = local.translation();
        const float3 s{length(local.column(0)), length(local.column(1)), length(local.column(2))};
        const quat q = quatFromRotation(local);
        sj.bindTranslation = float4(t, 0.0f);
        sj.bindRotation = float4(q.x, q.y, q.z, q.w);
        sj.bindScale = float4(s, 0.0f);
        sj.nameHash = fnv1a64(scene.nodes[static_cast<usize>(node)].name.c_str());
        sj.parent = parentJoint;
        sj.nameOffset = strings.add(scene.nodes[static_cast<usize>(node)].name);
        inv[k] = j != ~usize{0} ? skin.inverseBind[j] : inverse(w); // joint to tien: khong dinh vao vertex nao
        out.skin.jointPositions[k] = w.translation();
        out.skin.inverseBind[k] = inv[k];
    }
    SkeletonHeader h;
    h.header.type = static_cast<u16>(AssetType::Skeleton);
    h.jointCount = static_cast<u32>(n);
    h.jointsOffset = static_cast<u32>(alignUp(sizeof(SkeletonHeader), static_cast<usize>(16)));
    h.inverseBindOffset = alignUp(h.jointsOffset + static_cast<u32>(n * sizeof(SkeletonJoint)), 16u);
    h.stringsOffset = alignUp(h.inverseBindOffset + static_cast<u32>(n * sizeof(float3x4)), 16u);
    h.stringsSize = static_cast<u32>(strings.data.size());
    h.header.size = alignUp(h.stringsOffset + h.stringsSize, 16u);
    out.blob.clear();
    out.blob.resize(h.header.size, 0);
    std::memcpy(out.blob.data(), &h, sizeof(h));
    std::memcpy(out.blob.data() + h.jointsOffset, joints.data(), n * sizeof(SkeletonJoint));
    std::memcpy(out.blob.data() + h.inverseBindOffset, inv.data(), n * sizeof(float3x4));
    std::memcpy(out.blob.data() + h.stringsOffset, strings.data.data(), strings.data.size());
    out.contentHash = hashBytes(out.blob.data(), out.blob.size());
    out.jointCount = static_cast<u32>(n);
    out.name = skin.name;
    return true;
}

namespace {

// Gia tri kenh tai thoi diem t (comps = 3/4). CubicSpline: dung gia tri (bo tangent), noi suy tuyen tinh.
void sampleChannel(const ImportedChannel& ch, f32 t, f32* out, usize comps) {
    const usize keys = ch.times.size();
    const usize perKey = ch.interp == AnimInterp::CubicSpline ? comps * 3 : comps;
    const usize valOff = ch.interp == AnimInterp::CubicSpline ? comps : 0; // phan tu "value" o giua
    auto value = [&](usize k, usize c) { return ch.values[k * perKey + valOff + c]; };
    if (keys == 0) {
        for (usize c = 0; c < comps; ++c) out[c] = c == 3 ? 1.0f : 0.0f;
        return;
    }
    if (t <= ch.times[0] || keys == 1) {
        for (usize c = 0; c < comps; ++c) out[c] = value(0, c);
        return;
    }
    if (t >= ch.times[keys - 1]) {
        for (usize c = 0; c < comps; ++c) out[c] = value(keys - 1, c);
        return;
    }
    const usize k1 = static_cast<usize>(std::upper_bound(ch.times.begin(), ch.times.end(), t) - ch.times.begin());
    const usize k0 = k1 - 1;
    const f32 dt = ch.times[k1] - ch.times[k0];
    const f32 a = (ch.interp == AnimInterp::Step || dt <= 0.0f) ? 0.0f : (t - ch.times[k0]) / dt;
    if (comps == 4) {
        const quat q0{value(k0, 0), value(k0, 1), value(k0, 2), value(k0, 3)};
        const quat q1{value(k1, 0), value(k1, 1), value(k1, 2), value(k1, 3)};
        const quat q = a <= 0.0f ? normalize(q0) : slerp(normalize(q0), normalize(q1), a);
        out[0] = q.x; out[1] = q.y; out[2] = q.z; out[3] = q.w;
    } else {
        for (usize c = 0; c < comps; ++c) out[c] = value(k0, c) + (value(k1, c) - value(k0, c)) * a;
    }
}

} // namespace

bool cookAnimation(const ImportedScene& scene, const ImportedAnimation& anim, f32 fps, AnimationCookResult& out) {
    if (fps <= 0.0f) fps = 30.0f;
    // gom kenh theo node
    std::map<i32, const ImportedChannel*[3]> byNode;
    for (const ImportedChannel& ch : anim.channels) {
        if (ch.node < 0 || static_cast<usize>(ch.node) >= scene.nodes.size() || ch.times.empty()) continue;
        byNode[ch.node][static_cast<usize>(ch.path)] = &ch;
    }
    if (byNode.empty()) {
        TE_LOG_WARN("cooker", "  anim '%s': khong co kenh hop le -> bo", anim.name.c_str());
        return false;
    }
    const f32 duration = anim.duration > 0.0f ? anim.duration : 0.0f;
    const u32 frameCount = static_cast<u32>(std::lround(static_cast<double>(duration) * static_cast<double>(fps))) + 1u;
    Strings strings;
    strings.add("");
    const u32 nameOff = strings.add(anim.name);
    Vector<AnimationTrack> tracks;
    Vector<u8> data; // du lieu frame, dat sau bang track; offset tinh sau
    struct Pending { usize t, r, s; }; // offset trong data (~0 = khong)
    std::vector<Pending> pend;
    // Preserve the exact quantized bytes. No error tolerance and no change to channel interpolation.
    auto compact = [&](usize start, usize stride, u32 flag, AnimationTrack& track) {
        if (frameCount < 2) return;
        for (usize offset = start + stride; offset < data.size(); offset += stride)
            if (std::memcmp(data.data() + start, data.data() + offset, stride) != 0) return;
        track.flags |= flag;
        data.resize(start + stride);
    };
    for (const auto& kv : byNode) {
        const ImportedChannel* const* chs = kv.second;
        AnimationTrack tr;
        tr.jointNameHash = fnv1a64(scene.nodes[static_cast<usize>(kv.first)].name.c_str());
        tr.nameOffset = strings.add(scene.nodes[static_cast<usize>(kv.first)].name);
        Pending pd{~usize{0}, ~usize{0}, ~usize{0}};
        f32 v[4];
        if (chs[0]) {
            tr.flags |= AnimTrack_Translation;
            pd.t = data.size();
            for (u32 f = 0; f < frameCount; ++f) {
                sampleChannel(*chs[0], static_cast<f32>(f) / fps, v, 3);
                const usize o = data.size();
                data.resize(o + 12);
                std::memcpy(data.data() + o, v, 12);
            }
            compact(pd.t, 12, AnimTrack_ConstantTranslation, tr);
        }
        if (chs[1]) {
            tr.flags |= AnimTrack_Rotation;
            pd.r = data.size();
            for (u32 f = 0; f < frameCount; ++f) {
                sampleChannel(*chs[1], static_cast<f32>(f) / fps, v, 4);
                const i16 q[4] = {packSnorm16(v[0]), packSnorm16(v[1]), packSnorm16(v[2]), packSnorm16(v[3])};
                const usize o = data.size();
                data.resize(o + 8);
                std::memcpy(data.data() + o, q, 8);
            }
            compact(pd.r, 8, AnimTrack_ConstantRotation, tr);
        }
        if (chs[2]) {
            tr.flags |= AnimTrack_Scale;
            pd.s = data.size();
            for (u32 f = 0; f < frameCount; ++f) {
                sampleChannel(*chs[2], static_cast<f32>(f) / fps, v, 3);
                const usize o = data.size();
                data.resize(o + 12);
                std::memcpy(data.data() + o, v, 12);
            }
            compact(pd.s, 12, AnimTrack_ConstantScale, tr);
        }
        tracks.pushBack(tr);
        pend.push_back(pd);
    }
    AnimationHeader h;
    h.header.type = static_cast<u16>(AssetType::Animation);
    h.duration = duration;
    h.frameRate = fps;
    h.frameCount = frameCount;
    h.trackCount = static_cast<u32>(tracks.size());
    h.tracksOffset = static_cast<u32>(alignUp(sizeof(AnimationHeader), static_cast<usize>(16)));
    const u32 dataOffset = alignUp(h.tracksOffset + static_cast<u32>(tracks.size() * sizeof(AnimationTrack)), 16u);
    h.stringsOffset = alignUp(dataOffset + static_cast<u32>(data.size()), 16u);
    h.stringsSize = static_cast<u32>(strings.data.size());
    h.nameOffset = nameOff;
    h.header.size = alignUp(h.stringsOffset + h.stringsSize, 16u);
    for (usize i = 0; i < tracks.size(); ++i) {
        if (pend[i].t != ~usize{0}) tracks[i].translationOffset = dataOffset + static_cast<u32>(pend[i].t);
        if (pend[i].r != ~usize{0}) tracks[i].rotationOffset = dataOffset + static_cast<u32>(pend[i].r);
        if (pend[i].s != ~usize{0}) tracks[i].scaleOffset = dataOffset + static_cast<u32>(pend[i].s);
    }
    out.blob.clear();
    out.blob.resize(h.header.size, 0);
    std::memcpy(out.blob.data(), &h, sizeof(h));
    std::memcpy(out.blob.data() + h.tracksOffset, tracks.data(), tracks.size() * sizeof(AnimationTrack));
    if (!data.empty()) std::memcpy(out.blob.data() + dataOffset, data.data(), data.size());
    std::memcpy(out.blob.data() + h.stringsOffset, strings.data.data(), strings.data.size());
    out.contentHash = hashBytes(out.blob.data(), out.blob.size());
    out.trackCount = h.trackCount;
    out.frameCount = frameCount;
    out.duration = duration;
    out.name = anim.name;
    return true;
}

} // namespace te::cook
