#pragma once
// Doc pak (runtime) va ghi pak (cooker/test).
// Doc co 3 che do: Mapped (mmap, trang nap khi cham, OS tu tha; mac dinh), Stream (pread tung entry vao scratch
// cua yeu cau, khong giu gi trong RAM ngoai table), Memory (copy ca file; test/asset nhung).
#include <te/core/containers/hash_map.h>
#include <te/core/containers/vector.h>
#include <te/platform/platform.h>
#include <te/resource/asset_format.h>

namespace te::resource {

enum class PakOpenMode : u8 { Auto = 0, Mapped, Stream, Memory };
TE_API const char* pakOpenModeName(PakOpenMode m) noexcept;

// Nguon byte nen cua 1 entry, lay 1 lan tren main thread, dung tren worker (on dinh khi pak con mo).
struct PakEntrySource {
    const u8* bytes = nullptr; // Mapped/Memory: tro thang vao du lieu
    platform::FileHandle file; // Stream: doc tai offset
    u64 offset = 0;
    bool mapped = false; // bytes thuoc vung map: sau khi giai nen tha trang (releaseMappedPages)
};

class PakFile {
public:
    PakFile() = default;
    ~PakFile() { close(); }
    TE_NONCOPYABLE(PakFile);
    TE_API PakFile(PakFile&& o) noexcept;
    TE_API PakFile& operator=(PakFile&& o) noexcept;

    // Mo file tu disk va kiem tra header/table. allowReference=false -> tu choi pak Reference.
    // Auto: Mapped, khong map duoc -> Stream.
    TE_API bool open(const char* path, bool allowReference, PakOpenMode mode = PakOpenMode::Auto);
    // Pak nam trong file da mo tai [offset, offset + size) (vd APK assets qua AAsset_openFileDescriptor64).
    // PakFile so huu file (dong khi close). Memory -> doc ca vung vao RAM roi dong file.
    TE_API bool openFromFile(platform::FileHandle file, u64 offset, u64 size, bool allowReference,
                             PakOpenMode mode = PakOpenMode::Auto, const char* debugName = "<file>");
    // Dung bo nho co san. copy=false: muon vung bytes (phai song lau hon PakFile).
    TE_API bool openFromMemory(Span<const u8> bytes, bool allowReference, bool copy = true);
    TE_API void close();
    bool isOpen() const noexcept { return m_opened; }
    PakOpenMode mode() const noexcept { return m_mode; }
    u64 fileSize() const noexcept { return m_size; }
    // Byte dang chiem heap vi pak (Memory copy). Mapped/Stream: 0 (mapped tinh rieng qua mappedBytes()).
    u64 residentBytes() const noexcept { return m_bytes.size(); }
    u64 mappedBytes() const noexcept { return m_mapping.size; }

    const PakHeader& header() const noexcept { return m_header; }
    Span<const PakEntry> entries() const noexcept { return m_entries.span(); }
    TE_API const PakEntry* find(AssetId id) const noexcept;
    TE_API const char* entryPath(const PakEntry& e) const noexcept;
    // Giai nen entry vao out (resize ve rawSize). false neu hong.
    TE_API bool read(const PakEntry& e, Vector<u8>& out) const;
    TE_API PakEntrySource entrySource(const PakEntry& e) const noexcept;
    // Giai nen tu nguon (thread-safe, khong dung trang thai PakFile). Stream: doc nen vao scratch truoc.
    TE_API static bool decodeEntry(const PakEntry& e, const PakEntrySource& src, Vector<u8>& scratch, Vector<u8>& out,
                                   const char* debugName);
    // Giai nen tu vung byte nen co san.
    TE_API static bool decodeEntry(const PakEntry& e, Span<const u8> src, Vector<u8>& out, const char* debugName);
    const char* path() const noexcept { return m_path; }

private:
    bool parse(bool allowReference);
    bool readRange(u64 offset, void* dst, usize size) const;
    void moveFrom(PakFile& o) noexcept;

    PakOpenMode m_mode = PakOpenMode::Memory;
    platform::FileHandle m_file;
    platform::FileMapping m_mapping;
    u64 m_offset = 0; // dau pak trong file
    u64 m_size = 0;   // kich thuoc pak
    const u8* m_data = nullptr; // Mapped/Memory: dau pak
    Vector<u8> m_bytes;         // Memory copy
    Vector<PakEntry> m_entries;
    Vector<char> m_strings;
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
    PakWriter(PakWriter&&) noexcept = default;
    PakWriter& operator=(PakWriter&&) noexcept = default;

    void setSourceClass(SourceClass sc) noexcept { m_sourceClass = sc; }
    void setCompression(PakCompression c, int zstdLevel = 19) noexcept {
        m_compression = c;
        m_zstdLevel = zstdLevel;
    }
    // So thread nen zstd trong build() (moi asset nen doc lap -> ket qua byte giong het 1 thread). 0/1 = tuan tu.
    void setThreads(u32 n) noexcept { m_threads = n; }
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
    u32 m_threads = 1;
    u64 m_rawBytes = 0;
};

} // namespace te::resource
