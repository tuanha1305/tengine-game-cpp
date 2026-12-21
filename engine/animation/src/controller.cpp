#include <te/animation/controller.h>
#include <cmath>

namespace te::animation {
namespace {
f32 rate(const Motion& m) {
    return m.duration > 0 ? m.speed / m.duration : 0;
}
void emit(const Motion& m, State state, f32 start, f32 end, bool first, CueSink sink, void* user) {
    if (!sink || !m.markerCount || end < start) return;
    // Do not replay an unbounded backlog after backgrounding the app.
    for (int loop = 0; loop < 8 && static_cast<f32>(loop) <= end; ++loop) {
        for (u32 i = 0; i < m.markerCount && i < kMaxMarkers; ++i) {
            const Marker& marker = m.markers[i];
            const f32 time = static_cast<f32>(loop) + marker.phase;
            if ((time > start || (first && time == start)) && time <= end)
                sink(user, state, marker);
        }
        if (state >= State::Attack && !m.loop) break;
    }
}
}

bool Controller::play(const Graph& graph, State action, bool interrupt) noexcept {
    if (action < State::Attack || action >= State::Count || !graph.get(action).clip || m_action == State::Death)
        return false;
    if (!interrupt && m_action != State::Count && action != State::Death && action != State::Hit) return false;
    m_crossfade = graph.get(action).fade;
    m_action = action;
    m_actionPhase = 0;
    m_enter = true;
    ++m_serial;
    return true;
}

PosePlan Controller::tick(const Graph& graph, f32 dt, f32 speed, CueSink sink, void* user) noexcept {
    PosePlan p;
    for (u32 i = 0; i < kStates; ++i) p.prefetch[i] = graph.motions[i].clip;
    const f32 step = dt > 0 && playbackRate > 0 ? dt * playbackRate : 0;
    const f32 walk = max(0.001f, graph.walkSpeed);
    const f32 run = max(walk + 0.001f, graph.runSpeed);
    const bool hasWalk = graph.get(State::Walk).clip != 0;
    const bool hasRun = graph.get(State::Run).clip != 0;
    const bool fast = hasWalk && hasRun && speed > walk;
    const State a = fast ? State::Walk : State::Idle;
    const State b = fast || (!hasWalk && hasRun) ? State::Run : hasWalk ? State::Walk : State::Idle;
    const f32 threshold = hasWalk ? walk : run;
    p.mix = clamp(fast ? (speed - walk) / (run - walk) : speed / threshold, 0.0f, 1.0f);
    const Motion& ma = graph.get(a);
    const Motion& mb = graph.get(b);
    p.base = ma.clip ? ma.clip : graph.get(State::Idle).clip;
    p.next = mb.clip ? mb.clip : p.base;
    const f32 end = m_phase + step * (rate(ma) * (1 - p.mix) + rate(mb) * p.mix);
    m_base = p.mix < 0.5f ? a : b;
    if (m_action == State::Count || graph.get(m_action).maskRoot)
        emit(graph.get(m_base), m_base, m_phase, end, m_first, sink, user);
    m_first = false;
    p.phase = m_phase = wrapTime(end, 1.0f, true);
    if (m_action != State::Count) {
        const Motion& action = graph.get(m_action);
        const bool looping = action.loop && m_action != State::Death;
        f32 until = m_actionPhase + step * rate(action);
        if (!looping) until = min(until, 1.0f);
        if (action.rootMotion) {
            p.motionClip = action.clip;
            p.motionFrom = m_actionPhase;
            p.motionTo = until;
            p.motionLoop = looping;
        }
        emit(action, m_action, m_actionPhase, until, m_enter, sink, user);
        m_enter = false;
        m_actionPhase = looping ? wrapTime(until, 1.0f, true) : until;
        if (!action.clip || (!looping && until >= 1 && m_action != State::Death)) {
            m_crossfade = action.fade;
            m_action = State::Count;
            ++m_serial;
        } else {
            p.action = action.clip;
            p.actionPhase = m_actionPhase;
            p.maskRoot = action.maskRoot;
            p.additive = action.additive;
            p.extractRoot = action.rootMotion;
            p.weight = 1;
        }
    }
    p.serial = m_serial;
    p.crossfade = m_crossfade;
    return p;
}

bool subtreeMask(const resource::SkeletonView& skel, u64 root, Span<u8> mask) noexcept {
    if (!skel.valid() || mask.size() != skel.jointCount()) return false;
    bool found = false;
    const auto joints = skel.joints();
    for (usize i = 0; i < mask.size(); ++i) {
        const auto& j = joints[i];
        mask[i] = !root || j.nameHash == root || (j.parent < i && mask[j.parent]);
        found |= mask[i] != 0;
    }
    return found;
}

void applyLayer(Span<JointPose> pose, Span<const JointPose> layer, Span<const JointPose> reference,
                Span<const u8> mask, f32 weight, bool additive) noexcept {
    if (pose.size() != layer.size() || mask.size() != pose.size() || (additive && reference.size() != pose.size())) return;
    weight = clamp(weight, 0.0f, 1.0f);
    for (usize i = 0; i < pose.size(); ++i) {
        if (!mask[i]) continue;
        JointPose& dst = pose[i];
        JointPose target = layer[i];
        if (additive) {
            const JointPose& ref = reference[i];
            target.translation = dst.translation + (target.translation - ref.translation);
            target.rotation = dst.rotation * (conjugate(ref.rotation) * target.rotation);
            target.scale = dst.scale + (target.scale - ref.scale);
        }
        dst.translation = lerp(dst.translation, target.translation, weight);
        dst.rotation = nlerp(dst.rotation, target.rotation, weight);
        dst.scale = lerp(dst.scale, target.scale, weight);
    }
}

float3 rootDelta(const resource::AnimationView& clip, Span<const u16> trackMap, u16 joint,
                 f32 from, f32 to, bool loop) noexcept {
    if (!clip.valid() || clip.header->duration <= 0 || joint == resource::kSkeletonNoParent) return {};
    const auto tracks = clip.tracks();
    const f32 duration = clip.header->duration;
    for (usize i = 0; i < tracks.size() && i < trackMap.size(); ++i) {
        const auto& tr = tracks[i];
        if (trackMap[i] != joint || !(tr.flags & resource::AnimTrack_Translation)) continue;
        auto sample = [&](f32 t) {
            const u32 last = clip.header->frameCount - 1;
            const f32 x = min(t * clip.header->frameRate, static_cast<f32>(last));
            const u32 f = static_cast<u32>(x);
            return lerp(clip.translation(tr, f), clip.translation(tr, min(f + 1, last)), x - static_cast<f32>(f));
        };
        auto position = [&](f32 t) {
            const float3 total = sample(duration) - sample(0);
            return sample(wrapTime(t, duration, loop)) + total * (loop ? std::floor(t / duration) : 0.0f);
        };
        return position(to) - position(from);
    }
    return {};
}
} // namespace te::animation
