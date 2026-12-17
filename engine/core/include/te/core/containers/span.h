#pragma once
#include <te/core/assert.h>
#include <te/core/types.h>

namespace te {

// View khong so huu len mang lien tuc.
template <typename T>
class Span {
public:
    constexpr Span() noexcept = default;
    constexpr Span(T* data, usize size) noexcept : m_data(data), m_size(size) {}
    template <usize N>
    constexpr Span(T (&arr)[N]) noexcept : m_data(arr), m_size(N) {}
    template <typename C>
    constexpr Span(C& c) noexcept
        requires requires { c.data(); c.size(); }
        : m_data(c.data()), m_size(c.size()) {}

    constexpr T* data() const noexcept { return m_data; }
    constexpr usize size() const noexcept { return m_size; }
    constexpr usize sizeBytes() const noexcept { return m_size * sizeof(T); }
    constexpr bool empty() const noexcept { return m_size == 0; }

    constexpr T& operator[](usize i) const noexcept {
        TE_ASSERT(i < m_size, "Span index %zu >= %zu", i, m_size);
        return m_data[i];
    }
    constexpr T& front() const noexcept { return (*this)[0]; }
    constexpr T& back() const noexcept { return (*this)[m_size - 1]; }

    constexpr T* begin() const noexcept { return m_data; }
    constexpr T* end() const noexcept { return m_data + m_size; }

    constexpr Span subspan(usize offset, usize count) const noexcept {
        TE_ASSERT(offset + count <= m_size);
        return Span(m_data + offset, count);
    }
    constexpr Span first(usize count) const noexcept { return subspan(0, count); }
    constexpr Span last(usize count) const noexcept { return subspan(m_size - count, count); }

    constexpr operator Span<const T>() const noexcept { return Span<const T>(m_data, m_size); }

private:
    T* m_data = nullptr;
    usize m_size = 0;
};

template <typename T>
Span<const u8> asBytes(Span<T> s) noexcept {
    return Span<const u8>(reinterpret_cast<const u8*>(s.data()), s.sizeBytes());
}

} // namespace te
