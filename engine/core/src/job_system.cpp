#include <te/core/assert.h>
#include <te/core/jobs/job_system.h>
#include <te/core/log.h>
#include <te/core/memory/allocator.h>

#include <new>

namespace te {

JobSystem::~JobSystem() { shutdown(); }

bool JobSystem::init(const Config& cfg) {
    TE_ASSERT(!m_running.load());
    u32 workers = cfg.workerCount;
    if (workers == 0) {
        const u32 hw = std::thread::hardware_concurrency();
        workers = hw > 2 ? hw - 2 : 1; // chua main + render
    }
    if (workers > cfg.maxWorkers) {
        workers = cfg.maxWorkers;
    }
    m_capacity = cfg.queueCapacity;
    TE_ASSERT(isPow2(m_capacity), "queueCapacity phai la luy thua 2");
    m_queue = static_cast<QueuedJob*>(
        systemAllocator().alloc(sizeof(QueuedJob) * m_capacity, alignof(QueuedJob), MemTag::Jobs));
    if (!m_queue) {
        return false;
    }
    m_head = m_tail = m_count = 0;
    m_running.store(true, std::memory_order_release);

    m_workerCount = workers;
    m_threads = static_cast<std::thread*>(
        systemAllocator().alloc(sizeof(std::thread) * workers, alignof(std::thread), MemTag::Jobs));
    for (u32 i = 0; i < workers; ++i) {
        new (m_threads + i) std::thread([this, i] { workerMain(i); });
    }
    TE_LOG_INFO("jobs", "JobSystem: %u worker, queue %u", workers, m_capacity);
    return true;
}

void JobSystem::shutdown() {
    if (!m_running.exchange(false)) {
        return;
    }
    m_cv.notify_all();
    for (u32 i = 0; i < m_workerCount; ++i) {
        if (m_threads[i].joinable()) {
            m_threads[i].join();
        }
        m_threads[i].~thread();
    }
    systemAllocator().free(m_threads, sizeof(std::thread) * m_workerCount, MemTag::Jobs);
    systemAllocator().free(m_queue, sizeof(QueuedJob) * m_capacity, MemTag::Jobs);
    m_threads = nullptr;
    m_queue = nullptr;
    m_workerCount = 0;
    TE_LOG_INFO("jobs", "JobSystem: shutdown, %llu job da chay", static_cast<unsigned long long>(m_executed.load()));
}

void JobSystem::run(JobFunc fn, void* data, JobCounter* counter, u32 index) {
    TE_ASSERT(fn != nullptr);
    if (counter) {
        counter->remaining.fetch_add(1, std::memory_order_acq_rel);
    }
    if (m_workerCount == 0 || !m_running.load(std::memory_order_acquire)) {
        execute(QueuedJob{fn, data, counter, index});
        return;
    }
    {
        std::unique_lock<std::mutex> lock(m_mutex);
        if (m_count == m_capacity) {
            // Hang doi day: chay ngay tren thread goi thay vi block/alloc.
            lock.unlock();
            execute(QueuedJob{fn, data, counter, index});
            return;
        }
        m_queue[m_tail] = QueuedJob{fn, data, counter, index};
        m_tail = (m_tail + 1) & (m_capacity - 1);
        ++m_count;
    }
    m_cv.notify_one();
}

void JobSystem::runBatch(Span<const JobDecl> jobs, JobCounter* counter) {
    for (const JobDecl& j : jobs) {
        run(j.fn, j.data, counter, j.index);
    }
}

bool JobSystem::tryPop(QueuedJob& out) {
    std::lock_guard<std::mutex> lock(m_mutex);
    if (m_count == 0) {
        return false;
    }
    out = m_queue[m_head];
    m_head = (m_head + 1) & (m_capacity - 1);
    --m_count;
    return true;
}

void JobSystem::execute(const QueuedJob& job) {
    job.fn(job.data, job.index);
    m_executed.fetch_add(1, std::memory_order_relaxed);
    if (job.counter) {
        job.counter->remaining.fetch_sub(1, std::memory_order_acq_rel);
    }
}

void JobSystem::wait(JobCounter& counter) {
    QueuedJob job;
    while (!counter.isDone()) {
        if (tryPop(job)) {
            execute(job);
        } else {
            std::this_thread::yield();
        }
    }
}

void JobSystem::workerMain(u32 workerIndex) {
    TE_UNUSED(workerIndex); // TODO: setThreadName("te_worker_N"), affinity big core (platform/)
    QueuedJob job;
    while (true) {
        {
            std::unique_lock<std::mutex> lock(m_mutex);
            m_cv.wait(lock, [this] { return m_count > 0 || !m_running.load(std::memory_order_acquire); });
            if (m_count == 0) {
                if (!m_running.load(std::memory_order_acquire)) {
                    return;
                }
                continue;
            }
            job = m_queue[m_head];
            m_head = (m_head + 1) & (m_capacity - 1);
            --m_count;
        }
        execute(job);
    }
}

} // namespace te
