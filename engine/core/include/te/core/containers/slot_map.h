#pragma once
// SlotMap: luu tru object co dinh dia chi, truy cap qua Handle co generation.
#include <te/core/containers/vector.h>
#include <te/core/handle.h>

#include <new>
#include <type_traits>
#include <utility>

namespace te {

template <typename T, typename HandleTag = T>
class SlotMap {
public:
    using HandleType = Handle<HandleTag>;

    explicit SlotMap(IAllocator& alloc = systemAllocator(), MemTag tag = MemTag::Containers) noexcept
        : m_slots(alloc, tag), m_freeList(alloc, tag) {}
    TE_NONCOPYABLE(SlotMap);
    SlotMap(SlotMap&&) noexcept = default;
    SlotMap& operator=(SlotMap&&) noexcept = default;
    ~SlotMap() { clear(); }

    template <typename... Args>
    HandleType emplace(Args&&... args) {
        u32 index;
        if (!m_freeList.empty()) {
            index = m_freeList.back();
            m_freeList.popBack();
        } else {
            TE_ASSERT(m_slots.size() < HandleType::kMaxIndex, "SlotMap full");
            index = static_cast<u32>(m_slots.size());
            m_slots.emplaceBack();
        }
        Slot& s = m_slots[index];
        new (s.storage) T(std::forward<Args>(args)...);
        s.alive = true;
        ++m_count;
        return HandleType::make(index, s.generation);
    }
    HandleType insert(const T& v) { return emplace(v); }
    HandleType insert(T&& v) { return emplace(std::move(v)); }

    bool erase(HandleType h) noexcept {
        Slot* s = slotFor(h);
        if (!s) {
            return false;
        }
        reinterpret_cast<T*>(s->storage)->~T();
        s->alive = false;
        s->generation = (s->generation + 1u) & HandleType::kGenMask;
        m_freeList.pushBack(h.index());
        --m_count;
        return true;
    }

    T* get(HandleType h) noexcept {
        Slot* s = slotFor(h);
        return s ? reinterpret_cast<T*>(s->storage) : nullptr;
    }
    const T* get(HandleType h) const noexcept {
        const Slot* s = slotFor(h);
        return s ? reinterpret_cast<const T*>(s->storage) : nullptr;
    }
    bool contains(HandleType h) const noexcept { return slotFor(h) != nullptr; }

    u32 size() const noexcept { return m_count; }
    bool empty() const noexcept { return m_count == 0; }
    usize slotCount() const noexcept { return m_slots.size(); }

    void clear() noexcept {
        for (usize i = 0; i < m_slots.size(); ++i) {
            if (m_slots[i].alive) {
                reinterpret_cast<T*>(m_slots[i].storage)->~T();
                m_slots[i].alive = false;
            }
        }
        m_slots.clear();
        m_freeList.clear();
        m_count = 0;
    }

    // Duyet moi object song: f(HandleType, T&)
    template <typename F>
    void forEach(F&& f) {
        for (usize i = 0; i < m_slots.size(); ++i) {
            Slot& s = m_slots[i];
            if (s.alive) {
                f(HandleType::make(static_cast<u32>(i), s.generation), *reinterpret_cast<T*>(s.storage));
            }
        }
    }

private:
    struct Slot {
        alignas(T) u8 storage[sizeof(T)];
        u32 generation = 0;
        bool alive = false;
    };
    Slot* slotFor(HandleType h) noexcept {
        if (!h.isValid() || h.index() >= m_slots.size()) {
            return nullptr;
        }
        Slot& s = m_slots[h.index()];
        return (s.alive && s.generation == h.generation()) ? &s : nullptr;
    }
    const Slot* slotFor(HandleType h) const noexcept {
        if (!h.isValid() || h.index() >= m_slots.size()) {
            return nullptr;
        }
        const Slot& s = m_slots[h.index()];
        return (s.alive && s.generation == h.generation()) ? &s : nullptr;
    }

    Vector<Slot> m_slots;
    Vector<u32> m_freeList;
    u32 m_count = 0;
};

} // namespace te
