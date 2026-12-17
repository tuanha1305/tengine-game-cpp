#include <doctest/doctest.h>
#include <te/core/cvar.h>
#include <te/core/hash.h>
#include <te/core/string_id.h>
#include <te/core/time.h>

#include <cstring>

using namespace te;

namespace {
CVarInt g_testInt("test.int", 42, "int test", CVar_None);
CVarFloat g_testFloat("test.float", 1.5f, "float test");
CVarBool g_testBool("test.bool", true, "bool test");
CVarInt g_testRo("test.ro", 7, "readonly", CVar_ReadOnly);
} // namespace

TEST_CASE("hash: fnv1a constexpr & StringId") {
    static_assert(fnv1a64("abc") == fnv1a64("abc", 3));
    static_assert(fnv1a64("abc") != fnv1a64("abd"));
    constexpr StringId a = TE_SID("player.hp");
    const StringId b = "player.hp"_sid;
    CHECK(a == b);
    const StringId c = StringId::fromString("player.hp");
    CHECK(c == a);
    CHECK(std::strcmp(c.debugString(), "player.hp") == 0);
    CHECK(std::strncmp(StringId(12345).debugString(), "<sid:", 5) == 0);
}

TEST_CASE("cvar: registry, set from string, readonly") {
    CHECK(CVarRegistry::find("test.int") == &g_testInt);
    CHECK(g_testInt.get() == 42);
    CHECK(CVarRegistry::set("test.int", "100"));
    CHECK(g_testInt.get() == 100);
    CHECK_FALSE(CVarRegistry::set("test.int", "abc"));
    CHECK(CVarRegistry::set("test.float", "2.25"));
    CHECK(g_testFloat.get() == doctest::Approx(2.25f));
    CHECK(CVarRegistry::set("test.bool", "off"));
    CHECK_FALSE(g_testBool.get());
    CHECK_FALSE(CVarRegistry::set("test.ro", "1"));
    CHECK(g_testRo.get() == 7);
    CHECK_FALSE(CVarRegistry::set("khong.ton.tai", "1"));
    char buf[32];
    g_testFloat.toString(buf, sizeof(buf));
    CHECK(std::strcmp(buf, "2.25") == 0);
    u32 n = 0;
    CVarRegistry::forEach([&](CVar&) { ++n; });
    CHECK(n == CVarRegistry::count());
    CHECK(n >= 4);
}

TEST_CASE("time: monotonic & FrameClock fixed steps") {
    const u64 a = nowNs();
    const u64 b = nowNs();
    CHECK(b >= a);
    FrameClock clock;
    clock.fixedStep = 0.05f;
    clock.start();
    clock.lastNs = nowNs() - 120'000'000ull; // gia lap 120 ms troi qua
    const u32 steps = clock.tick();
    CHECK(steps == 2);
    CHECK(clock.alpha == doctest::Approx(0.4f).epsilon(0.05));
    clock.lastNs = nowNs() - 5'000'000'000ull; // 5 s -> clamp maxDelta 0.25
    CHECK(clock.tick() <= 6);
}
