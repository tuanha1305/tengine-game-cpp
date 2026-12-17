#include <te/core/assert.h>
#include <te/core/memory/allocator.h>

#include <cstdlib>
#include <cstring>

#if defined(_WIN32)
#include <malloc.h>
#endif

namespace te {

// ---------------------------------------------------------------------------
// Stats
// ---------------------------------------------------------------------------
const char* memTagName(MemTag tag) {
    static const char* const kNames[] = {"General",  "Core",      "Containers", "Jobs",  "Platform", "Rhi",
                                         "Renderer", "Resource",  "World",      "Animation", "Physics", "Vfx",
                                         "Audio",    "Ui",        "Script",     "Net",   "Framework", "Game"};
    static_assert(TE_ARRAY_COUNT(kNames) == static_cast<usize>(MemTag::Count));
    const usize i = static_cast<usize>(tag);
    return i < static_cast<usize>(MemTag::Count) ? kNames[i] : "?";
}

MemStats& memStats() {
    static MemStats s;
    return s;
}

void memTrack(MemTag tag, isize bytesDelta, isize allocDelta) {
    MemStats& s = memStats();
    const usize i = static_cast<usize>(tag);
    s.bytes[i].fetch_add(bytesDelta, std::memory_order_relaxed);
    s.allocs[i].fetch_add(allocDelta, std::memory_order_relaxed);
    const i64 total = s.totalBytes.fetch_add(bytesDelta, std::memory_order_relaxed) + bytesDelta;
    i64 peak = s.peakBytes.load(std::memory_order_relaxed);
    while (total > peak && !s.peakBytes.compare_exchange_weak(peak, total, std::memory_order_relaxed)) {
    }
}

// ---------------------------------------------------------------------------
// IAllocator default realloc
// ---------------------------------------------------------------------------
void* IAllocator::realloc(void* ptr, usize oldSize, usize newSize, usize alignment, MemTag tag) {
    if (newSize == 0) {
        free(ptr, oldSize, tag);
        return nullptr;
    }
    void* p = alloc(newSize, alignment, tag);
    if (p && ptr) {
        std::memcpy(p, ptr, oldSize < newSize ? oldSize : newSize);
        free(ptr, oldSize, tag);
    }
    return p;
}

// ---------------------------------------------------------------------------
// SystemAllocator
// ---------------------------------------------------------------------------
namespace {
void* alignedMalloc(usize size, usize alignment) {
    if (alignment < sizeof(void*)) {
        alignment = sizeof(void*);
    }
#if defined(_WIN32)
    return _aligned_malloc(size, alignment);
#else
    void* p = nullptr;
    if (posix_memalign(&p, alignment, size) != 0) {
        return nullptr;
    }
    return p;
#endif
}
void alignedFree(void* p) {
#if defined(_WIN32)
    _aligned_free(p);
#else
    std::free(p);
#endif
}
} // namespace

void* SystemAllocator::alloc(usize size, usize alignment, MemTag tag) {
    TE_ASSERT(isPow2(alignment), "alignment %zu khong phai luy thua 2", alignment);
    if (size == 0) {
        size = 1;
    }
    void* p = alignedMalloc(size, alignment);
    if (p) {
        memTrack(tag, static_cast<isize>(size), 1);
    }
    return p;
}

void SystemAllocator::free(void* ptr, usize size, MemTag tag) {
    if (!ptr) {
        return;
    }
    alignedFree(ptr);
    memTrack(tag, -static_cast<isize>(size == 0 ? 1 : size), -1);
}

SystemAllocator& systemAllocator() {
    static SystemAllocator s;
    return s;
}

// ---------------------------------------------------------------------------
// LinearAllocator
// ---------------------------------------------------------------------------
LinearAllocator::LinearAllocator(IAllocator& backing, usize capacity, MemTag tag)
    : m_backing(&backing), m_capacity(capacity), m_tag(tag) {
    m_buffer = static_cast<u8*>(backing.alloc(capacity, kCacheLineSize, tag));
    TE_ASSERT(m_buffer != nullptr);
}

LinearAllocator::LinearAllocator(void* buffer, usize capacity)
    : m_buffer(static_cast<u8*>(buffer)), m_capacity(capacity) {}

LinearAllocator::~LinearAllocator() {
    if (m_backing && m_buffer) {
        m_backing->free(m_buffer, m_capacity, m_tag);
    }
}

void* LinearAllocator::alloc(usize size, usize alignment, MemTag) {
    TE_ASSERT(isPow2(alignment));
    const usize base = reinterpret_cast<usize>(m_buffer);
    const usize cur = alignUp(base + m_offset, alignment);
    const usize end = cur + size;
    if (end > base + m_capacity) {
        return nullptr; // Het arena: caller quyet dinh (fallback/assert). Khong grow ngam.
    }
    m_offset = end - base;
    if (m_offset > m_peak) {
        m_peak = m_offset;
    }
    m_last = reinterpret_cast<void*>(cur);
    return m_last;
}

void LinearAllocator::free(void* ptr, usize size, MemTag) {
    // Chi thu hoi neu la block cuoi (LIFO), con lai no-op.
    if (ptr && ptr == m_last) {
        m_offset = static_cast<usize>(static_cast<u8*>(ptr) - m_buffer);
        m_last = nullptr;
        TE_UNUSED(size);
    }
}

void* LinearAllocator::realloc(void* ptr, usize oldSize, usize newSize, usize alignment, MemTag tag) {
    if (ptr && ptr == m_last) {
        const usize start = static_cast<usize>(static_cast<u8*>(ptr) - m_buffer);
        if (start + newSize <= m_capacity) {
            m_offset = start + newSize;
            if (m_offset > m_peak) {
                m_peak = m_offset;
            }
            return ptr;
        }
    }
    return IAllocator::realloc(ptr, oldSize, newSize, alignment, tag);
}

void LinearAllocator::reset() {
    m_offset = 0;
    m_last = nullptr;
}

// ---------------------------------------------------------------------------
// PoolAllocator
// ---------------------------------------------------------------------------
PoolAllocator::PoolAllocator(IAllocator& backing, usize elementSize, usize elementAlign, u32 capacity, MemTag tag)
    : m_backing(&backing), m_elementAlign(elementAlign < alignof(void*) ? alignof(void*) : elementAlign),
      m_capacity(capacity), m_tag(tag) {
    m_elementSize = alignUp(elementSize < sizeof(void*) ? sizeof(void*) : elementSize, m_elementAlign);
    m_buffer = static_cast<u8*>(backing.alloc(m_elementSize * capacity, m_elementAlign, tag));
    TE_ASSERT(m_buffer != nullptr);
    // Xay free list
    m_freeList = nullptr;
    for (u32 i = capacity; i > 0; --i) {
        void* slot = m_buffer + static_cast<usize>(i - 1) * m_elementSize;
        *static_cast<void**>(slot) = m_freeList;
        m_freeList = slot;
    }
}

PoolAllocator::~PoolAllocator() {
    if (m_backing && m_buffer) {
        m_backing->free(m_buffer, m_elementSize * m_capacity, m_tag);
    }
}

void* PoolAllocator::alloc(usize size, usize alignment, MemTag) {
    TE_ASSERT(size <= m_elementSize && alignment <= m_elementAlign, "PoolAllocator: size %zu/align %zu vuot slot",
              size, alignment);
    if (!m_freeList) {
        return nullptr;
    }
    void* p = m_freeList;
    m_freeList = *static_cast<void**>(p);
    ++m_used;
    return p;
}

void PoolAllocator::free(void* ptr, usize, MemTag) {
    if (!ptr) {
        return;
    }
    TE_ASSERT(ptr >= m_buffer && ptr < m_buffer + m_elementSize * m_capacity, "PoolAllocator: ptr ngoai pool");
    *static_cast<void**>(ptr) = m_freeList;
    m_freeList = ptr;
    --m_used;
}

} // namespace te
