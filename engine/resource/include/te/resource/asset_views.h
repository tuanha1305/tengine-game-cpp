#pragma once
// View chi-doc (khong copy) len blob asset da nap: kiem tra header + offset, tra ve con tro vao blob.
#include <te/core/containers/span.h>
#include <te/resource/asset_format.h>

#include <cstring>

namespace te::resource {

namespace detail {
inline bool checkHeader(Span<const u8> blob, AssetType type, usize minSize) noexcept {
    if (blob.size() < sizeof(AssetHeader) || blob.size() < minSize) {
        return false;
    }
    AssetHeader h;
    std::memcpy(&h, blob.data(), sizeof(h));
    return h.magic == kAssetMagic && h.version == kAssetVersion && h.type == static_cast<u16>(type) &&
           h.size == blob.size();
}
} // namespace detail

struct TextureView {
    const TextureHeader* header = nullptr;
    Span<const u8> blob;
    bool valid() const noexcept { return header != nullptr; }
    static TextureView parse(Span<const u8> b) noexcept {
        TextureView v;
        if (!detail::checkHeader(b, AssetType::Texture, sizeof(TextureHeader))) {
            return v;
        }
        const auto* h = reinterpret_cast<const TextureHeader*>(b.data());
        if (h->mipCount == 0 || h->mipCount > kTextureMaxMips) {
            return v;
        }
        for (u32 i = 0; i < h->mipCount; ++i) {
            if (static_cast<u64>(h->mipOffset[i]) + h->mipSize[i] > b.size()) {
                return v;
            }
        }
        v.header = h;
        v.blob = b;
        return v;
    }
    Span<const u8> mip(u32 level) const noexcept {
        return Span<const u8>(blob.data() + header->mipOffset[level], header->mipSize[level]);
    }
};

struct MeshView {
    const MeshHeader* header = nullptr;
    Span<const u8> blob;
    bool valid() const noexcept { return header != nullptr; }
    static MeshView parse(Span<const u8> b) noexcept {
        MeshView v;
        if (!detail::checkHeader(b, AssetType::Mesh, sizeof(MeshHeader))) {
            return v;
        }
        const auto* h = reinterpret_cast<const MeshHeader*>(b.data());
        const u32 stride = meshVertexStride(h->header.flags);
        const u64 vbEnd = static_cast<u64>(h->vertexDataOffset) + static_cast<u64>(h->vertexCount) * stride;
        const u32 isz = (h->header.flags & MeshFlag_Index32) ? 4u : 2u;
        const u64 ibEnd = static_cast<u64>(h->indexDataOffset) + static_cast<u64>(h->indexCount) * isz;
        if (h->vertexStride != stride || vbEnd > b.size() || ibEnd > b.size() || h->lodCount == 0 ||
            h->lodCount > kMeshMaxLods) {
            return v;
        }
        for (u32 i = 0; i < h->lodCount; ++i) {
            if (static_cast<u64>(h->lods[i].indexOffset) + h->lods[i].indexCount > h->indexCount) {
                return v;
            }
        }
        v.header = h;
        v.blob = b;
        return v;
    }
    Span<const u8> vertexData() const noexcept {
        return Span<const u8>(blob.data() + header->vertexDataOffset,
                              static_cast<usize>(header->vertexCount) * header->vertexStride);
    }
    Span<const u8> indexData() const noexcept {
        const u32 isz = (header->header.flags & MeshFlag_Index32) ? 4u : 2u;
        return Span<const u8>(blob.data() + header->indexDataOffset, static_cast<usize>(header->indexCount) * isz);
    }
};

struct MaterialView {
    const MaterialHeader* header = nullptr;
    bool valid() const noexcept { return header != nullptr; }
    static MaterialView parse(Span<const u8> b) noexcept {
        MaterialView v;
        if (detail::checkHeader(b, AssetType::Material, sizeof(MaterialHeader))) {
            v.header = reinterpret_cast<const MaterialHeader*>(b.data());
        }
        return v;
    }
};

struct SceneView {
    const SceneHeader* header = nullptr;
    Span<const u8> blob;
    bool valid() const noexcept { return header != nullptr; }
    static SceneView parse(Span<const u8> b) noexcept {
        SceneView v;
        if (!detail::checkHeader(b, AssetType::Scene, sizeof(SceneHeader))) {
            return v;
        }
        const auto* h = reinterpret_cast<const SceneHeader*>(b.data());
        const u64 nodesEnd = static_cast<u64>(h->nodesOffset) + static_cast<u64>(h->nodeCount) * sizeof(SceneNode);
        const u64 rendEnd =
            static_cast<u64>(h->renderablesOffset) + static_cast<u64>(h->renderableCount) * sizeof(SceneRenderable);
        const u64 strEnd = static_cast<u64>(h->stringsOffset) + h->stringsSize;
        const u64 cellEnd = static_cast<u64>(h->cellsOffset) + static_cast<u64>(h->cellCount) * sizeof(SceneCell);
        if (nodesEnd > b.size() || rendEnd > b.size() || strEnd > b.size() || h->stringsSize == 0 ||
            cellEnd > b.size()) {
            return v;
        }
        for (u32 i = 0; i < h->cellCount; ++i) {
            const SceneCell& c = reinterpret_cast<const SceneCell*>(b.data() + h->cellsOffset)[i];
            if (static_cast<u64>(c.firstRenderable) + c.renderableCount > h->renderableCount ||
                static_cast<u64>(c.firstHlod) + c.hlodCount > h->renderableCount ||
                (c.parent != kSceneNoCell && (c.parent >= h->cellCount || c.parent == i))) {
                return v;
            }
        }
        if (h->pvsOffset) {
            const u64 pvsEnd = static_cast<u64>(h->pvsOffset) + static_cast<u64>(h->cellCount) * h->pvsStride;
            if (pvsEnd > b.size() || static_cast<u64>(h->pvsStride) * 8u < h->cellCount) {
                return v;
            }
        }
        v.header = h;
        v.blob = b;
        return v;
    }
    Span<const SceneNode> nodes() const noexcept {
        return Span<const SceneNode>(reinterpret_cast<const SceneNode*>(blob.data() + header->nodesOffset),
                                     header->nodeCount);
    }
    bool hasPvs() const noexcept { return header->pvsOffset != 0; }
    // Hang PVS cua cell i (pvsStride byte) hoac nullptr.
    const u8* pvsRow(u32 cell) const noexcept {
        return header->pvsOffset && cell < header->cellCount
                   ? blob.data() + header->pvsOffset + static_cast<usize>(cell) * header->pvsStride
                   : nullptr;
    }
    static bool pvsBit(const u8* row, u32 cell) noexcept { return row == nullptr || (row[cell >> 3] >> (cell & 7)) & 1u; }
    Span<const SceneRenderable> renderables() const noexcept {
        return Span<const SceneRenderable>(
            reinterpret_cast<const SceneRenderable*>(blob.data() + header->renderablesOffset),
            header->renderableCount);
    }
    Span<const SceneCell> cells() const noexcept {
        return Span<const SceneCell>(reinterpret_cast<const SceneCell*>(blob.data() + header->cellsOffset),
                                     header->cellCount);
    }
    const char* nodeName(const SceneNode& n) const noexcept {
        return n.nameOffset < header->stringsSize
                   ? reinterpret_cast<const char*>(blob.data() + header->stringsOffset + n.nameOffset)
                   : "";
    }
};

} // namespace te::resource
