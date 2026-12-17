#include <doctest/doctest.h>
#include <te/platform/touch.h>

#include <cmath>

using namespace te;
using namespace te::platform;

namespace {
TouchEvent ev(i32 id, TouchPhase ph, f32 x, f32 y) {
    TouchEvent e;
    e.id = id;
    e.phase = ph;
    e.x = x;
    e.y = y;
    return e;
}
} // namespace

TEST_CASE("platform: cu chi cham - keo 1 ngon, pinch/pan 2 ngon, cham don/doi") {
    TouchGesture g;
    SUBCASE("keo 1 ngon -> drag, khong tap") {
        g.feed(ev(0, TouchPhase::Down, 100, 100), 0.0);
        g.feed(ev(0, TouchPhase::Move, 130, 110), 0.05);
        g.feed(ev(0, TouchPhase::Move, 160, 90), 0.10);
        TouchGestureFrame f = g.take(0.10);
        CHECK(f.fingers == 1);
        CHECK(f.dragDx == doctest::Approx(60.0f));
        CHECK(f.dragDy == doctest::Approx(-10.0f));
        CHECK(f.taps == 0);
        g.feed(ev(0, TouchPhase::Up, 160, 90), 0.15);
        f = g.take(0.6);
        CHECK(f.fingers == 0);
        CHECK(f.taps == 0); // da keo xa hon tapSlop
        CHECK(f.dragDx == 0.0f);
    }
    SUBCASE("cham don: bao sau khi het cua so cham doi") {
        g.feed(ev(0, TouchPhase::Down, 100, 100), 0.0);
        g.feed(ev(0, TouchPhase::Move, 105, 102), 0.05);
        g.feed(ev(0, TouchPhase::Up, 105, 102), 0.10);
        CHECK(g.take(0.20).taps == 0); // con trong cua so
        CHECK(g.take(0.50).taps == 1);
        CHECK(g.take(0.60).taps == 0);
    }
    SUBCASE("cham doi") {
        g.feed(ev(0, TouchPhase::Down, 100, 100), 0.0);
        g.feed(ev(0, TouchPhase::Up, 100, 100), 0.08);
        CHECK(g.take(0.10).taps == 0);
        g.feed(ev(0, TouchPhase::Down, 110, 95), 0.25);
        g.feed(ev(0, TouchPhase::Up, 110, 95), 0.30);
        CHECK(g.take(0.30).taps == 2);
        CHECK(g.take(1.0).taps == 0); // khong bao them cham don
    }
    SUBCASE("cham lau khong phai tap") {
        g.feed(ev(0, TouchPhase::Down, 100, 100), 0.0);
        g.feed(ev(0, TouchPhase::Up, 100, 100), 0.5);
        CHECK(g.take(1.0).taps == 0);
    }
    SUBCASE("2 ngon: pinch mo ra + pan, khong drag, khong tap") {
        g.feed(ev(0, TouchPhase::Down, 100, 100), 0.0);
        g.feed(ev(1, TouchPhase::Down, 200, 100), 0.02);
        CHECK(g.fingerCount() == 2);
        g.feed(ev(1, TouchPhase::Move, 300, 100), 0.05); // khoang cach 100 -> 200, tam 150 -> 200
        TouchGestureFrame f = g.take(0.05);
        CHECK(f.fingers == 2);
        CHECK(f.pinch == doctest::Approx(std::log(2.0f)));
        CHECK(f.panDx == doctest::Approx(50.0f));
        CHECK(f.dragDx == 0.0f);
        g.feed(ev(0, TouchPhase::Move, 100, 140), 0.08); // khoang cach 200 -> sqrt(200^2+40^2), tam y 100 -> 120
        g.feed(ev(1, TouchPhase::Move, 300, 140), 0.09); // ve lai khoang cach 200, tam y -> 140
        f = g.take(0.09);
        CHECK(f.panDy == doctest::Approx(40.0f));
        CHECK(f.pinch == doctest::Approx(0.0f).epsilon(1e-4));
        g.feed(ev(0, TouchPhase::Up, 100, 140), 0.10);
        g.feed(ev(1, TouchPhase::Up, 300, 140), 0.11);
        CHECK(g.take(1.0).taps == 0);
        // ngon con lai sau khi nha 1 ngon -> keo 1 ngon
        g.feed(ev(0, TouchPhase::Down, 0, 0), 2.0);
        g.feed(ev(1, TouchPhase::Down, 50, 0), 2.0);
        g.feed(ev(0, TouchPhase::Up, 0, 0), 2.1);
        g.feed(ev(1, TouchPhase::Move, 80, 0), 2.2);
        f = g.take(2.2);
        CHECK(f.dragDx == doctest::Approx(30.0f));
        CHECK(f.fingers == 1);
    }
    SUBCASE("cancel bo het") {
        g.feed(ev(0, TouchPhase::Down, 100, 100), 0.0);
        g.feed(ev(0, TouchPhase::Cancel, 100, 100), 0.05);
        CHECK(g.fingerCount() == 0);
        CHECK(g.take(1.0).taps == 0);
    }
}
