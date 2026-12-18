#pragma once
// Fixture skinning dung chung test animation + renderer: skeleton 2 joint (goc + con tai y=1), clip "spin" xoay goc
// 0 -> 90 do quanh Z trong 1 s (2 mau/giay, 3 frame), mesh skinned (moi dinh 100% joint 1).
#include <te/core/core.h>
#include <te/core/hash.h>
#include <te/resource/asset_format.h>
#include <te/resource/vertex_packing.h>

#include <cstring>

namespace skinfix {

using namespace te;
using namespace te::resource;

inline void putHeaderZ(Vector<u8>& b, const void* hdr, usize hdrSize, usize total) {
    b.resize(total);
    std::memset(b.data(), 0, total);
    std::memcpy(b.data(), hdr, hdrSize);
}

inline Vector<u8> makeSkeletonBlob() {
    SkeletonHeader h;
    h.header.type = static_cast<u16>(AssetType::Skeleton);
    h.jointCount = 2;
    h.jointsOffset = alignUp(static_cast<u32>(sizeof(SkeletonHeader)), 16u);
    h.inverseBindOffset = h.jointsOffset + 2 * static_cast<u32>(sizeof(SkeletonJoint));
    h.stringsOffset = h.inverseBindOffset + 2 * static_cast<u32>(sizeof(float3x4));
    const char strings[] = "\0root\0child";
    h.stringsSize = sizeof(strings);
    h.header.size = alignUp(h.stringsOffset + h.stringsSize, 16u);
    Vector<u8> b;
    putHeaderZ(b, &h, sizeof(h), h.header.size);
    SkeletonJoint j[2];
    j[0].bindTranslation = float4(0, 0, 0, 0);
    j[0].bindRotation = float4(0, 0, 0, 1);
    j[0].bindScale = float4(1, 1, 1, 0);
    j[0].nameHash = fnv1a64("root");
    j[0].parent = kSkeletonNoParent;
    j[0].nameOffset = 1;
    j[1].bindTranslation = float4(0, 1, 0, 0);
    j[1].bindRotation = float4(0, 0, 0, 1);
    j[1].bindScale = float4(1, 1, 1, 0);
    j[1].nameHash = fnv1a64("child");
    j[1].parent = 0;
    j[1].nameOffset = 6;
    std::memcpy(b.data() + h.jointsOffset, j, sizeof(j));
    float3x4 inv[2];
    inv[0] = float3x4::identity();
    inv[1] = float3x4::identity();
    inv[1].r[1].w = -1.0f; // inverse(translate(0,1,0))
    std::memcpy(b.data() + h.inverseBindOffset, inv, sizeof(inv));
    std::memcpy(b.data() + h.stringsOffset, strings, sizeof(strings));
    return b;
}

// Clip "spin": track "root" rotation 3 frame (0, 45, 90 do quanh Z), 2 fps -> duration 1 s.
inline Vector<u8> makeClipBlob() {
    AnimationHeader h;
    h.header.type = static_cast<u16>(AssetType::Animation);
    h.duration = 1.0f;
    h.frameRate = 2.0f;
    h.frameCount = 3;
    h.trackCount = 1;
    h.tracksOffset = alignUp(static_cast<u32>(sizeof(AnimationHeader)), 16u);
    const u32 dataOffset = h.tracksOffset + static_cast<u32>(sizeof(AnimationTrack));
    h.stringsOffset = alignUp(dataOffset + 3 * 8u, 16u);
    const char strings[] = "\0spin\0root";
    h.stringsSize = sizeof(strings);
    h.nameOffset = 1;
    h.header.size = alignUp(h.stringsOffset + h.stringsSize, 16u);
    Vector<u8> b;
    putHeaderZ(b, &h, sizeof(h), h.header.size);
    AnimationTrack t;
    t.jointNameHash = fnv1a64("root");
    t.flags = AnimTrack_Rotation;
    t.rotationOffset = dataOffset;
    t.nameOffset = 6;
    std::memcpy(b.data() + h.tracksOffset, &t, sizeof(t));
    const f32 angles[3] = {0.0f, radians(45.0f), radians(90.0f)};
    for (u32 f = 0; f < 3; ++f) {
        const quat q = quat::fromAxisAngle(float3(0, 0, 1), angles[f]);
        const i16 packed[4] = {packSnorm16(q.x), packSnorm16(q.y), packSnorm16(q.z), packSnorm16(q.w)};
        std::memcpy(b.data() + dataOffset + f * 8u, packed, 8);
    }
    std::memcpy(b.data() + h.stringsOffset, strings, sizeof(strings));
    return b;
}

// Mesh skinned: quads x 4 dinh, stride 24 (pos, normal, uv, joints, weights); dinh 100% joint 1; skinRadius 1.5.
inline Vector<u8> makeSkinnedMeshBlob(u32 quads) {
    MeshHeader m;
    m.header.type = static_cast<u16>(AssetType::Mesh);
    m.header.flags = MeshFlag_HasNormal | MeshFlag_HasUv0 | MeshFlag_HasSkin;
    m.posOffset = float3(0, 1, 0);
    m.posScale = float3(1, 1, 1);
    m.skinRadius = 1.5f;
    m.bounds = AABB(float3(-1, 0, -1), float3(1, 2, 1));
    m.vertexCount = quads * 4;
    m.indexCount = quads * 6;
    m.vertexStride = static_cast<u16>(meshVertexStride(m.header.flags));
    m.lodCount = 1;
    m.vertexDataOffset = alignUp(static_cast<u32>(sizeof(MeshHeader)), 16u);
    m.indexDataOffset = alignUp(m.vertexDataOffset + m.vertexCount * m.vertexStride, 16u);
    m.lods[0].indexOffset = 0;
    m.lods[0].indexCount = m.indexCount;
    m.header.size = alignUp(m.indexDataOffset + m.indexCount * 2u, 16u);
    Vector<u8> b;
    putHeaderZ(b, &m, sizeof(m), m.header.size);
    for (u32 v = 0; v < m.vertexCount; ++v) {
        u8* d = b.data() + m.vertexDataOffset + v * m.vertexStride;
        const u8 joints[4] = {1, 0, 0, 0};
        const u8 weights[4] = {255, 0, 0, 0};
        std::memcpy(d + 16, joints, 4);
        std::memcpy(d + 20, weights, 4);
    }
    auto* idx = reinterpret_cast<u16*>(b.data() + m.indexDataOffset);
    for (u32 q = 0; q < quads; ++q) {
        const u16 base = static_cast<u16>(q * 4);
        const u16 tri[6] = {base, static_cast<u16>(base + 1), static_cast<u16>(base + 2),
                            base, static_cast<u16>(base + 2), static_cast<u16>(base + 3)};
        std::memcpy(idx + q * 6, tri, sizeof(tri));
    }
    return b;
}

} // namespace skinfix
