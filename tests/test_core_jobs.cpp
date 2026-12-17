#include <doctest/doctest.h>
#include <te/core/containers/vector.h>
#include <te/core/jobs/job_system.h>

#include <atomic>

using namespace te;

TEST_CASE("JobSystem: run + wait") {
    JobSystem js;
    JobSystem::Config cfg;
    cfg.workerCount = 3;
    REQUIRE(js.init(cfg));
    CHECK(js.workerCount() == 3);
    std::atomic<u32> sum{0};
    JobCounter counter;
    for (u32 i = 0; i < 1000; ++i) {
        js.run([](void* d, u32 idx) { static_cast<std::atomic<u32>*>(d)->fetch_add(idx); }, &sum, &counter, i);
    }
    js.wait(counter);
    CHECK(sum.load() == 499500u);
    CHECK(js.executedJobs() >= 1000);
    js.shutdown();
}

TEST_CASE("JobSystem: parallelFor") {
    JobSystem js;
    JobSystem::Config cfg;
    cfg.workerCount = 4;
    REQUIRE(js.init(cfg));
    constexpr u32 N = 100000;
    Vector<u32> data;
    data.resize(N);
    js.parallelFor(N, 1024, [&](u32 b, u32 e) {
        for (u32 i = b; i < e; ++i) {
            data[i] = i * 2;
        }
    });
    bool ok = true;
    for (u32 i = 0; i < N; ++i) {
        ok = ok && data[i] == i * 2;
    }
    CHECK(ok);
    // grain lon hon count -> chay tren thread goi
    u32 calls = 0;
    js.parallelFor(10, 100, [&](u32 b, u32 e) {
        ++calls;
        CHECK(b == 0);
        CHECK(e == 10);
    });
    CHECK(calls == 1);
}

TEST_CASE("JobSystem: hang doi day -> chay inline, khong deadlock") {
    JobSystem js;
    JobSystem::Config cfg;
    cfg.workerCount = 1;
    cfg.queueCapacity = 16;
    REQUIRE(js.init(cfg));
    std::atomic<u32> n{0};
    JobCounter c;
    for (u32 i = 0; i < 500; ++i) {
        js.run([](void* d, u32) { static_cast<std::atomic<u32>*>(d)->fetch_add(1); }, &n, &c);
    }
    js.wait(c);
    CHECK(n.load() == 500);
}
