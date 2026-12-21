#include <te/renderer/scene_renderer.h>

namespace te::renderer {
using namespace te::resource;

bool SceneRenderer::setPosePlan(SceneHandle h, const animation::PosePlan& plan) {
    Scene* sc = sceneOf(h);
    if (!sc || sc->link.driver.isValid()) return false;
    const auto& old = sc->plan;
    if (!sc->controlled || old.serial != plan.serial || old.action != plan.action) {
        ++sc->animSerial;
        sc->clipBlendSec = plan.crossfade;
    }
    if (!sc->controlled || std::memcmp(old.prefetch, plan.prefetch, sizeof(plan.prefetch)) ||
        (!plan.prefetch[0] && (old.base != plan.base || old.next != plan.next || old.action != plan.action))) {
        releaseList(sc->wantAnimations, AssetType::Animation);
        const auto add = [&](AssetId id) {
            bool seen = !id;
            for (AssetId held : sc->wantAnimations) seen |= id == held;
            if (!seen) want(sc->wantAnimations, id, AssetType::Animation);
        };
        for (AssetId id : plan.prefetch) add(id);
        add(plan.base);
        add(plan.next);
        add(plan.action);
    }
    sc->clip = plan.base;
    sc->controlled = true;
    sc->plan = plan;
    return true;
}

void SceneRenderer::samplePlan(SkinInstance& s, const SkeletonView& skel, const animation::PosePlan& p, u32& animated) {
    const u32 n = skel.jointCount();
    auto sample = [&](u32 slot, AssetId id, f32 phase, Span<animation::JointPose> out) {
        const u32* index = id ? m_animationIndex.find(id) : nullptr;
        if (!index) return false;
        const auto clip = AnimationView::parse(m_animations[*index].blob.span());
        if (!clip.valid()) return false;
        auto& map = s.maps[slot];
        if (map.id != id) {
            animation::buildTrackMap(clip, skel, map.tracks);
            map.id = id;
        }
        animation::sampleClip(clip, map.tracks.span(), saturate(phase) * clip.header->duration, out);
        return true;
    };
    animation::JointPose tmp[kSkeletonMaxJoints], ref[kSkeletonMaxJoints];
    Span<animation::JointPose> layer(tmp, n), bind(ref, n);
    bool any = sample(0, p.base, p.phase, s.pose.span());
    if (p.mix > 0 && p.next && p.next != p.base) {
        animation::bindPose(skel, layer);
        if (sample(1, p.next, p.phase, layer)) {
            animation::blendPose(s.pose.span(), {tmp, n}, any ? saturate(p.mix) : 1, s.pose.span());
            any = true;
        }
    }
    if (p.action) {
        u8 mask[kSkeletonMaxJoints];
        animation::bindPose(skel, layer);
        if (sample(2, p.action, p.actionPhase, layer) && animation::subtreeMask(skel, p.maskRoot, {mask, n})) {
            animation::bindPose(skel, bind);
            if (p.extractRoot && n) layer[0].translation = bind[0].translation;
            animation::applyLayer(s.pose.span(), {tmp, n}, {ref, n}, {mask, n}, p.weight, p.additive);
            any = true;
        }
    }
    if (any) ++animated;
}

const SceneRenderer::SkinInstance* SceneRenderer::driverSkin(SceneHandle h) const {
    const Scene* driver = sceneOf(h);
    if (!driver || driver->link.driver.isValid()) return nullptr;
    for (const SkinInstance& s : m_skins)
        if (s.alive && &m_scenes[s.scene] == driver ) return &s;
    return nullptr;
}

float3 SceneRenderer::rootDelta(SceneHandle h, AssetId id, f32 from, f32 to, bool loop) const {
    const SkinInstance* s = driverSkin(h);
    const u32* idx = m_animationIndex.find(id);
    if (!idx || !s) return {};
    const auto clip = AnimationView::parse(m_animations[*idx].blob.span());
    if (!clip.valid()) return {};
    for (const auto& map : s->maps) {
        if (map.id != id) continue;
        const f32 duration = clip.header->duration;
        return animation::rootDelta(clip, map.tracks.span(), 0, from * duration, to * duration, loop);
    }
    // The first step of a prefetched action runs before its first visual sample.
    const auto skel = SkeletonView::parse(m_skeletons[s->skeleton].blob.span());
    if (!skel.valid()) return {};
    Vector<u16> tracks;
    animation::buildTrackMap(clip, skel, tracks);
    const f32 duration = clip.header->duration;
    return animation::rootDelta(clip, tracks.span(), 0, from * duration, to * duration, loop);
}

bool SceneRenderer::jointWorld(SceneHandle h, u64 hash, float3x4& out) const {
    const SkinInstance* s = driverSkin(h);
    if (!s) return false;
    const auto skel = SkeletonView::parse(m_skeletons[s->skeleton].blob.span());
    if (!skel.valid() || s->model.size() != skel.jointCount()) return false;
    const auto joints = skel.joints();
    for (u32 j = 0; j < skel.jointCount(); ++j) {
        if (joints[j].nameHash == hash) {
            out = s->world * s->model[j];
            return true;
        }
    }
    return false;
}

bool SceneRenderer::attachPart(SceneHandle part, SceneHandle driver, u64 socket, const float3x4& offset) {
    Scene* sc = sceneOf(part);
    const Scene* body = sceneOf(driver);
    if (!sc || !body || sc == body || body->link.driver.isValid()) return false;
    sc->link = {driver, socket, offset, false};
    ++m_skeletonRevision;
    return true;
}

bool SceneRenderer::partWaitingForDriver(SceneHandle part) const {
    const Scene* sc = sceneOf(part);
    return sc && sc->link.driver.isValid() && sc->link.waiting && sceneOf(sc->link.driver);
}

bool SceneRenderer::partReady(SceneHandle part) const {
    const Scene* sc = sceneOf(part);
    return sc && sc->ready && !sc->missing && sc->renderables && (!sc->link.driver.isValid() || sc->link.linked);
}

void SceneRenderer::setSceneVisible(SceneHandle h, bool visible) {
    if (auto* sc = sceneOf(h)) sc->visible = visible;
}

// Second pass after driver poses, independent of scene/skin free-list order. The driver's
// generation is checked every frame so a reclaimed slot cannot animate an orphan.
void SceneRenderer::updateAttachments() {
    for (u32 slot = 0; slot < m_scenes.size(); ++slot) {
        Scene& sc = m_scenes[slot];
        Attachment& link = sc.link;
        if (!sc.alive || !link.driver.isValid()) continue;
        link.linked = false;
        const SkinInstance* parent = driverSkin(link.driver);
        const Scene* driver = sceneOf(link.driver);
        link.waiting = driver && (!driver->visible || !driver->ready || (parent && (parent->hidden || parent->model.empty())));
        if (!parent || link.waiting) continue;
        const SceneHandle h{(sc.gen << 16) | (slot + 1)};
        bool skinned = false;
        for (const auto& s : m_skins) skinned |= s.alive && s.scene == slot;
        if (link.socket && !skinned) {
            float3x4 joint;
            if (jointWorld(link.driver, link.socket, joint)) {
                const auto root = joint * link.offset;
                if (std::memcmp(&root, &sc.root, sizeof(root))) setSceneRoot(h, root);
                link.linked = true;
            }
            continue;
        }
        const auto source = SkeletonView::parse(m_skeletons[parent->skeleton].blob.span());
        if (!source.valid()) continue;
        const auto target = parent->world * link.offset;
        if (std::memcmp(&target, &sc.root, sizeof(target))) setSceneRoot(h, target);
        bool matched = false, valid = true;
        for (SkinInstance& s : m_skins) {
            if (!s.alive || s.scene != slot) continue;
            const auto skel = SkeletonView::parse(m_skeletons[s.skeleton].blob.span());
            if (!skel.valid()) { valid = false; break; }
            const u32 n = skel.jointCount();
            if (s.mappedRevision != m_skeletonRevision || s.jointMap.size() != n) {
                s.jointMap.resize(n);
                s.model.resize(n);
                s.palette.resize(n);
                s.pose.resize(n);
                animation::bindPose(skel, s.pose.span());
                for (u32 i = 0; i < n; ++i) {
                    s.jointMap[i] = kSkeletonNoParent;
                    for (u32 j = 0; j < source.jointCount(); ++j) {
                        // Hair/face rigs can have their own root with no shared name. The socket
                        // drives that root while secondary joints keep their local bind transforms.
                        const bool anchor = link.socket && skel.joints()[i].parent == kSkeletonNoParent;
                        const u64 hash = anchor ? link.socket : skel.joints()[i].nameHash;
                        if (hash == source.joints()[j].nameHash) {
                            s.jointMap[i] = static_cast<u16>(j);
                            break;
                        }
                    }
                }
                s.mappedRevision = m_skeletonRevision;
            }
            bool common = false;
            for (u32 i = 0; i < n; ++i) {
                const u16 j = s.jointMap[i];
                if (j < parent->model.size()) {
                    s.model[i] = parent->model[j];
                    common = true;
                } else {
                    const auto& pose = s.pose[i];
                    const auto local = float3x4::trs(pose.translation, pose.rotation, pose.scale);
                    const u16 p = skel.joints()[i].parent;
                    s.model[i] = p < i ? s.model[p] * local : local;
                }
            }
            valid &= common;
            matched = true;
            s.world = target;
            animation::computePalette(skel, float3x4::identity(), s.model.span(), s.palette.span());
            s.bounds = animation::jointBounds(s.world, s.model.span(), s.radius);
        }
        link.linked = matched && valid;
    }
}
} // namespace te::renderer
