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

struct SkeletonView {
    const SkeletonHeader* header = nullptr;
    Span<const u8> blob;
    bool valid() const noexcept { return header != nullptr; }
    static SkeletonView parse(Span<const u8> b) noexcept {
        SkeletonView v;
        if (!detail::checkHeader(b, AssetType::Skeleton, sizeof(SkeletonHeader))) {
            return v;
        }
        const auto* h = reinterpret_cast<const SkeletonHeader*>(b.data());
        const u64 jEnd = static_cast<u64>(h->jointsOffset) + static_cast<u64>(h->jointCount) * sizeof(SkeletonJoint);
        const u64 ibEnd = static_cast<u64>(h->inverseBindOffset) + static_cast<u64>(h->jointCount) * sizeof(float3x4);
        const u64 strEnd = static_cast<u64>(h->stringsOffset) + h->stringsSize;
        if (h->jointCount == 0 || h->jointCount > kSkeletonMaxJoints || jEnd > b.size() || ibEnd > b.size() ||
            strEnd > b.size() || (h->jointsOffset & 15u) || (h->inverseBindOffset & 15u)) {
            return v;
        }
        const auto* joints = reinterpret_cast<const SkeletonJoint*>(b.data() + h->jointsOffset);
        for (u32 i = 0; i < h->jointCount; ++i) {
            if (joints[i].parent != kSkeletonNoParent && joints[i].parent >= i) {
                return v; // cha phai truoc con
            }
        }
        v.header = h;
        v.blob = b;
        return v;
    }
    u32 jointCount() const noexcept { return header->jointCount; }
    Span<const SkeletonJoint> joints() const noexcept {
        return Span<const SkeletonJoint>(reinterpret_cast<const SkeletonJoint*>(blob.data() + header->jointsOffset),
                                         header->jointCount);
    }
    Span<const float3x4> inverseBind() const noexcept {
        return Span<const float3x4>(reinterpret_cast<const float3x4*>(blob.data() + header->inverseBindOffset),
                                    header->jointCount);
    }
    const char* jointName(const SkeletonJoint& j) const noexcept {
        return j.nameOffset < header->stringsSize
                   ? reinterpret_cast<const char*>(blob.data() + header->stringsOffset + j.nameOffset)
                   : "";
    }
};

struct AnimationView {
    const AnimationHeader* header = nullptr;
    Span<const u8> blob;
    bool valid() const noexcept { return header != nullptr; }
    static AnimationView parse(Span<const u8> b) noexcept {
        AnimationView v;
        if (!detail::checkHeader(b, AssetType::Animation, sizeof(AnimationHeader))) {
            return v;
        }
        const auto* h = reinterpret_cast<const AnimationHeader*>(b.data());
        const u64 tEnd = static_cast<u64>(h->tracksOffset) + static_cast<u64>(h->trackCount) * sizeof(AnimationTrack);
        const u64 strEnd = static_cast<u64>(h->stringsOffset) + h->stringsSize;
        if (h->frameCount == 0 || h->frameRate <= 0.0f || h->duration < 0.0f || tEnd > b.size() || strEnd > b.size() ||
            (h->tracksOffset & 7u)) {
            return v;
        }
        const auto* tracks = reinterpret_cast<const AnimationTrack*>(b.data() + h->tracksOffset);
        const u64 n = h->frameCount;
        for (u32 i = 0; i < h->trackCount; ++i) {
            const AnimationTrack& t = tracks[i];
            if ((t.flags & AnimTrack_Translation) &&
                (static_cast<u64>(t.translationOffset) + n * 12u > b.size() || (t.translationOffset & 3u))) {
                return v;
            }
            if ((t.flags & AnimTrack_Rotation) &&
                (static_cast<u64>(t.rotationOffset) + n * 8u > b.size() || (t.rotationOffset & 1u))) {
                return v;
            }
            if ((t.flags & AnimTrack_Scale) &&
                (static_cast<u64>(t.scaleOffset) + n * 12u > b.size() || (t.scaleOffset & 3u))) {
                return v;
            }
        }
        v.header = h;
        v.blob = b;
        return v;
    }
    Span<const AnimationTrack> tracks() const noexcept {
        return Span<const AnimationTrack>(reinterpret_cast<const AnimationTrack*>(blob.data() + header->tracksOffset),
                                          header->trackCount);
    }
    // float3 frame f cua track (translation/scale)
    float3 translation(const AnimationTrack& t, u32 f) const noexcept {
        float3 r;
        std::memcpy(&r, blob.data() + t.translationOffset + static_cast<usize>(f) * 12u, 12);
        return r;
    }
    float3 scale(const AnimationTrack& t, u32 f) const noexcept {
        float3 r;
        std::memcpy(&r, blob.data() + t.scaleOffset + static_cast<usize>(f) * 12u, 12);
        return r;
    }
    void rotationRaw(const AnimationTrack& t, u32 f, i16 out[4]) const noexcept {
        std::memcpy(out, blob.data() + t.rotationOffset + static_cast<usize>(f) * 8u, 8);
    }
    const char* name() const noexcept {
        return header->nameOffset < header->stringsSize
                   ? reinterpret_cast<const char*>(blob.data() + header->stringsOffset + header->nameOffset)
                   : "";
    }
    const char* trackName(const AnimationTrack& t) const noexcept {
        return t.nameOffset < header->stringsSize
                   ? reinterpret_cast<const char*>(blob.data() + header->stringsOffset + t.nameOffset)
                   : "";
    }
};


struct CollisionView {
    const CollisionHeader* header = nullptr;
    Span<const u8> blob;
    bool valid() const noexcept { return header != nullptr; }
    static CollisionView parse(Span<const u8> b) noexcept {
        CollisionView v;
        if (!detail::checkHeader(b, AssetType::Collision, sizeof(CollisionHeader))) {
            return v;
        }
        const auto* h = reinterpret_cast<const CollisionHeader*>(b.data());
        auto fits = [&](u32 off, u64 count, usize elem, u32 align) {
            return (off % align) == 0 && static_cast<u64>(off) + count * elem <= b.size();
        };
        if (!fits(h->shapesOffset, h->shapeCount, sizeof(CollisionShape), 4) ||
            !fits(h->instancesOffset, h->instanceCount, sizeof(CollisionInstance), 4) ||
            !fits(h->verticesOffset, h->vertexCount, sizeof(CollisionVertex), 2) ||
            !fits(h->indicesOffset, h->indexCount, sizeof(u32), 4) ||
            !fits(h->nodesOffset, h->nodeCount, sizeof(CollisionBvhNode), 4) ||
            !fits(h->topNodesOffset, h->topNodeCount, sizeof(CollisionBvhNode), 4) ||
            !fits(h->instanceOrderOffset, h->instanceCount, sizeof(u32), 4)) {
            return v;
        }
        const auto* sh = reinterpret_cast<const CollisionShape*>(b.data() + h->shapesOffset);
        for (u32 i = 0; i < h->shapeCount; ++i) {
            if (static_cast<u64>(sh[i].vertexOffset) + sh[i].vertexCount > h->vertexCount ||
                static_cast<u64>(sh[i].indexOffset) + static_cast<u64>(sh[i].triangleCount) * 3 > h->indexCount ||
                static_cast<u64>(sh[i].nodeOffset) + sh[i].nodeCount > h->nodeCount) {
                return v;
            }
        }
        const auto* in = reinterpret_cast<const CollisionInstance*>(b.data() + h->instancesOffset);
        for (u32 i = 0; i < h->instanceCount; ++i) {
            if (in[i].shape >= h->shapeCount) return v;
        }
        v.header = h;
        v.blob = b;
        return v;
    }
    Span<const CollisionShape> shapes() const noexcept {
        return {reinterpret_cast<const CollisionShape*>(blob.data() + header->shapesOffset), header->shapeCount};
    }
    Span<const CollisionInstance> instances() const noexcept {
        return {reinterpret_cast<const CollisionInstance*>(blob.data() + header->instancesOffset), header->instanceCount};
    }
    Span<const CollisionVertex> vertices() const noexcept {
        return {reinterpret_cast<const CollisionVertex*>(blob.data() + header->verticesOffset), header->vertexCount};
    }
    Span<const u32> indices() const noexcept {
        return {reinterpret_cast<const u32*>(blob.data() + header->indicesOffset), header->indexCount};
    }
    Span<const CollisionBvhNode> nodes() const noexcept {
        return {reinterpret_cast<const CollisionBvhNode*>(blob.data() + header->nodesOffset), header->nodeCount};
    }
    Span<const CollisionBvhNode> topNodes() const noexcept {
        return {reinterpret_cast<const CollisionBvhNode*>(blob.data() + header->topNodesOffset), header->topNodeCount};
    }
    Span<const u32> instanceOrder() const noexcept {
        return {reinterpret_cast<const u32*>(blob.data() + header->instanceOrderOffset), header->instanceCount};
    }
};

struct NavMeshView {
    const NavMeshHeader* header = nullptr;
    Span<const u8> blob;
    bool valid() const noexcept { return header != nullptr; }
    static NavMeshView parse(Span<const u8> b) noexcept {
        NavMeshView v;
        if (!detail::checkHeader(b, AssetType::NavMesh, sizeof(NavMeshHeader))) {
            return v;
        }
        const auto* h = reinterpret_cast<const NavMeshHeader*>(b.data());
        if ((h->dataOffset & 7u) || h->dataSize == 0 || static_cast<u64>(h->dataOffset) + h->dataSize > b.size()) {
            return v;
        }
        v.header = h;
        v.blob = b;
        return v;
    }
    Span<const u8> data() const noexcept { return {blob.data() + header->dataOffset, header->dataSize}; }
};

struct AudioClipView {
    const AudioClipHeader* header = nullptr;
    Span<const u8> blob;
    bool valid() const noexcept { return header != nullptr; }
    static AudioClipView parse(Span<const u8> b) noexcept {
        AudioClipView v;
        if (!detail::checkHeader(b, AssetType::AudioClip, sizeof(AudioClipHeader))) {
            return v;
        }
        const auto* h = reinterpret_cast<const AudioClipHeader*>(b.data());
        if (static_cast<u64>(h->dataOffset) + h->dataSize > b.size() || h->dataSize == 0 || h->channels == 0 ||
            h->codec > AudioCodec_Wav) {
            return v;
        }
        v.header = h;
        v.blob = b;
        return v;
    }
    Span<const u8> data() const noexcept { return {blob.data() + header->dataOffset, header->dataSize}; }
    f32 durationSec() const noexcept {
        return header->sampleRate ? static_cast<f32>(header->frames) / static_cast<f32>(header->sampleRate) : 0.0f;
    }
};

struct AudioBankView {
    const AudioBankHeader* header = nullptr;
    Span<const u8> blob;
    bool valid() const noexcept { return header != nullptr; }
    static AudioBankView parse(Span<const u8> b) noexcept {
        AudioBankView v;
        if (!detail::checkHeader(b, AssetType::AudioBank, sizeof(AudioBankHeader))) {
            return v;
        }
        const auto* h = reinterpret_cast<const AudioBankHeader*>(b.data());
        if (static_cast<u64>(h->entriesOffset) + static_cast<u64>(h->count) * sizeof(AudioSourceEntry) > b.size() ||
            (h->entriesOffset & 7u) || static_cast<u64>(h->stringsOffset) + h->stringsSize > b.size() ||
            h->stringsSize == 0 || b[h->stringsOffset + h->stringsSize - 1] != 0 || h->zoneNameOffset >= h->stringsSize) {
            return v;
        }
        const auto* e = reinterpret_cast<const AudioSourceEntry*>(b.data() + h->entriesOffset);
        for (u32 i = 0; i < h->count; ++i) {
            if (e[i].nameOffset >= h->stringsSize) {
                return v;
            }
        }
        v.header = h;
        v.blob = b;
        return v;
    }
    Span<const AudioSourceEntry> entries() const noexcept {
        return Span<const AudioSourceEntry>(reinterpret_cast<const AudioSourceEntry*>(blob.data() + header->entriesOffset),
                                            header->count);
    }
    const char* string(u32 offset) const noexcept {
        return reinterpret_cast<const char*>(blob.data() + header->stringsOffset + offset);
    }
    const char* zoneName() const noexcept { return string(header->zoneNameOffset); }
};

struct ScriptView {
    const ScriptHeader* header = nullptr;
    Span<const u8> blob;
    bool valid() const noexcept { return header != nullptr; }
    static ScriptView parse(Span<const u8> b) noexcept {
        ScriptView v;
        if (!detail::checkHeader(b, AssetType::Script, sizeof(ScriptHeader))) {
            return v;
        }
        const auto* h = reinterpret_cast<const ScriptHeader*>(b.data());
        if (static_cast<u64>(h->bytecodeOffset) + h->bytecodeSize > b.size() || h->bytecodeSize == 0 ||
            static_cast<u64>(h->nameOffset) + h->nameSize > b.size() || h->nameSize == 0 || b[h->nameOffset + h->nameSize - 1] != 0) {
            return v;
        }
        v.header = h;
        v.blob = b;
        return v;
    }
    Span<const u8> bytecode() const noexcept { return {blob.data() + header->bytecodeOffset, header->bytecodeSize}; }
    const char* name() const noexcept { return reinterpret_cast<const char*>(blob.data() + header->nameOffset); }
};

struct SpawnTableView {
    const SpawnHeader* header = nullptr;
    Span<const u8> blob;
    bool valid() const noexcept { return header != nullptr; }
    static SpawnTableView parse(Span<const u8> b) noexcept {
        SpawnTableView v;
        if (!detail::checkHeader(b, AssetType::SpawnTable, sizeof(SpawnHeader))) {
            return v;
        }
        const auto* h = reinterpret_cast<const SpawnHeader*>(b.data());
        if (static_cast<u64>(h->entriesOffset) + static_cast<u64>(h->count) * sizeof(SpawnEntry) > b.size() ||
            (h->entriesOffset & 7u) || static_cast<u64>(h->stringsOffset) + h->stringsSize > b.size() ||
            h->stringsSize == 0 || b[h->stringsOffset + h->stringsSize - 1] != 0 || h->zoneNameOffset >= h->stringsSize) {
            return v;
        }
        const auto* e = reinterpret_cast<const SpawnEntry*>(b.data() + h->entriesOffset);
        for (u32 i = 0; i < h->count; ++i) {
            if (e[i].nameOffset >= h->stringsSize) {
                return v;
            }
        }
        v.header = h;
        v.blob = b;
        return v;
    }
    Span<const SpawnEntry> entries() const noexcept {
        return Span<const SpawnEntry>(reinterpret_cast<const SpawnEntry*>(blob.data() + header->entriesOffset),
                                      header->count);
    }
    const char* name(const SpawnEntry& e) const noexcept {
        return reinterpret_cast<const char*>(blob.data() + header->stringsOffset + e.nameOffset);
    }
    const char* zoneName() const noexcept {
        return reinterpret_cast<const char*>(blob.data() + header->stringsOffset + header->zoneNameOffset);
    }
};


struct FontView {
    const FontHeader* header = nullptr;
    Span<const u8> blob;
    bool valid() const noexcept { return header != nullptr; }
    static FontView parse(Span<const u8> b) noexcept {
        FontView v;
        if (!detail::checkHeader(b, AssetType::Font, sizeof(FontHeader))) {
            return v;
        }
        const auto* h = reinterpret_cast<const FontHeader*>(b.data());
        if (static_cast<u64>(h->dataOffset) + h->dataSize > b.size() || h->dataSize == 0 ||
            static_cast<u64>(h->nameOffset) + h->nameSize > b.size() || h->nameSize == 0 || b[h->nameOffset + h->nameSize - 1] != 0) {
            return v;
        }
        v.header = h;
        v.blob = b;
        return v;
    }
    Span<const u8> data() const noexcept { return blob.subspan(header->dataOffset, header->dataSize); }
    const char* name() const noexcept { return reinterpret_cast<const char*>(blob.data() + header->nameOffset); }
};

struct UiLayoutView {
    const UiLayoutHeader* header = nullptr;
    Span<const u8> blob;
    bool valid() const noexcept { return header != nullptr; }
    static UiLayoutView parse(Span<const u8> b) noexcept {
        UiLayoutView v;
        if (!detail::checkHeader(b, AssetType::UiLayout, sizeof(UiLayoutHeader))) {
            return v;
        }
        const auto* h = reinterpret_cast<const UiLayoutHeader*>(b.data());
        if (h->nodeCount == 0 || h->nodeCount >= kUiNoNode ||
            static_cast<u64>(h->nodesOffset) + static_cast<u64>(h->nodeCount) * sizeof(UiNodeData) > b.size() ||
            static_cast<u64>(h->bindingsOffset) + static_cast<u64>(h->bindingCount) * sizeof(UiBindingData) > b.size() ||
            static_cast<u64>(h->stringsOffset) + h->stringsSize > b.size() || h->stringsSize == 0 ||
            b[h->stringsOffset + h->stringsSize - 1] != 0 || h->nameOffset >= h->stringsSize) {
            return v;
        }
        v.header = h;
        v.blob = b;
        return v;
    }
    Span<const UiNodeData> nodes() const noexcept {
        return Span<const UiNodeData>(reinterpret_cast<const UiNodeData*>(blob.data() + header->nodesOffset), header->nodeCount);
    }
    Span<const UiBindingData> bindings() const noexcept {
        return Span<const UiBindingData>(reinterpret_cast<const UiBindingData*>(blob.data() + header->bindingsOffset),
                                         header->bindingCount);
    }
    const char* string(u32 offset) const noexcept {
        return reinterpret_cast<const char*>(blob.data() + header->stringsOffset + (offset < header->stringsSize ? offset : 0u));
    }
    const char* name() const noexcept { return string(header->nameOffset); }
};

struct VfxEffectView {
    const VfxEffectHeader* header = nullptr;
    Span<const u8> blob;
    bool valid() const noexcept { return header != nullptr; }
    static VfxEffectView parse(Span<const u8> b) noexcept {
        VfxEffectView v;
        if (!detail::checkHeader(b, AssetType::VfxEffect, sizeof(VfxEffectHeader))) {
            return v;
        }
        const auto* h = reinterpret_cast<const VfxEffectHeader*>(b.data());
        if (h->emitterCount == 0 || h->emitterCount > 64 ||
            static_cast<u64>(h->emittersOffset) + static_cast<u64>(h->emitterCount) * sizeof(VfxEmitterData) > b.size() ||
            h->nameSize == 0 || static_cast<u64>(h->nameOffset) + h->nameSize > b.size() || b[h->nameOffset + h->nameSize - 1] != 0) {
            return v;
        }
        v.header = h;
        v.blob = b;
        return v;
    }
    Span<const VfxEmitterData> emitters() const noexcept {
        return Span<const VfxEmitterData>(reinterpret_cast<const VfxEmitterData*>(blob.data() + header->emittersOffset), header->emitterCount);
    }
    const char* name() const noexcept { return reinterpret_cast<const char*>(blob.data() + header->nameOffset); }
};

} // namespace te::resource
