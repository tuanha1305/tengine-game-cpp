#include <te/platform/touch.h>

#include <cmath>

namespace te::platform {

i32 TouchGesture::find(i32 id) const noexcept {
    for (u32 i = 0; i < m_count; ++i) {
        if (m_p[i].id == id) {
            return static_cast<i32>(i);
        }
    }
    return -1;
}

void TouchGesture::reset() {
    m_count = 0;
    m_maxFingers = 0;
    m_maxMove = 0.0f;
    m_pendingTap = false;
    m_acc = TouchGestureFrame{};
}

void TouchGesture::feed(Span<const TouchEvent> events, f64 timeSec) {
    for (usize i = 0; i < events.size(); ++i) {
        feed(events[i], timeSec);
    }
}

void TouchGesture::feed(const TouchEvent& e, f64 timeSec) {
    switch (e.phase) {
    case TouchPhase::Down: {
        if (find(e.id) >= 0 || m_count >= kMaxPointers) {
            return;
        }
        Pointer& p = m_p[m_count++];
        p.id = e.id;
        p.x = p.startX = e.x;
        p.y = p.startY = e.y;
        if (m_count == 1) {
            m_maxFingers = 1;
            m_maxMove = 0.0f;
            m_firstDown = timeSec;
        } else if (m_count > m_maxFingers) {
            m_maxFingers = m_count;
        }
        break;
    }
    case TouchPhase::Move: {
        const i32 idx = find(e.id);
        if (idx < 0) {
            return;
        }
        Pointer& p = m_p[idx];
        const f32 dx = e.x - p.x, dy = e.y - p.y;
        if (m_count == 1) {
            m_acc.dragDx += dx;
            m_acc.dragDy += dy;
        } else if (m_count == 2) {
            const Pointer& o = m_p[idx == 0 ? 1 : 0];
            const f32 oldCx = (p.x + o.x) * 0.5f, oldCy = (p.y + o.y) * 0.5f;
            const f32 newCx = (e.x + o.x) * 0.5f, newCy = (e.y + o.y) * 0.5f;
            m_acc.panDx += newCx - oldCx;
            m_acc.panDy += newCy - oldCy;
            const f32 oldD = std::sqrt((p.x - o.x) * (p.x - o.x) + (p.y - o.y) * (p.y - o.y));
            const f32 newD = std::sqrt((e.x - o.x) * (e.x - o.x) + (e.y - o.y) * (e.y - o.y));
            if (oldD > 1.0f && newD > 1.0f) {
                m_acc.pinch += std::log(newD / oldD);
            }
        }
        p.x = e.x;
        p.y = e.y;
        const f32 mx = e.x - p.startX, my = e.y - p.startY;
        const f32 move = std::sqrt(mx * mx + my * my);
        if (move > m_maxMove) {
            m_maxMove = move;
        }
        break;
    }
    case TouchPhase::Up: {
        const i32 idx = find(e.id);
        if (idx < 0) {
            return;
        }
        m_p[idx] = m_p[m_count - 1];
        --m_count;
        if (m_count == 0 && m_maxFingers == 1 && m_maxMove <= m_cfg.tapSlop &&
            timeSec - m_firstDown <= static_cast<f64>(m_cfg.tapMaxSec)) {
            const f32 tx = e.x - m_tapX, ty = e.y - m_tapY;
            if (m_pendingTap && timeSec - m_pendingTapTime <= static_cast<f64>(m_cfg.doubleTapSec) &&
                std::sqrt(tx * tx + ty * ty) <= m_cfg.tapSlop * 2.0f) {
                m_acc.taps = 2;
                m_acc.tapX = e.x;
                m_acc.tapY = e.y;
                m_pendingTap = false;
            } else {
                m_pendingTap = true;
                m_pendingTapTime = timeSec;
                m_tapX = e.x;
                m_tapY = e.y;
            }
        }
        break;
    }
    case TouchPhase::Cancel:
        m_count = 0;
        m_maxFingers = 0;
        break;
    }
}

TouchGestureFrame TouchGesture::take(f64 timeSec) {
    if (m_pendingTap && timeSec - m_pendingTapTime > static_cast<f64>(m_cfg.doubleTapSec)) {
        m_pendingTap = false;
        if (m_acc.taps == 0) {
            m_acc.taps = 1;
            m_acc.tapX = m_tapX;
            m_acc.tapY = m_tapY;
        }
    }
    m_acc.fingers = m_count;
    const TouchGestureFrame out = m_acc;
    m_acc = TouchGestureFrame{};
    return out;
}

} // namespace te::platform
