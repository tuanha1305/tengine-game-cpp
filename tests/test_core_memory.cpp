#include <doctest/doctest.h>
#include <te/core/memory/allocator.h>

using namespace te;

TEST_CASE("SystemAllocator: align & stats") {
    MemStats& st = memStats();
    const i64 before = st.bytes[static_cast<usize>(MemTag::Core)].load();
    void* p = systemAllocator().alloc(100, 64, MemTag::Core);
    REQUIRE(p != nullptr);
    CHECK(isAligned(reinterpret_cast<usize>(p), usize(64)));
    CHECK(st.bytes[static_cast<usize>(MemTag::Core)].load() == before + 100);
    systemAllocator().free(p, 100, MemTag::Core);
    CHECK(st.bytes[static_cast<usize>(MemTag::Core)].load() == before);
}

TEST_CASE("LinearAllocator: alloc, LIFO free, reset") {
    LinearAllocator arena(systemAllocator(), 1024);
    void* a = arena.alloc(100, 16, MemTag::Core);
    void* b = arena.alloc(200, 64, MemTag::Core);
    REQUIRE(a);
    REQUIRE(b);
    CHECK(isAligned(reinterpret_cast<usize>(b), usize(64)));
    CHECK(arena.used() >= 300);
    const usize usedBeforeB = static_cast<usize>(static_cast<u8*>(b) - static_cast<u8*>(a)) ;
    arena.free(b, 200, MemTag::Core); // block cuoi -> thu hoi
    CHECK(arena.used() == usedBeforeB);
    CHECK(arena.alloc(2000, 16, MemTag::Core) == nullptr); // het arena -> nullptr, khong grow
    arena.reset();
    CHECK(arena.used() == 0);
    CHECK(arena.peak() >= 300);
}

TEST_CASE("LinearAllocator: realloc mo rong block cuoi tai cho") {
    LinearAllocator arena(systemAllocator(), 1024);
    void* a = arena.alloc(64, 16, MemTag::Core);
    void* a2 = arena.realloc(a, 64, 128, 16, MemTag::Core);
    CHECK(a2 == a);
    CHECK(arena.used() == 128);
}

TEST_CASE("PoolAllocator: free list") {
    PoolAllocator pool(systemAllocator(), 24, 8, 4);
    void* p[4];
    for (void*& x : p) {
        x = pool.alloc(24, 8, MemTag::Core);
        REQUIRE(x != nullptr);
    }
    CHECK(pool.used() == 4);
    CHECK(pool.alloc(24, 8, MemTag::Core) == nullptr);
    pool.free(p[1], 24, MemTag::Core);
    CHECK(pool.used() == 3);
    void* q = pool.alloc(24, 8, MemTag::Core);
    CHECK(q == p[1]);
    for (void* x : p) {
        pool.free(x, 24, MemTag::Core);
    }
    CHECK(pool.used() == 0);
}

TEST_CASE("IAllocator::create/destroy") {
    struct Foo {
        int a;
        float b;
        Foo(int a_, float b_) : a(a_), b(b_) {}
    };
    Foo* f = systemAllocator().create<Foo>(MemTag::Core, 3, 2.5f);
    REQUIRE(f);
    CHECK(f->a == 3);
    systemAllocator().destroy(f, MemTag::Core);
}
