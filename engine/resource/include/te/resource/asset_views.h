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
    return h.magic == kAssetMagic && (h.version == kAssetVersion || h.version == 15) && h.type == static_cast<u16>(type) &&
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
                (static_cast<u64>(t.translationOffset) + ((t.flags & AnimTrack_ConstantTranslation) ? 1 : n) * 12u > b.size() || (t.translationOffset & 3u))) {
                return v;
            }
            if ((t.flags & AnimTrack_Rotation) &&
                (static_cast<u64>(t.rotationOffset) + ((t.flags & AnimTrack_ConstantRotation) ? 1 : n) * 8u > b.size() || (t.rotationOffset & 1u))) {
                return v;
            }
            if ((t.flags & AnimTrack_Scale) &&
                (static_cast<u64>(t.scaleOffset) + ((t.flags & AnimTrack_ConstantScale) ? 1 : n) * 12u > b.size() || (t.scaleOffset & 3u))) {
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
        std::memcpy(&r, blob.data() + t.translationOffset + ((t.flags & AnimTrack_ConstantTranslation) ? 0 : static_cast<usize>(f)) * 12u, 12);
        return r;
    }
    float3 scale(const AnimationTrack& t, u32 f) const noexcept {
        float3 r;
        std::memcpy(&r, blob.data() + t.scaleOffset + ((t.flags & AnimTrack_ConstantScale) ? 0 : static_cast<usize>(f)) * 12u, 12);
        return r;
    }
    void rotationRaw(const AnimationTrack& t, u32 f, i16 out[4]) const noexcept {
        std::memcpy(out, blob.data() + t.rotationOffset + ((t.flags & AnimTrack_ConstantRotation) ? 0 : static_cast<usize>(f)) * 8u, 8);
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
        if (h->nodesOffset && static_cast<u64>(h->nodesOffset) + static_cast<u64>(h->emitterCount) * sizeof(VfxNodeData) > b.size()) return v;
        if (h->curveCount && static_cast<u64>(h->curvesOffset) + static_cast<u64>(h->curveCount) * kVfxCurveSamples * sizeof(f32) > b.size()) return v;
        if (h->nodesOffset) { // cha phai co chi so nho hon con (cooker xuat theo thu tu cay)
            const auto* nd = reinterpret_cast<const VfxNodeData*>(b.data() + h->nodesOffset);
            for (u32 i = 0; i < h->emitterCount; ++i) {
                if (nd[i].parent != kVfxNoParent && nd[i].parent >= i) return v;
            }
        }
        v.header = h;
        v.blob = b;
        return v;
    }
    Span<const VfxEmitterData> emitters() const noexcept {
        return Span<const VfxEmitterData>(reinterpret_cast<const VfxEmitterData*>(blob.data() + header->emittersOffset), header->emitterCount);
    }
    bool hasNodes() const noexcept { return header->nodesOffset != 0; }
    Span<const VfxNodeData> nodes() const noexcept { // rong neu asset khong co (runtime dung VfxNodeData{} mac dinh)
        if (!header->nodesOffset) return {};
        return Span<const VfxNodeData>(reinterpret_cast<const VfxNodeData*>(blob.data() + header->nodesOffset), header->emitterCount);
    }
    u32 curveCount() const noexcept { return header->curveCount; }
    const f32* curve(u32 i) const noexcept { // kVfxCurveSamples mau; nullptr neu ngoai bang
        if (i >= header->curveCount) return nullptr;
        return reinterpret_cast<const f32*>(blob.data() + header->curvesOffset) + static_cast<usize>(i) * kVfxCurveSamples;
    }
    const char* name() const noexcept { return reinterpret_cast<const char*>(blob.data() + header->nameOffset); }
};

struct ZoneEnvView {
    const ZoneEnvHeader* header = nullptr;
    Span<const u8> blob;
    bool valid() const noexcept { return header != nullptr; }
    static ZoneEnvView parse(Span<const u8> b) noexcept {
        ZoneEnvView v;
        if (!detail::checkHeader(b, AssetType::ZoneEnv, sizeof(ZoneEnvHeader))) {
            return v;
        }
        const auto* h = reinterpret_cast<const ZoneEnvHeader*>(b.data());
        if (h->profileCount > 64 ||
            (h->profileCount && static_cast<u64>(h->profilesOffset) + static_cast<u64>(h->profileCount) * sizeof(ZoneEnvProfile) > b.size())) {
            return v;
        }
        v.header = h;
        v.blob = b;
        return v;
    }
    Span<const ZoneEnvProfile> profiles() const noexcept {
        return Span<const ZoneEnvProfile>(reinterpret_cast<const ZoneEnvProfile*>(blob.data() + header->profilesOffset), header->profileCount);
    }
    const ZoneEnvProfile* profile(u32 slot) const noexcept {
        for (const ZoneEnvProfile& p : profiles()) if (p.slot == slot) return &p;
        return nullptr;
    }
};

struct LightBakeView {
    const LightBakeHeader* header = nullptr;
    Span<const u8> blob;
    bool valid() const noexcept { return header != nullptr; }
    static LightBakeView parse(Span<const u8> b) noexcept {
        LightBakeView v;
        if (!detail::checkHeader(b, AssetType::LightBake, sizeof(LightBakeHeader))) {
            return v;
        }
        const auto* h = reinterpret_cast<const LightBakeHeader*>(b.data());
        const u64 shadowBytes = static_cast<u64>(h->shadowWidth) * h->shadowHeight * 2u;
        if (h->shadowOffset && (h->shadowWidth == 0 || h->shadowHeight == 0 || h->shadowWidth > 8192 ||
                                h->shadowHeight > 8192 || static_cast<u64>(h->shadowOffset) + shadowBytes > b.size())) {
            return v;
        }
        if (h->probeCount != static_cast<u64>(h->gridX) * h->gridZ || h->probeCount > (1u << 22) ||
            (h->probeCount && static_cast<u64>(h->probesOffset) + static_cast<u64>(h->probeCount) * sizeof(LightProbe) > b.size())) {
            return v;
        }
        v.header = h;
        v.blob = b;
        return v;
    }
    bool hasShadow() const noexcept { return header->shadowOffset != 0; }
    Span<const u8> shadow() const noexcept { // RG8, shadowWidth x shadowHeight, hang 0 = tren (v = 0)
        return hasShadow() ? Span<const u8>(blob.data() + header->shadowOffset,
                                            static_cast<usize>(header->shadowWidth) * header->shadowHeight * 2u)
                           : Span<const u8>();
    }
    Span<const LightProbe> probes() const noexcept {
        return Span<const LightProbe>(reinterpret_cast<const LightProbe*>(blob.data() + header->probesOffset), header->probeCount);
    }
    // Depth 16 bit tai texel (x, y) (65535 = troi).
    u32 shadowDepth(u32 x, u32 y) const noexcept {
        const u8* p = blob.data() + header->shadowOffset + (static_cast<usize>(y) * header->shadowWidth + x) * 2u;
        return static_cast<u32>(p[0]) * 256u + p[1];
    }
    // Mat troi co chieu toi diem world p khong (1 = sang, 0 = bong; khong co ban do = 1). So sanh depth tai texel gan nhat.
    f32 sunVisibility(float3 p) const noexcept {
        if (!hasShadow()) return 1.0f;
        const float4 c = header->sunViewProj * float4(p, 1.0f);
        const f32 u = c.x * 0.5f + 0.5f, vv = 0.5f - c.y * 0.5f;
        if (u < 0.0f || u >= 1.0f || vv < 0.0f || vv >= 1.0f) return 1.0f;
        const u32 x = static_cast<u32>(u * static_cast<f32>(header->shadowWidth));
        const u32 y = static_cast<u32>(vv * static_cast<f32>(header->shadowHeight));
        const f32 stored = static_cast<f32>(shadowDepth(x, y)) / 65535.0f;
        return c.z - header->depthBias <= stored ? 1.0f : 0.0f;
    }
    // Probe gan nhat theo XZ (nullptr = khong co probe hop le quanh do / ngoai luoi).
    const LightProbe* nearestProbe(float3 p) const noexcept {
        if (!header->probeCount) return nullptr;
        const f32 fx = (p.x - header->gridOrigin.x) / header->probeSpacing, fz = (p.z - header->gridOrigin.z) / header->probeSpacing;
        const i32 ix = static_cast<i32>(fx + 0.5f), iz = static_cast<i32>(fz + 0.5f);
        if (ix < 0 || iz < 0 || ix >= static_cast<i32>(header->gridX) || iz >= static_cast<i32>(header->gridZ)) return nullptr;
        const LightProbe& lp = probes()[static_cast<usize>(iz) * header->gridX + static_cast<usize>(ix)];
        return lp.skyVisibility >= 0.0f ? &lp : nullptr;
    }
    // Noi suy SH (12 he so) + skyVisibility tai p: trong so bilinear 4 probe hop le quanh (x, z); false = khong co probe.
    bool sample(float3 p, f32 outSh[12], f32& outSky) const noexcept {
        if (!header->probeCount) return false;
        const f32 fx = (p.x - header->gridOrigin.x) / header->probeSpacing, fz = (p.z - header->gridOrigin.z) / header->probeSpacing;
        const f32 cx = fx < 0.0f ? 0.0f : fx > static_cast<f32>(header->gridX - 1) ? static_cast<f32>(header->gridX - 1) : fx;
        const f32 cz = fz < 0.0f ? 0.0f : fz > static_cast<f32>(header->gridZ - 1) ? static_cast<f32>(header->gridZ - 1) : fz;
        const u32 x0 = static_cast<u32>(cx), z0 = static_cast<u32>(cz);
        const u32 x1 = x0 + 1 < header->gridX ? x0 + 1 : x0, z1 = z0 + 1 < header->gridZ ? z0 + 1 : z0;
        const f32 tx = cx - static_cast<f32>(x0), tz = cz - static_cast<f32>(z0);
        const Span<const LightProbe> pr = probes();
        const LightProbe* q[4] = {&pr[static_cast<usize>(z0) * header->gridX + x0], &pr[static_cast<usize>(z0) * header->gridX + x1],
                                  &pr[static_cast<usize>(z1) * header->gridX + x0], &pr[static_cast<usize>(z1) * header->gridX + x1]};
        const f32 w[4] = {(1.0f - tx) * (1.0f - tz), tx * (1.0f - tz), (1.0f - tx) * tz, tx * tz};
        f32 sum = 0.0f;
        for (int i = 0; i < 12; ++i) outSh[i] = 0.0f;
        outSky = 0.0f;
        for (int k = 0; k < 4; ++k) {
            if (q[k]->skyVisibility < 0.0f || w[k] <= 0.0f) continue;
            // probe o do cao khac xa (tang khac) khong tron
            if (q[k]->position.y > p.y + 6.0f || q[k]->position.y < p.y - 12.0f) continue;
            sum += w[k];
            outSky += w[k] * q[k]->skyVisibility;
            for (int i = 0; i < 12; ++i) outSh[i] += w[k] * q[k]->sh[i];
        }
        if (sum <= 1e-6f) return false;
        const f32 inv = 1.0f / sum;
        outSky *= inv;
        for (int i = 0; i < 12; ++i) outSh[i] *= inv;
        return true;
    }
    // Irradiance SH L1 theo huong n (chuan hoa), rgb >= 0 (he so: cosine lobe A0 = pi, A1 = 2pi/3, chia pi).
    static float3 evalSh(const f32 sh[12], float3 n) noexcept {
        float3 c;
        const f32 a0 = 0.282095f, a1 = 0.325735f; // Y00 * A0 / pi (A0 = pi), Y1m * A1 / pi (A1 = 2pi/3): troi deu 1 -> 1
        c.x = a0 * sh[0] + a1 * (sh[3] * n.y + sh[6] * n.z + sh[9] * n.x);
        c.y = a0 * sh[1] + a1 * (sh[4] * n.y + sh[7] * n.z + sh[10] * n.x);
        c.z = a0 * sh[2] + a1 * (sh[5] * n.y + sh[8] * n.z + sh[11] * n.x);
        return float3(c.x > 0.0f ? c.x : 0.0f, c.y > 0.0f ? c.y : 0.0f, c.z > 0.0f ? c.z : 0.0f);
    }
};

} // namespace te::resource
