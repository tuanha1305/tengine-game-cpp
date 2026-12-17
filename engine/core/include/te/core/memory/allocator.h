#pragma once
// Allocator interface + cac allocator co ban. Moi cap phat trong engine di qua day,
// mang theo MemTag de thong ke theo he thong (docs/02 §1.4, docs/04 §2).
#include <te/core/types.h>

#include <atomic>
#include <new>
#include <utility>

namespace te {

enum class MemTag : u8 {
    General = 0,
    Core,
    Containers,
    Jobs,
    Platform,
    Rhi,
    Renderer,
    Resource,
    World,
    Animation,
    Physics,
    Vfx,
    Audio,
    Ui,
    Script,
    Net,
    Framework,
    Game,
    Count
};
TE_API const char* memTagName(MemTag tag);

struct MemStats {
    std::atomic<i64> bytes[static_cast<usize>(MemTag::Count)]{};
    std::atomic<i64> allocs[static_cast<usize>(MemTag::Count)]{};
    std::atomic<i64> totalBytes{0};
    std::atomic<i64> peakBytes{0};
};
TE_API MemStats& memStats();
TE_API void memTrack(MemTag tag, isize bytesDelta, isize allocDelta);

class IAllocator {
public:
    virtual ~IAllocator() = default;
    virtual void* alloc(usize size, usize alignment, MemTag tag) = 0;
    virtual void free(void* ptr, usize size, MemTag tag) = 0;
    // Mac dinh: alloc moi + memcpy + free. Allocator co the toi uu (LinearAllocator mo rong block cuoi).
    virtual void* realloc(void* ptr, usize oldSize, usize newSize, usize alignment, MemTag tag);

    template <typename T, typename... Args>
    T* create(MemTag tag, Args&&... args) {
        void* mem = alloc(sizeof(T), alignof(T), tag);
        return mem ? new (mem) T(std::forward<Args>(args)...) : nullptr;
    }
    template <typename T>
    void destroy(T* obj, MemTag tag) {
        if (obj) {
            obj->~T();
            free(obj, sizeof(T), tag);
        }
    }
};

// Heap he thong (aligned malloc). Se thay bang mimalloc o Phase 1.
class SystemAllocator final : public IAllocator {
public:
    void* alloc(usize size, usize alignment, MemTag tag) override;
    void free(void* ptr, usize size, MemTag tag) override;
};
TE_API SystemAllocator& systemAllocator();

// Cap phat tuyen tinh tren mot block co dinh; free la no-op; reset() moi frame.
class LinearAllocator final : public IAllocator {
public:
    LinearAllocator() = default;
    // Block so huu: cap phat tu backing.
    LinearAllocator(IAllocator& backing, usize capacity, MemTag tag = MemTag::Core);
    // Block ngoai (vd: stack buffer).
    LinearAllocator(void* buffer, usize capacity);
    ~LinearAllocator() override;
    TE_NONCOPYABLE(LinearAllocator);
    TE_NONMOVABLE(LinearAllocator);

    void* alloc(usize size, usize alignment, MemTag tag) override;
    void free(void* ptr, usize size, MemTag tag) override;
    void* realloc(void* ptr, usize oldSize, usize newSize, usize alignment, MemTag tag) override;

    void reset();
    usize used() const { return m_offset; }
    usize capacity() const { return m_capacity; }
    usize peak() const { return m_peak; }

private:
    IAllocator* m_backing = nullptr;
    u8* m_buffer = nullptr;
    usize m_capacity = 0;
    usize m_offset = 0;
    usize m_peak = 0;
    void* m_last = nullptr;
    MemTag m_tag = MemTag::Core;
};

// Pool phan tu co dinh (free list). Dung cho object nho, tao/huy nhieu.
class PoolAllocator final : public IAllocator {
public:
    PoolAllocator() = default;
    PoolAllocator(IAllocator& backing, usize elementSize, usize elementAlign, u32 capacity,
                  MemTag tag = MemTag::Core);
    ~PoolAllocator() override;
    TE_NONCOPYABLE(PoolAllocator);
    TE_NONMOVABLE(PoolAllocator);

    void* alloc(usize size, usize alignment, MemTag tag) override;
    void free(void* ptr, usize size, MemTag tag) override;

    u32 capacity() const { return m_capacity; }
    u32 used() const { return m_used; }
    usize elementSize() const { return m_elementSize; }

private:
    IAllocator* m_backing = nullptr;
    u8* m_buffer = nullptr;
    void* m_freeList = nullptr;
    usize m_elementSize = 0;
    usize m_elementAlign = 0;
    u32 m_capacity = 0;
    u32 m_used = 0;
    MemTag m_tag = MemTag::Core;
};

} // namespace te
