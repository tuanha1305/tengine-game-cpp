#pragma once
// Cham man hinh: su kien tho (TouchEvent, host Android/desktop cap) + nhan dien cu chi don gian (TouchGesture):
// 1 ngon keo -> drag, 2 ngon -> pinch (ln ty le khoang cach) + pan (tam 2 ngon), cham nhanh -> tap (bao sau khi het cua
// so cham doi), 2 cham lien tiep -> cham doi. Khong phu thuoc nen, test duoc tren desktop.
#include <te/core/containers/span.h>
#include <te/core/types.h>

namespace te::platform {

enum class TouchPhase : u8 { Down = 0, Move, Up, Cancel };

struct TouchEvent {
    i32 id = 0; // pointer id (on dinh suot luot cham)
    TouchPhase phase = TouchPhase::Down;
    f32 x = 0.0f, y = 0.0f; // pixel, goc tren-trai
};

struct TouchGestureConfig {
    f32 tapSlop = 24.0f;      // px: dich chuyen toi da van coi la cham
    f32 tapMaxSec = 0.30f;    // thoi gian cham toi da
    f32 doubleTapSec = 0.30f; // khoang cach 2 lan cham de thanh cham doi
};

struct TouchGestureFrame {
    u32 fingers = 0;             // so ngon dang cham luc take()
    f32 dragDx = 0.0f, dragDy = 0.0f; // 1 ngon keo (px, cong don tu lan take truoc)
    f32 panDx = 0.0f, panDy = 0.0f;   // 2 ngon: tam dich chuyen (px)
    f32 pinch = 0.0f;                 // 2 ngon: tong ln(khoang cach moi / cu); > 0 = mo ra
    u32 taps = 0;                     // 1 = cham don (sau doubleTapSec), 2 = cham doi
    f32 tapX = 0.0f, tapY = 0.0f;     // vi tri cham (px) khi taps > 0
};

class TouchGesture {
public:
    void setConfig(const TouchGestureConfig& c) noexcept { m_cfg = c; }
    const TouchGestureConfig& config() const noexcept { return m_cfg; }
    // Nap su kien theo thu tu; timeSec = dong ho don dieu (giay).
    TE_API void feed(const TouchEvent& e, f64 timeSec);
    TE_API void feed(Span<const TouchEvent> events, f64 timeSec);
    // Lay ket qua tich luy tu lan take truoc (reset). Goi moi frame de cham don duoc bao khi het cua so cham doi.
    TE_API TouchGestureFrame take(f64 timeSec);
    u32 fingerCount() const noexcept { return m_count; }
    TE_API void reset();

private:
    struct Pointer {
        i32 id = 0;
        f32 x = 0, y = 0, startX = 0, startY = 0;
    };
    static constexpr u32 kMaxPointers = 8;
    i32 find(i32 id) const noexcept;

    TouchGestureConfig m_cfg;
    Pointer m_p[kMaxPointers];
    u32 m_count = 0;
    u32 m_maxFingers = 0; // so ngon toi da trong luot cham hien tai
    f32 m_maxMove = 0.0f; // dich chuyen lon nhat (px) trong luot cham
    f64 m_firstDown = 0.0;
    bool m_pendingTap = false;
    f64 m_pendingTapTime = 0.0;
    f32 m_tapX = 0.0f, m_tapY = 0.0f;
    TouchGestureFrame m_acc;
};

} // namespace te::platform
