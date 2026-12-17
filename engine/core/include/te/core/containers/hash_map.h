#pragma once
// HashMap open addressing (linear probing, power-of-2) cho key POD co hash u64. Khong giu thu tu, khong on dinh
// con tro khi rehash. Dung cho registry asset (AssetId -> index), cache GPU, dedupe theo hash.
#include <te/core/assert.h>
#include <te/core/containers/vector.h>
#include <te/core/hash.h>

#include <type_traits>
#include <utility>

namespace te {

template <typename K>
struct DefaultHasher {
    u64 operator()(const K& k) const noexcept {
        if constexpr (std::is_integral_v<K> || std::is_enum_v<K>) {
            return hashU64(static_cast<u64>(k));
        } else {
            return hashBytes(&k, sizeof(K));
        }
    }
};

template <typename K, typename V, typename Hasher = DefaultHasher<K>>
class HashMap {
public:
    struct Entry {
        K key;
        V value;
    };

    explicit HashMap(IAllocator& alloc = systemAllocator(), MemTag tag = MemTag::Containers) noexcept
        : m_entries(alloc, tag), m_state(alloc, tag) {}
    HashMap(HashMap&& o) noexcept
        : m_entries(std::move(o.m_entries)), m_state(std::move(o.m_state)), m_count(o.m_count),
          m_tombstones(o.m_tombstones) {
        o.m_count = o.m_tombstones = 0;
    }
    HashMap& operator=(HashMap&& o) noexcept {
        if (this != &o) {
            clear();
            m_entries = std::move(o.m_entries);
            m_state = std::move(o.m_state);
            m_count = o.m_count;
            m_tombstones = o.m_tombstones;
            o.m_count = o.m_tombstones = 0;
        }
        return *this;
    }
    TE_NONCOPYABLE(HashMap);
    ~HashMap() { clear(); }

    u32 size() const noexcept { return m_count; }
    bool empty() const noexcept { return m_count == 0; }
    u32 capacity() const noexcept { return static_cast<u32>(m_state.size()); }

    void reserve(u32 n) {
        u32 cap = 16;
        while (cap * 3 < n * 4) { // load factor <= 0.75
            cap *= 2;
        }
        if (cap > capacity()) {
            rehash(cap);
        }
    }

    void clear() noexcept {
        for (usize i = 0; i < m_state.size(); ++i) {
            if (m_state[i] == kFull) {
                entryAt(i)->~Entry();
            }
            m_state[i] = kEmpty;
        }
        m_count = 0;
        m_tombstones = 0;
    }

    V* find(const K& key) noexcept {
        const isize i = findIndex(key);
        return i < 0 ? nullptr : &entryAt(static_cast<usize>(i))->value;
    }
    const V* find(const K& key) const noexcept {
        const isize i = findIndex(key);
        return i < 0 ? nullptr : &entryAt(static_cast<usize>(i))->value;
    }
    bool contains(const K& key) const noexcept { return findIndex(key) >= 0; }

    // Chen hoac ghi de. Tra ve tham chieu value.
    template <typename VV>
    V& insert(const K& key, VV&& value) {
        if (V* v = find(key)) {
            *v = std::forward<VV>(value);
            return *v;
        }
        return emplaceNew(key, std::forward<VV>(value));
    }
    // Lay value, tao moi (default) neu chua co.
    V& getOrCreate(const K& key) {
        if (V* v = find(key)) {
            return *v;
        }
        return emplaceNew(key, V{});
    }
    // Tra ve true neu moi chen (khong ghi de khi da co).
    template <typename VV>
    bool tryInsert(const K& key, VV&& value) {
        if (find(key)) {
            return false;
        }
        emplaceNew(key, std::forward<VV>(value));
        return true;
    }

    bool erase(const K& key) noexcept {
        const isize i = findIndex(key);
        if (i < 0) {
            return false;
        }
        entryAt(static_cast<usize>(i))->~Entry();
        m_state[static_cast<usize>(i)] = kTomb;
        --m_count;
        ++m_tombstones;
        return true;
    }

    // Duyet: f(const K&, V&)
    template <typename F>
    void forEach(F&& f) {
        for (usize i = 0; i < m_state.size(); ++i) {
            if (m_state[i] == kFull) {
                Entry* e = entryAt(i);
                f(static_cast<const K&>(e->key), e->value);
            }
        }
    }
    template <typename F>
    void forEach(F&& f) const {
        for (usize i = 0; i < m_state.size(); ++i) {
            if (m_state[i] == kFull) {
                const Entry* e = entryAt(i);
                f(e->key, e->value);
            }
        }
    }

private:
    static constexpr u8 kEmpty = 0, kFull = 1, kTomb = 2;
    struct Slot {
        alignas(Entry) u8 storage[sizeof(Entry)];
    };

    Entry* entryAt(usize i) noexcept { return reinterpret_cast<Entry*>(m_entries[i].storage); }
    const Entry* entryAt(usize i) const noexcept { return reinterpret_cast<const Entry*>(m_entries[i].storage); }

    isize findIndex(const K& key) const noexcept {
        if (m_state.empty()) {
            return -1;
        }
        const usize mask = m_state.size() - 1;
        usize i = static_cast<usize>(Hasher{}(key)) & mask;
        for (usize probe = 0; probe <= mask; ++probe) {
            const u8 st = m_state[i];
            if (st == kEmpty) {
                return -1;
            }
            if (st == kFull && entryAt(i)->key == key) {
                return static_cast<isize>(i);
            }
            i = (i + 1) & mask;
        }
        return -1;
    }

    template <typename VV>
    V& emplaceNew(const K& key, VV&& value) {
        if ((m_count + m_tombstones + 1) * 4 > m_state.size() * 3) {
            rehash(m_state.empty() ? 16u : static_cast<u32>(m_state.size()) * (m_count * 2 >= m_tombstones ? 2u : 1u));
        }
        const usize mask = m_state.size() - 1;
        usize i = static_cast<usize>(Hasher{}(key)) & mask;
        while (m_state[i] == kFull) {
            i = (i + 1) & mask;
        }
        if (m_state[i] == kTomb) {
            --m_tombstones;
        }
        m_state[i] = kFull;
        ++m_count;
        Entry* e = new (m_entries[i].storage) Entry{key, V(std::forward<VV>(value))};
        return e->value;
    }

    void rehash(u32 newCap) {
        TE_ASSERT(isPow2(newCap));
        Vector<Slot> oldEntries = std::move(m_entries);
        Vector<u8> oldState = std::move(m_state);
        m_entries = Vector<Slot>(oldEntries.allocator(), oldEntries.tag());
        m_state = Vector<u8>(oldState.allocator(), oldState.tag());
        m_entries.resize(newCap);
        m_state.resize(newCap, kEmpty);
        m_count = 0;
        m_tombstones = 0;
        for (usize i = 0; i < oldState.size(); ++i) {
            if (oldState[i] == kFull) {
                Entry* e = reinterpret_cast<Entry*>(oldEntries[i].storage);
                emplaceNew(e->key, std::move(e->value));
                e->~Entry();
            }
        }
    }

    Vector<Slot> m_entries;
    Vector<u8> m_state;
    u32 m_count = 0;
    u32 m_tombstones = 0;
};

} // namespace te
