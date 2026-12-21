#pragma once
#include <te/animation/skeleton.h>
#include <te/resource/character.h>

namespace te::animation {

using resource::character::State;
using resource::character::Cue;
using resource::character::Motion;
using resource::character::Graph;
using resource::character::Marker;
using resource::character::kMaxMarkers;
using resource::character::kStates;

// Sample locomotion at a shared phase, then apply the action on top.
struct PosePlan {
    // Keep the bounded graph resident while playing, including during interrupts.
    resource::AssetId prefetch[kStates]{};
    resource::AssetId base = 0, next = 0, action = 0;
    u64 maskRoot = 0;
    f32 phase = 0, mix = 0, actionPhase = 0, weight = 0;
    bool additive = false, extractRoot = false;
    u32 serial = 0;
    f32 crossfade = 0;
    resource::AssetId motionClip = 0;
    f32 motionFrom = 0, motionTo = 0;
    bool motionLoop = false;
};
using CueSink = void (*)(void*, State, const Marker&);

// One clock per actor, independent of render visibility and animation LOD.
// Graph is immutable, passed in each tick so that assets can be reloaded.
class Controller {
public:
    TE_API bool play(const Graph& graph, State action, bool interrupt = false) noexcept;
    TE_API PosePlan tick(const Graph& graph, f32 dt, f32 speed, CueSink sink = nullptr, void* user = nullptr) noexcept;
    State state() const noexcept { return m_action == State::Count ? m_base : m_action; }
    void reset() noexcept { *this = Controller{}; }
    f32 playbackRate = 1;
private:
    State m_action = State::Count, m_base = State::Idle;
    f32 m_phase = 0, m_actionPhase = 0;
    bool m_first = true, m_enter = true;
    u32 m_serial = 0;
    f32 m_crossfade = 0;
};

// Select a subtree using the parent's already computed weight. Unknown root -> empty mask.
TE_API bool subtreeMask(const resource::SkeletonView& skel, u64 root, Span<u8> mask) noexcept;
TE_API void applyLayer(Span<JointPose> pose, Span<const JointPose> layer, Span<const JointPose> reference,
                       Span<const u8> mask, f32 weight, bool additive) noexcept;
TE_API float3 rootDelta(const resource::AnimationView& clip, Span<const u16> trackMap, u16 joint,
                        f32 from, f32 to, bool loop) noexcept;
} // namespace te::animation
