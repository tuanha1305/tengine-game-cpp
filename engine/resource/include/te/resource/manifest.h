#pragma once
// Manifest bo pak (xem asset_format.h): doc (ManifestView) va ghi bo pak theo zone (PakSetWriter).
#include <te/core/containers/hash_map.h>
#include <te/core/containers/vector.h>
#include <te/resource/asset_format.h>
#include <te/resource/pak.h>

namespace te::resource {

// View manifest tren blob (khong copy; blob phai song lau hon view).
struct ManifestView {
    const ManifestHeader* header = nullptr;
    Span<const u8> blob;

    TE_API static ManifestView parse(Span<const u8> b) noexcept;
    bool valid() const noexcept { return header != nullptr; }
    Span<const ManifestPak> paks() const noexcept {
        return Span<const ManifestPak>(reinterpret_cast<const ManifestPak*>(blob.data() + header->paksOffset),
                                       header->pakCount);
    }
    Span<const ManifestAsset> assets() const noexcept {
        return Span<const ManifestAsset>(reinterpret_cast<const ManifestAsset*>(blob.data() + header->assetsOffset),
                                         header->assetCount);
    }
    Span<const ManifestScene> scenes() const noexcept {
        return Span<const ManifestScene>(reinterpret_cast<const ManifestScene*>(blob.data() + header->scenesOffset),
                                         header->sceneCount);
    }
    Span<const u16> deps() const noexcept {
        return Span<const u16>(reinterpret_cast<const u16*>(blob.data() + header->depsOffset), header->depCount);
    }
    const char* string(u32 offset) const noexcept {
        return offset < header->stringsSize ? reinterpret_cast<const char*>(blob.data() + header->stringsOffset + offset)
                                            : "";
    }
    const char* pakName(u32 i) const noexcept { return string(paks()[i].nameOffset); }
    // Pak ma scene can (index vao paks()).
    Span<const u16> sceneDeps(const ManifestScene& s) const noexcept {
        return Span<const u16>(deps().data() + s.firstDep, s.depCount);
    }
    TE_API const ManifestScene* findScene(AssetId sceneId) const noexcept;
    TE_API const ManifestAsset* findAsset(AssetId id) const noexcept; // tuyen tinh (dung HashMap o ResourceSystem)
};

// Ghi bo pak theo zone: moi asset Scene = 1 zone -> pak "<zone>.pak"; asset ma >= 2 zone (hoac khong zone nao)
// dung chung -> "<base>_shared.pak"; kem "<base>.manifest". Phu thuoc tinh tu blob: scene -> mesh/material,
// material -> texture.
class PakSetWriter {
public:
    PakSetWriter() = default;
    TE_NONCOPYABLE(PakSetWriter);

    void setSourceClass(SourceClass sc) noexcept { m_sourceClass = sc; }
    void setCompression(PakCompression c, int zstdLevel = 19) noexcept {
        m_compression = c;
        m_zstdLevel = zstdLevel;
    }
    // Khi chi co 1 zone: gop het vao 1 pak "<zone>.pak" (khong tao pak chung). Mac dinh bat.
    void setThreads(u32 n) noexcept { m_threads = n; } // thread nen zstd moi pak (PakWriter::setThreads)
    void setSingleZoneMerges(bool on) noexcept { m_singleZoneMerges = on; }
    // Ep tat ca vao 1 pak "<base>.pak" du nhieu zone (manifest van ghi, moi zone phu thuoc pak do).
    void setForceSingle(bool on) noexcept { m_forceSingle = on; }

    TE_API bool add(const char* logicalPath, AssetType type, Span<const u8> blob);
    bool contains(AssetId id) const noexcept { return m_index.contains(id); }
    u32 count() const noexcept { return static_cast<u32>(m_items.size()); }
    u64 rawBytes() const noexcept { return m_rawBytes; }

    struct PakOut {
        char name[128] = {}; // ten file
        Vector<u8> bytes;
        u32 assets = 0;
        bool shared = false;
    };
    struct Output {
        Vector<PakOut> paks;
        Vector<u8> manifest;
        u32 zones = 0, sharedAssets = 0;
    };
    // Chia pak + build manifest. baseName: ten pak chung / manifest.
    TE_API bool build(const char* baseName, Output& out);
    // build + ghi "<dir>/<pak>" va "<dir>/<baseName>.manifest". out (tuy chon) nhan ket qua.
    TE_API bool writeFiles(const char* dir, const char* baseName, Output* out = nullptr);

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
    bool m_singleZoneMerges = true;
    bool m_forceSingle = false;
    u64 m_rawBytes = 0;
};

} // namespace te::resource
