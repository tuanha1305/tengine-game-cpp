#include <te/resource/pak.h>

#include <te/core/assert.h>
#include <te/core/hash.h>
#include <te/core/log.h>
#include <te/platform/platform.h>

#include <zstd.h>

#include <algorithm>
#include <atomic>
#include <thread>
#include <vector>

#include <cstring>
#include <utility>

namespace te::resource {

// ---------------------------------------------------------------------------
// PakFile
// ---------------------------------------------------------------------------
const char* pakOpenModeName(PakOpenMode m) noexcept {
    switch (m) {
    case PakOpenMode::Auto: return "auto";
    case PakOpenMode::Mapped: return "mapped";
    case PakOpenMode::Stream: return "stream";
    case PakOpenMode::Memory: return "memory";
    }
    return "?";
}

PakFile::PakFile(PakFile&& o) noexcept { moveFrom(o); }

PakFile& PakFile::operator=(PakFile&& o) noexcept {
    if (this != &o) {
        close();
        moveFrom(o);
    }
    return *this;
}

void PakFile::moveFrom(PakFile& o) noexcept {
    m_mode = o.m_mode;
    m_file = o.m_file;
    m_mapping = o.m_mapping;
    m_offset = o.m_offset;
    m_size = o.m_size;
    m_data = o.m_data;
    m_bytes = std::move(o.m_bytes);
    m_entries = std::move(o.m_entries);
    m_strings = std::move(o.m_strings);
    m_index = std::move(o.m_index);
    m_header = o.m_header;
    std::memcpy(m_path, o.m_path, sizeof(m_path));
    m_opened = o.m_opened;
    if (m_mode == PakOpenMode::Memory && !m_bytes.empty()) {
        m_data = m_bytes.data(); // vector move giu buffer, nhung chac chan
    }
    o.m_file = platform::FileHandle{};
    o.m_mapping = platform::FileMapping{};
    o.m_data = nullptr;
    o.m_size = 0;
    o.m_opened = false;
    o.m_path[0] = '\0';
}

bool PakFile::open(const char* path, bool allowReference, PakOpenMode mode) {
    close();
    platform::FileHandle fh;
    u64 size = 0;
    if (!platform::openFileRead(path, fh, size)) {
        TE_LOG_ERROR("pak", "Khong doc duoc '%s'", path);
        return false;
    }
    return openFromFile(fh, 0, size, allowReference, mode, path);
}

bool PakFile::openFromFile(platform::FileHandle file, u64 offset, u64 size, bool allowReference, PakOpenMode mode,
                           const char* debugName) {
    close();
    std::strncpy(m_path, debugName ? debugName : "<file>", sizeof(m_path) - 1);
    m_file = file;
    m_offset = offset;
    m_size = size;
    if (mode == PakOpenMode::Auto) {
        mode = PakOpenMode::Mapped;
    }
    if (mode == PakOpenMode::Mapped) {
        if (size <= static_cast<u64>(~static_cast<usize>(0)) &&
            platform::mapFileRead(file, offset, static_cast<usize>(size), m_mapping)) {
            m_data = m_mapping.data;
        } else {
            TE_LOG_WARN("pak", "'%s': khong map duoc (%llu byte), chuyen sang stream", m_path,
                        static_cast<unsigned long long>(size));
            mode = PakOpenMode::Stream;
        }
    }
    if (mode == PakOpenMode::Memory) {
        if (size > static_cast<u64>(~static_cast<usize>(0))) {
            close();
            return false;
        }
        m_bytes.resize(static_cast<usize>(size));
        if (size && !platform::readFileAt(file, offset, m_bytes.data(), static_cast<usize>(size))) {
            TE_LOG_ERROR("pak", "'%s': doc loi", m_path);
            close();
            return false;
        }
        m_data = m_bytes.data();
        platform::closeFile(m_file); // da co ban copy
    }
    m_mode = mode;
    if (!parse(allowReference)) {
        close();
        return false;
    }
    return true;
}

bool PakFile::openFromMemory(Span<const u8> bytes, bool allowReference, bool copy) {
    close();
    if (copy) {
        m_bytes.resize(bytes.size());
        if (!bytes.empty()) {
            std::memcpy(m_bytes.data(), bytes.data(), bytes.size());
        }
        m_data = m_bytes.data();
    } else {
        m_data = bytes.data();
    }
    m_size = bytes.size();
    m_mode = PakOpenMode::Memory;
    std::strncpy(m_path, "<memory>", sizeof(m_path) - 1);
    if (!parse(allowReference)) {
        close();
        return false;
    }
    return true;
}

void PakFile::close() {
    platform::unmapFile(m_mapping);
    platform::closeFile(m_file);
    m_bytes = Vector<u8>();
    m_entries.clear();
    m_strings.clear();
    m_index.clear();
    m_header = PakHeader{};
    m_path[0] = '\0';
    m_data = nullptr;
    m_offset = m_size = 0;
    m_mode = PakOpenMode::Memory;
    m_opened = false;
}

bool PakFile::readRange(u64 offset, void* dst, usize size) const {
    if (offset + size > m_size) {
        return false;
    }
    if (size == 0) {
        return true;
    }
    if (m_data) {
        std::memcpy(dst, m_data + offset, size);
        return true;
    }
    return platform::readFileAt(m_file, m_offset + offset, dst, size);
}

bool PakFile::parse(bool allowReference) {
    if (m_size < sizeof(PakHeader) || !readRange(0, &m_header, sizeof(PakHeader))) {
        TE_LOG_ERROR("pak", "'%s': file qua nho", m_path);
        return false;
    }
    if (m_header.magic != kPakMagic || m_header.version != kPakVersion) {
        TE_LOG_ERROR("pak", "'%s': magic/version sai (%08x v%u)", m_path, m_header.magic, m_header.version);
        return false;
    }
    if (m_header.sourceClass == static_cast<u8>(SourceClass::Reference) && !allowReference) {
        TE_LOG_ERROR("pak", "'%s': pak chua asset Reference, bi tu choi trong build nay (docs/06 §0)", m_path);
        return false;
    }
    const u64 tableBytes = static_cast<u64>(m_header.entryCount) * sizeof(PakEntry);
    if (m_header.tableOffset + tableBytes > m_size || m_header.stringsOffset + m_header.stringsSize > m_size ||
        m_header.stringsSize == 0) {
        TE_LOG_ERROR("pak", "'%s': table/string ngoai file", m_path);
        return false;
    }
    m_entries.resize(m_header.entryCount);
    m_strings.resize(m_header.stringsSize);
    if (!readRange(m_header.tableOffset, m_entries.data(), static_cast<usize>(tableBytes)) ||
        !readRange(m_header.stringsOffset, m_strings.data(), m_header.stringsSize)) {
        TE_LOG_ERROR("pak", "'%s': doc table loi", m_path);
        return false;
    }
    m_strings[m_strings.size() - 1] = '\0'; // bao dam ket thuc chuoi
    m_index.reserve(m_header.entryCount);
    for (u32 i = 0; i < m_header.entryCount; ++i) {
        const PakEntry& e = m_entries[i];
        if (e.offset + e.compressedSize > m_size || e.pathOffset >= m_header.stringsSize) {
            TE_LOG_ERROR("pak", "'%s': entry %u ngoai file", m_path, i);
            return false;
        }
        if (!m_index.tryInsert(e.id, i)) {
            TE_LOG_ERROR("pak", "'%s': trung AssetId %016llx", m_path, static_cast<unsigned long long>(e.id));
            return false;
        }
    }
    m_opened = true;
    return true;
}

const PakEntry* PakFile::find(AssetId id) const noexcept {
    const u32* i = m_index.find(id);
    return i ? &m_entries[*i] : nullptr;
}

const char* PakFile::entryPath(const PakEntry& e) const noexcept {
    if (!m_opened || e.pathOffset >= m_strings.size()) {
        return "";
    }
    return m_strings.data() + e.pathOffset;
}

PakEntrySource PakFile::entrySource(const PakEntry& e) const noexcept {
    PakEntrySource s;
    if (m_data) {
        s.bytes = m_data + e.offset;
        s.mapped = m_mode == PakOpenMode::Mapped;
    } else {
        s.file = m_file;
        s.offset = m_offset + e.offset;
    }
    return s;
}

bool PakFile::read(const PakEntry& e, Vector<u8>& out) const {
    Vector<u8> scratch;
    return decodeEntry(e, entrySource(e), scratch, out, entryPath(e));
}

bool PakFile::decodeEntry(const PakEntry& e, const PakEntrySource& src, Vector<u8>& scratch, Vector<u8>& out,
                          const char* debugName) {
    if (src.bytes) {
        const bool ok = decodeEntry(e, Span<const u8>(src.bytes, e.compressedSize), out, debugName);
        if (src.mapped) {
            platform::releaseMappedPages(src.bytes, e.compressedSize); // khong tich luy RSS cua pak map
        }
        return ok;
    }
    if (!src.file.isValid()) {
        return false;
    }
    if (static_cast<PakCompression>(e.compression) == PakCompression::None) {
        // khong nen: doc thang vao out
        if (e.compressedSize != e.rawSize) {
            return false;
        }
        out.resize(e.rawSize);
        if (e.rawSize && !platform::readFileAt(src.file, src.offset, out.data(), e.rawSize)) {
            TE_LOG_ERROR("pak", "'%s': doc file loi", debugName ? debugName : "?");
            return false;
        }
        return true;
    }
    scratch.resize(e.compressedSize);
    if (e.compressedSize && !platform::readFileAt(src.file, src.offset, scratch.data(), e.compressedSize)) {
        TE_LOG_ERROR("pak", "'%s': doc file loi", debugName ? debugName : "?");
        return false;
    }
    return decodeEntry(e, scratch.span(), out, debugName);
}

bool PakFile::decodeEntry(const PakEntry& e, Span<const u8> src, Vector<u8>& out, const char* debugName) {
    out.resize(e.rawSize);
    if (src.size() != e.compressedSize) {
        return false;
    }
    switch (static_cast<PakCompression>(e.compression)) {
    case PakCompression::None:
        if (e.compressedSize != e.rawSize) {
            return false;
        }
        if (e.rawSize) {
            std::memcpy(out.data(), src.data(), e.rawSize);
        }
        return true;
    case PakCompression::Zstd: {
        const usize n = ZSTD_decompress(out.data(), e.rawSize, src.data(), e.compressedSize);
        if (ZSTD_isError(n) || n != e.rawSize) {
            TE_LOG_ERROR("pak", "'%s': zstd loi '%s'", debugName ? debugName : "?",
                         ZSTD_isError(n) ? ZSTD_getErrorName(n) : "size");
            return false;
        }
        return true;
    }
    default: return false;
    }
}

// ---------------------------------------------------------------------------
// PakWriter
// ---------------------------------------------------------------------------
bool PakWriter::add(const char* logicalPath, AssetType type, Span<const u8> blob) {
    const AssetId id = makeAssetId(logicalPath);
    if (m_index.contains(id)) {
        return false;
    }
    const u32 pathOffset = static_cast<u32>(m_strings.size());
    const usize len = std::strlen(logicalPath);
    for (usize i = 0; i < len; ++i) {
        char c = logicalPath[i];
        m_strings.pushBack(c == '\\' ? '/' : c);
    }
    m_strings.pushBack('\0');
    Item& it = m_items.emplaceBack();
    it.id = id;
    it.type = type;
    it.pathOffset = pathOffset;
    it.blob.resize(blob.size());
    if (!blob.empty()) {
        std::memcpy(it.blob.data(), blob.data(), blob.size());
    }
    m_index.insert(id, static_cast<u32>(m_items.size() - 1));
    m_rawBytes += blob.size();
    return true;
}

bool PakWriter::build(Vector<u8>& out) {
    out.clear();
    out.resize(sizeof(PakHeader)); // dien sau
    Vector<PakEntry> table;
    table.reserve(static_cast<usize>(m_items.size()));
    // 1. nen zstd tung asset (doc lap -> chia cho m_threads thread; byte ra giong het tuan tu)
    const usize count = m_items.size();
    Vector<Vector<u8>> packed; // rong = khong nen (nho hon 64 B hoac zstd khong loi hon)
    packed.resize(count);
    std::atomic<u32> failed{0};
    // Sap item theo size giam dan, phat vong tron cho cac thread de can tai (1 thread: thu tu khong anh huong ket qua).
    Vector<u32> order;
    order.resize(count);
    for (usize i = 0; i < count; ++i) order[i] = static_cast<u32>(i);
    const u32 threads = m_threads > 1 && m_compression == PakCompression::Zstd && count >= 8 ? m_threads : 1u;
    if (threads > 1) {
        std::sort(order.begin(), order.end(), [&](u32 a, u32 b) { return m_items[a].blob.size() > m_items[b].blob.size(); });
    }
    auto worker = [&](u32 t) {
        Vector<u8> scratch;
        for (usize k = t; k < count; k += threads) {
            const usize i = order[k];
            const Item& it = m_items[i];
            if (m_compression != PakCompression::Zstd || it.blob.size() < 64 || failed.load()) continue;
            scratch.resize(ZSTD_compressBound(it.blob.size()));
            const usize n = ZSTD_compress(scratch.data(), scratch.size(), it.blob.data(), it.blob.size(), m_zstdLevel);
            if (ZSTD_isError(n)) {
                TE_LOG_ERROR("pak", "zstd compress loi: %s", ZSTD_getErrorName(n));
                failed.store(1);
                return;
            }
            if (n < it.blob.size()) { // chi giu neu that su nho hon
                packed[i].resize(n);
                std::memcpy(packed[i].data(), scratch.data(), n);
            }
        }
    };
    if (threads <= 1) {
        worker(0);
    } else {
        std::vector<std::thread> pool;
        pool.reserve(threads);
        for (u32 t = 0; t < threads; ++t) pool.emplace_back(worker, t);
        for (std::thread& th : pool) th.join();
    }
    if (failed.load()) {
        return false;
    }
    // 2. ghep tuan tu
    for (usize i = 0; i < count; ++i) {
        const Item& it = m_items[i];
        PakEntry e;
        e.id = it.id;
        e.type = static_cast<u16>(it.type);
        e.rawSize = static_cast<u32>(it.blob.size());
        e.pathOffset = it.pathOffset;
        e.contentHash = hashBytes(it.blob.data(), it.blob.size());
        // can 16 byte de cast truc tiep sau khi doc (khi khong nen)
        while (out.size() % 16 != 0) {
            out.pushBack(0);
        }
        e.offset = out.size();
        const u8* payload = it.blob.data();
        usize payloadSize = it.blob.size();
        e.compression = static_cast<u8>(PakCompression::None);
        if (!packed[i].empty()) {
            payload = packed[i].data();
            payloadSize = packed[i].size();
            e.compression = static_cast<u8>(PakCompression::Zstd);
        }
        e.compressedSize = static_cast<u32>(payloadSize);
        if (payloadSize) {
            const usize at = out.size();
            out.resize(at + payloadSize);
            std::memcpy(out.data() + at, payload, payloadSize);
        }
        table.pushBack(e);
    }
    while (out.size() % 16 != 0) {
        out.pushBack(0);
    }
    PakHeader h;
    h.sourceClass = static_cast<u8>(m_sourceClass);
    h.entryCount = static_cast<u32>(table.size());
    h.tableOffset = out.size();
    if (!table.empty()) {
        const usize at = out.size();
        out.resize(at + table.size() * sizeof(PakEntry));
        std::memcpy(out.data() + at, table.data(), table.size() * sizeof(PakEntry));
    }
    h.stringsOffset = out.size();
    h.stringsSize = static_cast<u32>(m_strings.size());
    if (!m_strings.empty()) {
        const usize at = out.size();
        out.resize(at + m_strings.size());
        std::memcpy(out.data() + at, m_strings.data(), m_strings.size());
    }
    h.contentHash = hashBytes(table.data(), table.size() * sizeof(PakEntry));
    std::memcpy(out.data(), &h, sizeof(PakHeader));
    return true;
}

bool PakWriter::writeFile(const char* path) {
    Vector<u8> bytes;
    if (!build(bytes)) {
        return false;
    }
    if (!platform::writeFileAtomic(path, bytes.span())) { // an toan khi viewer dang map pak nay (hot-reload)
        TE_LOG_ERROR("pak", "Khong ghi duoc '%s'", path);
        return false;
    }
    return true;
}

} // namespace te::resource
