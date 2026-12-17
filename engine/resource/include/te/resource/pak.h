#pragma once
// Doc pak (runtime) va ghi pak (cooker/test). Doc: nap toan bo file vao RAM (Phase 1: mmap/stream sau).
#include <te/core/containers/hash_map.h>
#include <te/core/containers/vector.h>
#include <te/resource/asset_format.h>

namespace te::resource {

class PakFile {
public:
    PakFile() = default;
    ~PakFile() = default;
    TE_NONCOPYABLE(PakFile);
    PakFile(PakFile&&) noexcept = default;
    PakFile& operator=(PakFile&&) noexcept = default;

    // Doc file tu disk va kiem tra header/table. allowReference=false -> tu choi pak Reference.
    TE_API bool open(const char* path, bool allowReference);
    // Dung bo nho co san (vd test, asset nhung). Copy du lieu.
    TE_API bool openFromMemory(Span<const u8> bytes, bool allowReference);
    TE_API void close();
    bool isOpen() const noexcept { return !m_entries.empty() || m_opened; }

    const PakHeader& header() const noexcept { return m_header; }
    Span<const PakEntry> entries() const noexcept { return m_entries.span(); }
    TE_API const PakEntry* find(AssetId id) const noexcept;
    TE_API const char* entryPath(const PakEntry& e) const noexcept;
    // Giai nen entry vao out (resize ve rawSize). false neu hong.
    TE_API bool read(const PakEntry& e, Vector<u8>& out) const;
    // Vung byte nen cua entry (on dinh khi pak con mo; worker giu con tro nay de giai nen ngoai main thread).
    Span<const u8> entryBytes(const PakEntry& e) const noexcept {
        return Span<const u8>(m_bytes.data() + e.offset, e.compressedSize);
    }
    // Giai nen tu vung byte da lay bang entryBytes (thread-safe, khong dung trang thai PakFile). debugName de log.
    TE_API static bool decodeEntry(const PakEntry& e, Span<const u8> src, Vector<u8>& out, const char* debugName);
    const char* path() const noexcept { return m_path; }

private:
    bool parse(bool allowReference);
    Vector<u8> m_bytes;
    Vector<PakEntry> m_entries;
    HashMap<AssetId, u32> m_index;
    PakHeader m_header;
    char m_path[260] = {};
    bool m_opened = false;
};

// Ghi pak: them asset (blob da serialize), chon nen, ghi ra file/buffer.
class PakWriter {
public:
    PakWriter() = default;
    ~PakWriter() = default;
    TE_NONCOPYABLE(PakWriter);

    void setSourceClass(SourceClass sc) noexcept { m_sourceClass = sc; }
    void setCompression(PakCompression c, int zstdLevel = 19) noexcept {
        m_compression = c;
        m_zstdLevel = zstdLevel;
    }
    // Them asset; logicalPath dung de tinh id va luu debug. Tra ve false neu trung id.
    TE_API bool add(const char* logicalPath, AssetType type, Span<const u8> blob);
    TE_API bool contains(AssetId id) const noexcept { return m_index.contains(id); }
    u32 count() const noexcept { return static_cast<u32>(m_items.size()); }

    // Serialize toan bo pak vao out. Tra ve tong byte nen.
    TE_API bool build(Vector<u8>& out);
    TE_API bool writeFile(const char* path);

    u64 rawBytes() const noexcept { return m_rawBytes; }

private:
    struct Item {
        AssetId id;
        AssetType type;
        u32 pathOffset;
        Vector<u8> blob;
    };
    Vector<Item> m_items;
    Vector<char> m_strings;
    HashMap<AssetId, u32> m_index;
    SourceClass m_sourceClass = SourceClass::Production;
    PakCompression m_compression = PakCompression::Zstd;
    int m_zstdLevel = 19;
    u64 m_rawBytes = 0;
};

} // namespace te::resource
