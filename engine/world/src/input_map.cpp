#include <te/world/input_map.h>

#include <te/core/log.h>
#include <te/core/math/math.h>

namespace te::world {

using platform::KeyCode;

void InputMap::add(const InputBinding& b) {
    if (b.action >= kMaxActions) {
        TE_LOG_WARN("world", "InputMap: action %u >= %u -> bo", b.action, kMaxActions);
        return;
    }
    m_bindings.pushBack(b);
}

void InputMap::bindKey(u16 action, KeyCode key, f32 scale) {
    InputBinding b;
    b.action = action;
    b.source = InputSource::Key;
    b.key = key;
    b.scale = scale;
    add(b);
}

void InputMap::bindKeyAxis(u16 action, KeyCode negative, KeyCode positive, f32 scale) {
    InputBinding b;
    b.action = action;
    b.source = InputSource::KeyAxis;
    b.key = positive;
    b.keyNeg = negative;
    b.scale = scale;
    add(b);
}

void InputMap::bindMouseAxis(u16 action, InputSource axis, f32 scale, i8 requireButton) {
    if (axis != InputSource::MouseX && axis != InputSource::MouseY && axis != InputSource::MouseWheel) {
        TE_LOG_WARN("world", "InputMap: bindMouseAxis can MouseX/MouseY/MouseWheel");
        return;
    }
    InputBinding b;
    b.action = action;
    b.source = axis;
    b.scale = scale;
    b.button = requireButton;
    add(b);
}

void InputMap::bindMouseButton(u16 action, u8 button) {
    InputBinding b;
    b.action = action;
    b.source = InputSource::MouseButton;
    b.button = static_cast<i8>(button < 3 ? button : 0);
    add(b);
}

void InputMap::bindMouseClick(u16 action, u8 button, f32 clickSlop) {
    InputBinding b;
    b.action = action;
    b.source = InputSource::MouseClick;
    b.button = static_cast<i8>(button < 3 ? button : 0);
    b.scale = clickSlop;
    add(b);
}

void InputMap::bindTouch(u16 action, InputSource source, f32 scale) {
    if (source < InputSource::TouchDragX) {
        TE_LOG_WARN("world", "InputMap: bindTouch can nguon Touch*");
        return;
    }
    InputBinding b;
    b.action = action;
    b.source = source;
    b.scale = scale;
    add(b);
}

void InputMap::clear() {
    m_bindings.clear();
    for (ActionState& s : m_state) s = ActionState{};
}

void InputMap::update(const platform::InputState* keys, const platform::TouchGestureFrame* touch, f32 screenW,
                      f32 screenH) {
    for (ActionState& s : m_state) {
        s.value = 0.0f;
        s.down = false;
        s.pressed = false;
    }
    const f32 w = screenW > 0.0f ? screenW : 1.0f;
    const f32 h = screenH > 0.0f ? screenH : 1.0f;
    auto keyDown = [&](KeyCode k) { return keys && k != KeyCode::Unknown && keys->keyDown[static_cast<usize>(k)]; };
    auto keyPressed = [&](KeyCode k) { return keys && k != KeyCode::Unknown && keys->keyPressed[static_cast<usize>(k)]; };
    // chuot: nut "pressed" = xuong frame nay (InputState khong co canh len -> theo doi tai day)
    bool mousePressed[3] = {false, false, false}, mouseClicked[3] = {false, false, false};
    for (int i = 0; i < 3; ++i) {
        const bool d = keys && keys->mouseDown[i];
        mousePressed[i] = d && !m_mouseWas[i];
        if (mousePressed[i]) m_mouseMoved[i] = 0.0f;
        if (d && keys) m_mouseMoved[i] += te::abs(keys->mouseDx) + te::abs(keys->mouseDy);
        mouseClicked[i] = !d && m_mouseWas[i]; // nha nut frame nay (slop kiem tra theo binding)
        m_mouseWas[i] = d;
    }
    for (usize i = 0; i < m_bindings.size(); ++i) {
        const InputBinding& b = m_bindings[i];
        ActionState& s = m_state[b.action];
        switch (b.source) {
        case InputSource::Key:
            if (keyDown(b.key)) {
                s.value += b.scale;
                s.down = true;
            }
            if (keyPressed(b.key)) s.pressed = true;
            break;
        case InputSource::KeyAxis: {
            const f32 v = (keyDown(b.key) ? b.scale : 0.0f) - (keyDown(b.keyNeg) ? b.scale : 0.0f);
            s.value += v;
            if (v != 0.0f) s.down = true;
            if (keyPressed(b.key) || keyPressed(b.keyNeg)) s.pressed = true;
            break;
        }
        case InputSource::MouseX:
        case InputSource::MouseY:
        case InputSource::MouseWheel: {
            if (!keys) break;
            if (b.button >= 0 && !keys->mouseDown[b.button]) break;
            const f32 raw = b.source == InputSource::MouseX ? keys->mouseDx
                            : b.source == InputSource::MouseY ? keys->mouseDy
                                                              : keys->wheel;
            s.value += raw * b.scale;
            break;
        }
        case InputSource::MouseButton:
            if (keys && b.button >= 0 && keys->mouseDown[b.button]) s.down = true;
            if (b.button >= 0 && mousePressed[b.button]) s.pressed = true;
            break;
        case InputSource::MouseClick:
            if (keys && b.button >= 0 && mouseClicked[b.button] && m_mouseMoved[b.button] <= b.scale) {
                s.pressed = s.down = true;
                s.x = keys->mouseX;
                s.y = keys->mouseY;
            }
            break;
        case InputSource::TouchDragX: if (touch) s.value += touch->dragDx / w * b.scale; break;
        case InputSource::TouchDragY: if (touch) s.value += touch->dragDy / h * b.scale; break;
        case InputSource::TouchPanX: if (touch) s.value += touch->panDx / w * b.scale; break;
        case InputSource::TouchPanY: if (touch) s.value += touch->panDy / h * b.scale; break;
        case InputSource::TouchPinch: if (touch) s.value += touch->pinch * b.scale; break;
        case InputSource::TouchTap:
        case InputSource::TouchDoubleTap:
            if (touch && touch->taps == (b.source == InputSource::TouchTap ? 1u : 2u)) {
                s.pressed = s.down = true;
                s.x = touch->tapX;
                s.y = touch->tapY;
            }
            break;
        }
    }
}

} // namespace te::world
