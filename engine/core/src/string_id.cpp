#include <te/core/memory/allocator.h>
#include <te/core/string_id.h>

#include <cstdio>
#include <cstring>
#include <mutex>

namespace te {
namespace {

// Bang nguoc hash -> chuoi (open addressing). Chi phuc vu debug/log; khong dung trong hot path.
struct Entry {
    u64 hash = 0;
    char* str = nullptr;
};
struct Table {
    Entry* entries = nullptr;
    usize capacity = 0;
    usize count = 0;
    std::mutex mutex;

    void grow() {
        const usize newCap = capacity ? capacity * 2 : 1024;
        Entry* ne = static_cast<Entry*>(systemAllocator().alloc(sizeof(Entry) * newCap, alignof(Entry), MemTag::Core));
        for (usize i = 0; i < newCap; ++i) {
            ne[i] = Entry{};
        }
        for (usize i = 0; i < capacity; ++i) {
            if (entries[i].str) {
                usize k = hashU64(entries[i].hash) & (newCap - 1);
                while (ne[k].str) {
                    k = (k + 1) & (newCap - 1);
                }
                ne[k] = entries[i];
            }
        }
        if (entries) {
            systemAllocator().free(entries, sizeof(Entry) * capacity, MemTag::Core);
        }
        entries = ne;
        capacity = newCap;
    }
    void insert(u64 hash, const char* s, usize len) {
        std::lock_guard<std::mutex> lock(mutex);
        if ((count + 1) * 2 > capacity) {
            grow();
        }
        usize k = hashU64(hash) & (capacity - 1);
        while (entries[k].str) {
            if (entries[k].hash == hash) {
                return; // da co (hoac va cham hash - giu ban dau tien)
            }
            k = (k + 1) & (capacity - 1);
        }
        char* copy = static_cast<char*>(systemAllocator().alloc(len + 1, 1, MemTag::Core));
        std::memcpy(copy, s, len);
        copy[len] = '\0';
        entries[k] = Entry{hash, copy};
        ++count;
    }
    const char* find(u64 hash) {
        std::lock_guard<std::mutex> lock(mutex);
        if (!capacity) {
            return nullptr;
        }
        usize k = hashU64(hash) & (capacity - 1);
        while (entries[k].str) {
            if (entries[k].hash == hash) {
                return entries[k].str;
            }
            k = (k + 1) & (capacity - 1);
        }
        return nullptr;
    }
};

Table& table() {
    static Table t;
    return t;
}

} // namespace

StringId StringId::fromString(const char* s) { return fromString(s, std::strlen(s)); }

StringId StringId::fromString(const char* s, usize len) {
    const u64 h = fnv1a64(s, len);
    table().insert(h, s, len);
    return StringId(h);
}

const char* StringId::debugString() const {
    if (const char* s = table().find(value)) {
        return s;
    }
    static thread_local char buf[32];
    std::snprintf(buf, sizeof(buf), "<sid:%016llx>", static_cast<unsigned long long>(value));
    return buf;
}

} // namespace te
