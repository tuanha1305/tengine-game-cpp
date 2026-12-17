#pragma once
// Job system: thread pool + counter. Ham job la con tro ham + context (khong std::function,
// khong cap phat). Phien ban dau dung mutex/condvar; se thay bang lock-free queue khi profile.
#include <te/core/containers/span.h>
#include <te/core/types.h>

#include <atomic>
#include <condition_variable>
#include <mutex>
#include <thread>

namespace te {

using JobFunc = void (*)(void* data, u32 index);

struct JobDecl {
    JobFunc fn = nullptr;
    void* data = nullptr;
    u32 index = 0;
};

// Dem job chua xong. wait() giup chay job trong luc cho (tranh deadlock khi worker it).
struct alignas(kCacheLineSize) JobCounter {
    std::atomic<u32> remaining{0};
    bool isDone() const noexcept { return remaining.load(std::memory_order_acquire) == 0; }
};

class JobSystem {
public:
    struct Config {
        u32 workerCount = 0;         // 0 = tu dong: hardware_concurrency - 2 (main + render), toi thieu 1
        u32 maxWorkers = 6;          // mobile big.LITTLE: khong chiem het core
        u32 queueCapacity = 4096;
    };

    JobSystem() = default;
    ~JobSystem();
    TE_NONCOPYABLE(JobSystem);
    TE_NONMOVABLE(JobSystem);

    bool init(const Config& cfg);
    void shutdown();
    bool isRunning() const noexcept { return m_running.load(std::memory_order_acquire); }
    u32 workerCount() const noexcept { return m_workerCount; }

    // Dua 1 job vao hang doi. counter (neu co) tang truoc, giam khi job xong.
    void run(JobFunc fn, void* data, JobCounter* counter = nullptr, u32 index = 0);
    void runBatch(Span<const JobDecl> jobs, JobCounter* counter);
    // Cho counter ve 0; thread goi cung tham gia chay job.
    void wait(JobCounter& counter);

    // parallelFor blocking: chia [0, count) thanh cac doan grain, goi f(begin, end) song song.
    template <typename F>
    void parallelFor(u32 count, u32 grain, F&& f) {
        if (count == 0) {
            return;
        }
        if (grain == 0) {
            grain = 1;
        }
        const u32 batches = (count + grain - 1) / grain;
        if (batches == 1 || m_workerCount == 0) {
            f(0u, count);
            return;
        }
        struct Ctx {
            F* fn;
            u32 count;
            u32 grain;
        } ctx{&f, count, grain};
        auto thunk = [](void* data, u32 index) {
            Ctx* c = static_cast<Ctx*>(data);
            const u32 b = index * c->grain;
            const u32 e = (b + c->grain < c->count) ? b + c->grain : c->count;
            (*c->fn)(b, e);
        };
        JobCounter counter;
        // Thread goi chay batch 0 sau khi day cac batch khac.
        for (u32 i = 1; i < batches; ++i) {
            run(thunk, &ctx, &counter, i);
        }
        thunk(&ctx, 0);
        wait(counter);
    }

    // Thong ke
    u64 executedJobs() const noexcept { return m_executed.load(std::memory_order_relaxed); }

private:
    struct QueuedJob {
        JobFunc fn;
        void* data;
        JobCounter* counter;
        u32 index;
    };
    bool tryPop(QueuedJob& out);
    void execute(const QueuedJob& job);
    void workerMain(u32 workerIndex);

    std::thread* m_threads = nullptr;
    QueuedJob* m_queue = nullptr; // ring buffer
    u32 m_capacity = 0;
    u32 m_head = 0; // pop
    u32 m_tail = 0; // push
    u32 m_count = 0;
    u32 m_workerCount = 0;
    std::mutex m_mutex;
    std::condition_variable m_cv;
    std::atomic<bool> m_running{false};
    std::atomic<u64> m_executed{0};
};

} // namespace te
