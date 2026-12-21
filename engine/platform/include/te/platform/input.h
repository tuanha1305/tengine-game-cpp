#pragma once
// Trang thai input ban phim/chuot cua 1 frame (host desktop SDL3 dien; test/Android co the dien tay). Khong phu thuoc SDL
// de world::InputMap dung duoc tren moi nen. Cham man hinh: te/platform/touch.h.
#include <te/core/types.h>

namespace te::platform {

enum class KeyCode : u16 {
    Unknown = 0, Escape, Space, Enter, Tab, Left, Right, Up, Down, W, A, S, D, Q, E, F1, F2, F3, F4, F5,
    Num1, Num2, Num3, Num4, Backspace, F6, F7, F8, F9, Count
};

struct InputState {
    bool keyDown[static_cast<usize>(KeyCode::Count)] = {};
    bool keyPressed[static_cast<usize>(KeyCode::Count)] = {}; // trong frame nay
    f32 mouseX = 0, mouseY = 0, mouseDx = 0, mouseDy = 0, wheel = 0;
    bool mouseDown[3] = {};
    bool quitRequested = false;
    bool resized = false;
    bool minimized = false;
    char text[32] = {}; // chu go trong frame nay (UTF-8, khi Window::setTextInput(true)); rong = khong co
};

} // namespace te::platform
