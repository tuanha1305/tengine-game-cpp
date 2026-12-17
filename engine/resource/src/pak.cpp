#include <te/resource/pak.h>

#include <te/core/assert.h>
#include <te/core/hash.h>
#include <te/core/log.h>
#include <te/platform/platform.h>

#include <zstd.h>

#include <cstring>

namespace te::resource {

// ---------------------------------------------------------------------------
// PakFile
// ---------------------------------------------------------------------------
bool PakFile::open(const char* path, bool allowReference) {
    close();
    if (!platform::readFile(path, m_bytes)) {
        TE_LOG_ERROR("pak", "Khong doc duoc '%s'", path);
        return false;
    }
    std::strncpy(m_path, path, sizeof(m_path) - 1);
    return parse(allowReference);
}

bool PakFile::openFromMemory(Span<const u8> bytes, bool allowReference) {
    close();
    m_bytes.resize(bytes.size());
    if (!bytes.empty()) {
        std::memcpy(m_bytes.data(), bytes.data(), bytes.size());
    }
    std::strncpy(m_path, "<memory>", sizeof(m_path) - 1);
    return parse(allowReference);
}

void PakFile::close() {
    m_bytes.clear();
    m_entries.clear();
    m_index.clear();
    m_header = PakHeader{};
    m_path[0] = '\0';
    m_opened = false;
}

bool PakFile::parse(bool allowReference) {
    if (m_bytes.size() < sizeof(PakHeader)) {
        TE_LOG_ERROR("pak", "'%s': file qua nho", m_path);
        return false;
    }
    std::memcpy(&m_header, m_bytes.data(), sizeof(PakHeader));
    if (m_header.magic != kPakMagic || m_header.version != kPakVersion) {
        TE_LOG_ERROR("pak", "'%s': magic/version sai (%08x v%u)", m_path, m_header.magic, m_header.version);
        return false;
    }
    if (m_header.sourceClass == static_cast<u8>(SourceClass::Reference) && !allowReference) {
        TE_LOG_ERROR("pak", "'%s': pak chua asset Reference, bi tu choi trong build nay (docs/06 §0)", m_path);
        return false;
    }
    const u64 tableBytes = static_cast<u64>(m_header.entryCount) * sizeof(PakEntry);
    if (m_header.tableOffset + tableBytes > m_bytes.size() ||
        m_header.stringsOffset + m_header.stringsSize > m_bytes.size()) {
        TE_LOG_ERROR("pak", "'%s': table/string ngoai file", m_path);
        return false;
    }
    m_entries.resize(m_header.entryCount);
    if (tableBytes) {
        std::memcpy(m_entries.data(), m_bytes.data() + m_header.tableOffset, static_cast<usize>(tableBytes));
    }
    m_index.reserve(m_header.entryCount);
    for (u32 i = 0; i < m_header.entryCount; ++i) {
        const PakEntry& e = m_entries[i];
        if (e.offset + e.compressedSize > m_bytes.size() || e.pathOffset >= m_header.stringsSize) {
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
    if (!m_opened || e.pathOffset >= m_header.stringsSize) {
        return "";
    }
    return reinterpret_cast<const char*>(m_bytes.data() + m_header.stringsOffset + e.pathOffset);
}

bool PakFile::read(const PakEntry& e, Vector<u8>& out) const {
    return decodeEntry(e, entryBytes(e), out, entryPath(e));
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
    Vector<u8> scratch;
    for (usize i = 0; i < m_items.size(); ++i) {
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
        if (m_compression == PakCompression::Zstd && payloadSize >= 64) {
            scratch.resize(ZSTD_compressBound(payloadSize));
            const usize n = ZSTD_compress(scratch.data(), scratch.size(), payload, payloadSize, m_zstdLevel);
            if (ZSTD_isError(n)) {
                TE_LOG_ERROR("pak", "zstd compress loi: %s", ZSTD_getErrorName(n));
                return false;
            }
            if (n < payloadSize) { // chi giu neu that su nho hon
                payload = scratch.data();
                payloadSize = n;
                e.compression = static_cast<u8>(PakCompression::Zstd);
            }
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
    if (!platform::writeFile(path, bytes.span())) {
        TE_LOG_ERROR("pak", "Khong ghi duoc '%s'", path);
        return false;
    }
    return true;
}

} // namespace te::resource
