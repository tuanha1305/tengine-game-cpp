#pragma once
// Input mapping: hanh dong (id do game dat, < kMaxActions) <- phim / truc chuot / nut chuot / cu chi cham. Moi frame
// update(InputState*, TouchGestureFrame*) gop moi binding -> ActionState (truc cong don, down, pressed). Game/UI doc
// theo hanh dong, khong doc phim truc tiep -> cung code chay desktop (SDL) va Android (TouchGesture).
#include <te/core/containers/vector.h>
#include <te/platform/input.h>
#include <te/platform/touch.h>

namespace te::world {

enum class InputSource : u8 {
    Key = 0,     // keyDown -> value += scale; keyPressed -> pressed
    KeyAxis,     // keyNeg -> -scale, key -> +scale
    MouseX,      // mouseDx * scale (requireButton: chi khi nut chuot do dang giu)
    MouseY,      // mouseDy * scale
    MouseWheel,  // wheel * scale
    MouseButton, // down/pressed theo nut
    MouseClick,  // nut xuong roi nha, di chuyen <= clickSlop px -> pressed + x/y (khong lan voi keo)
    TouchDragX,  // 1 ngon keo: dx / be rong man hinh * scale
    TouchDragY,
    TouchPanX, // 2 ngon keo: dx / be rong * scale
    TouchPanY,
    TouchPinch,     // ln ty le * scale (> 0 mo ra)
    TouchTap,       // cham don -> pressed + x/y
    TouchDoubleTap, // cham doi -> pressed
};

struct InputBinding {
    u16 action = 0;
    InputSource source = InputSource::Key;
    platform::KeyCode key = platform::KeyCode::Unknown;
    platform::KeyCode keyNeg = platform::KeyCode::Unknown;
    i8 button = -1; // MouseButton: nut; MouseX/Y: nut phai giu (-1 = khong can)
    f32 scale = 1.0f;
};

struct ActionState {
    f32 value = 0.0f;     // truc cong don trong frame
    bool down = false;    // dang giu (phim/nut)
    bool pressed = false; // vua nhan trong frame (phim/nut/cham)
    f32 x = 0.0f, y = 0.0f; // vi tri con tro (px) khi pressed tu MouseClick/TouchTap
};

class InputMap {
public:
    static constexpr u16 kMaxActions = 64;

    TE_API void bindKey(u16 action, platform::KeyCode key, f32 scale = 1.0f);
    TE_API void bindKeyAxis(u16 action, platform::KeyCode negative, platform::KeyCode positive, f32 scale = 1.0f);
    // axis = MouseX / MouseY / MouseWheel.
    TE_API void bindMouseAxis(u16 action, InputSource axis, f32 scale, i8 requireButton = -1);
    TE_API void bindMouseButton(u16 action, u8 button);
    // Click = xuong + nha cung nut, con tro di <= clickSlop px (keo xoay camera khong thanh click).
    TE_API void bindMouseClick(u16 action, u8 button, f32 clickSlop = 6.0f);
    // source = TouchDragX/Y, TouchPanX/Y, TouchPinch, TouchTap, TouchDoubleTap.
    TE_API void bindTouch(u16 action, InputSource source, f32 scale = 1.0f);
    TE_API void clear();
    usize bindingCount() const noexcept { return m_bindings.size(); }

    // Gop input cua frame (con tro null = nguon khong co). screenW/H de chuan hoa cu chi cham (px).
    TE_API void update(const platform::InputState* keys, const platform::TouchGestureFrame* touch, f32 screenW,
                       f32 screenH);
    f32 axis(u16 action) const noexcept { return action < kMaxActions ? m_state[action].value : 0.0f; }
    bool down(u16 action) const noexcept { return action < kMaxActions && m_state[action].down; }
    bool pressed(u16 action) const noexcept { return action < kMaxActions && m_state[action].pressed; }
    const ActionState& state(u16 action) const noexcept { return m_state[action < kMaxActions ? action : 0]; }

private:
    void add(const InputBinding& b);
    Vector<InputBinding> m_bindings;
    ActionState m_state[kMaxActions];
    bool m_mouseWas[3] = {false, false, false};
    f32 m_mouseMoved[3] = {0.0f, 0.0f, 0.0f}; // px di chuyen tu luc nut xuong
};

} // namespace te::world
