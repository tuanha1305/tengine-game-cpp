#pragma once
// Vector dong co allocator & MemTag. Movable, khong copy ngam (dung clone()).
#include <te/core/assert.h>
#include <te/core/containers/span.h>
#include <te/core/memory/allocator.h>

#include <cstring>
#include <new>
#include <type_traits>
#include <utility>

namespace te {

template <typename T>
class Vector {
public:
    using value_type = T;

    explicit Vector(IAllocator& alloc = systemAllocator(), MemTag tag = MemTag::Containers) noexcept
        : m_alloc(&alloc), m_tag(tag) {}
    Vector(Vector&& o) noexcept
        : m_alloc(o.m_alloc), m_data(o.m_data), m_size(o.m_size), m_capacity(o.m_capacity), m_tag(o.m_tag) {
        o.m_data = nullptr;
        o.m_size = o.m_capacity = 0;
    }
    Vector& operator=(Vector&& o) noexcept {
        if (this != &o) {
            destroyAll();
            m_alloc = o.m_alloc;
            m_data = o.m_data;
            m_size = o.m_size;
            m_capacity = o.m_capacity;
            m_tag = o.m_tag;
            o.m_data = nullptr;
            o.m_size = o.m_capacity = 0;
        }
        return *this;
    }
    TE_NONCOPYABLE(Vector);
    ~Vector() { destroyAll(); }

    Vector clone() const {
        Vector v(*m_alloc, m_tag);
        v.reserve(m_size);
        for (usize i = 0; i < m_size; ++i) {
            v.pushBack(m_data[i]);
        }
        return v;
    }

    // --- capacity ---
    usize size() const noexcept { return m_size; }
    usize capacity() const noexcept { return m_capacity; }
    bool empty() const noexcept { return m_size == 0; }

    void reserve(usize n) {
        if (n > m_capacity) {
            grow(n);
        }
    }
    void resize(usize n) {
        reserve(n);
        for (usize i = m_size; i < n; ++i) {
            new (m_data + i) T();
        }
        for (usize i = n; i < m_size; ++i) {
            m_data[i].~T();
        }
        m_size = n;
    }
    void resize(usize n, const T& value) {
        reserve(n);
        for (usize i = m_size; i < n; ++i) {
            new (m_data + i) T(value);
        }
        for (usize i = n; i < m_size; ++i) {
            m_data[i].~T();
        }
        m_size = n;
    }
    void clear() noexcept {
        for (usize i = 0; i < m_size; ++i) {
            m_data[i].~T();
        }
        m_size = 0;
    }
    void shrinkToFit() {
        if (m_capacity > m_size) {
            reallocTo(m_size);
        }
    }

    // --- modifiers ---
    T& pushBack(const T& v) { return emplaceBack(v); }
    T& pushBack(T&& v) { return emplaceBack(std::move(v)); }
    template <typename... Args>
    T& emplaceBack(Args&&... args) {
        if (m_size == m_capacity) {
            grow(m_capacity ? m_capacity * 2 : 4);
        }
        T* p = new (m_data + m_size) T(std::forward<Args>(args)...);
        ++m_size;
        return *p;
    }
    void popBack() noexcept {
        TE_ASSERT(m_size > 0);
        --m_size;
        m_data[m_size].~T();
    }
    // Xoa khong giu thu tu: O(1).
    void eraseSwap(usize i) noexcept {
        TE_ASSERT(i < m_size);
        if (i != m_size - 1) {
            m_data[i] = std::move(m_data[m_size - 1]);
        }
        popBack();
    }
    // Xoa giu thu tu: O(n).
    void erase(usize i) noexcept {
        TE_ASSERT(i < m_size);
        for (usize k = i; k + 1 < m_size; ++k) {
            m_data[k] = std::move(m_data[k + 1]);
        }
        popBack();
    }
    void append(Span<const T> items) {
        reserve(m_size + items.size());
        for (const T& it : items) {
            new (m_data + m_size) T(it);
            ++m_size;
        }
    }

    // --- access ---
    T& operator[](usize i) noexcept {
        TE_ASSERT(i < m_size, "Vector index %zu >= %zu", i, m_size);
        return m_data[i];
    }
    const T& operator[](usize i) const noexcept {
        TE_ASSERT(i < m_size, "Vector index %zu >= %zu", i, m_size);
        return m_data[i];
    }
    T& front() noexcept { return (*this)[0]; }
    T& back() noexcept { return (*this)[m_size - 1]; }
    const T& front() const noexcept { return (*this)[0]; }
    const T& back() const noexcept { return (*this)[m_size - 1]; }
    T* data() noexcept { return m_data; }
    const T* data() const noexcept { return m_data; }
    T* begin() noexcept { return m_data; }
    T* end() noexcept { return m_data + m_size; }
    const T* begin() const noexcept { return m_data; }
    const T* end() const noexcept { return m_data + m_size; }
    Span<T> span() noexcept { return Span<T>(m_data, m_size); }
    Span<const T> span() const noexcept { return Span<const T>(m_data, m_size); }

    IAllocator& allocator() const noexcept { return *m_alloc; }
    MemTag tag() const noexcept { return m_tag; }

private:
    void grow(usize minCapacity) {
        usize cap = m_capacity ? m_capacity : 4;
        while (cap < minCapacity) {
            cap *= 2;
        }
        reallocTo(cap);
    }
    void reallocTo(usize newCapacity) {
        T* newData = nullptr;
        if (newCapacity > 0) {
            newData = static_cast<T*>(m_alloc->alloc(newCapacity * sizeof(T), alignof(T), m_tag));
            TE_ASSERT(newData != nullptr, "Vector: out of memory (%zu bytes)", newCapacity * sizeof(T));
            if constexpr (std::is_trivially_copyable_v<T>) {
                if (m_size) {
                    std::memcpy(static_cast<void*>(newData), m_data, m_size * sizeof(T));
                }
            } else {
                for (usize i = 0; i < m_size; ++i) {
                    new (newData + i) T(std::move(m_data[i]));
                    m_data[i].~T();
                }
            }
        }
        if (m_data) {
            m_alloc->free(m_data, m_capacity * sizeof(T), m_tag);
        }
        m_data = newData;
        m_capacity = newCapacity;
    }
    void destroyAll() noexcept {
        clear();
        if (m_data) {
            m_alloc->free(m_data, m_capacity * sizeof(T), m_tag);
            m_data = nullptr;
            m_capacity = 0;
        }
    }

    IAllocator* m_alloc;
    T* m_data = nullptr;
    usize m_size = 0;
    usize m_capacity = 0;
    MemTag m_tag;
};

} // namespace te
