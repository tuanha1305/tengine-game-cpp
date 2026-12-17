#include <doctest/doctest.h>
#include <te/core/containers/slot_map.h>
#include <te/core/containers/vector.h>

using namespace te;

namespace {
struct Tracked {
    static inline int alive = 0;
    int v;
    explicit Tracked(int x = 0) : v(x) { ++alive; }
    Tracked(const Tracked& o) : v(o.v) { ++alive; }
    Tracked(Tracked&& o) noexcept : v(o.v) { ++alive; }
    Tracked& operator=(const Tracked&) = default;
    Tracked& operator=(Tracked&&) noexcept = default;
    ~Tracked() { --alive; }
};
} // namespace

TEST_CASE("Vector<int>: push/grow/erase") {
    Vector<int> v;
    for (int i = 0; i < 100; ++i) {
        v.pushBack(i);
    }
    CHECK(v.size() == 100);
    CHECK(v[57] == 57);
    v.eraseSwap(0);
    CHECK(v[0] == 99);
    CHECK(v.size() == 99);
    v.erase(0);
    CHECK(v[0] == 1);
    v.resize(5);
    CHECK(v.size() == 5);
    v.resize(10, 7);
    CHECK(v[9] == 7);
    Vector<int> c = v.clone();
    CHECK(c.size() == v.size());
    Vector<int> m = std::move(c);
    CHECK(m.size() == 10);
    CHECK(c.size() == 0);
}

TEST_CASE("Vector<Tracked>: khong ro ri object") {
    {
        Vector<Tracked> v;
        for (int i = 0; i < 37; ++i) {
            v.emplaceBack(i);
        }
        CHECK(Tracked::alive == 37);
        v.popBack();
        v.eraseSwap(3);
        CHECK(Tracked::alive == 35);
        v.clear();
        CHECK(Tracked::alive == 0);
        v.emplaceBack(1);
    }
    CHECK(Tracked::alive == 0);
}

TEST_CASE("Vector: frame arena allocator") {
    LinearAllocator arena(systemAllocator(), 64 * 1024);
    Vector<u32> v(arena, MemTag::Renderer);
    for (u32 i = 0; i < 1000; ++i) {
        v.pushBack(i);
    }
    CHECK(v[999] == 999);
    CHECK(arena.used() > 0);
}

TEST_CASE("Handle: pack/unpack") {
    struct Tag {};
    auto h = Handle<Tag>::make(12345, 7);
    CHECK(h.index() == 12345);
    CHECK(h.generation() == 7);
    CHECK(h.isValid());
    CHECK_FALSE(Handle<Tag>::invalid().isValid());
}

TEST_CASE("SlotMap: insert/get/erase/stale handle") {
    SlotMap<Tracked> sm;
    auto a = sm.emplace(1);
    auto b = sm.emplace(2);
    REQUIRE(sm.get(a));
    CHECK(sm.get(a)->v == 1);
    CHECK(sm.size() == 2);
    CHECK(sm.erase(a));
    CHECK(sm.get(a) == nullptr);
    CHECK_FALSE(sm.erase(a));
    auto c = sm.emplace(3); // tai su dung slot cua a voi generation moi
    CHECK(c.index() == a.index());
    CHECK(c.generation() != a.generation());
    CHECK(sm.get(a) == nullptr); // handle cu khong tro vao object moi
    CHECK(sm.get(c)->v == 3);
    int sum = 0;
    sm.forEach([&](SlotMap<Tracked>::HandleType, Tracked& t) { sum += t.v; });
    CHECK(sum == 5);
    TE_UNUSED(b);
    sm.clear();
    CHECK(Tracked::alive == 0);
}
