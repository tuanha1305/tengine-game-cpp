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

#include <te/core/containers/hash_map.h>

TEST_CASE("HashMap<u64,int>: insert/find/erase/rehash") {
    HashMap<u64, int> m;
    CHECK(m.empty());
    for (u64 i = 0; i < 1000; ++i) {
        m.insert(i * 7919u, static_cast<int>(i));
    }
    CHECK(m.size() == 1000);
    for (u64 i = 0; i < 1000; ++i) {
        const int* v = m.find(i * 7919u);
        REQUIRE(v);
        CHECK(*v == static_cast<int>(i));
    }
    CHECK(m.find(1) == nullptr);
    m.insert(0, 42); // ghi de
    CHECK(*m.find(0) == 42);
    CHECK(!m.tryInsert(0, 1));
    CHECK(m.size() == 1000);
    for (u64 i = 0; i < 500; ++i) {
        CHECK(m.erase(i * 7919u));
    }
    CHECK(!m.erase(3));
    CHECK(m.size() == 500);
    CHECK(m.find(0) == nullptr);
    CHECK(*m.find(999u * 7919u) == 999);
    // chen lai sau khi xoa (tombstone duoc tai su dung / rehash)
    for (u64 i = 0; i < 500; ++i) {
        m.insert(i * 7919u, -1);
    }
    CHECK(m.size() == 1000);
    int sum = 0;
    m.forEach([&](const u64&, int& v) { sum += v < 0 ? 1 : 0; });
    CHECK(sum == 500);
    m.getOrCreate(123456789u) = 5;
    CHECK(*m.find(123456789u) == 5);
    m.clear();
    CHECK(m.empty());
    CHECK(m.find(123456789u) == nullptr);
}

TEST_CASE("HashMap<u64,Tracked>: destructors") {
    const int before = Tracked::alive;
    {
        HashMap<u64, Tracked> m;
        for (u64 i = 0; i < 100; ++i) {
            m.insert(i, Tracked(static_cast<int>(i)));
        }
        CHECK(Tracked::alive == before + 100);
        m.erase(5);
        CHECK(Tracked::alive == before + 99);
    }
    CHECK(Tracked::alive == before);
}
