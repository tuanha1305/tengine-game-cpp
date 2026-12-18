#pragma once
// Capsule controller (docs/02 §4.8): di chuyen capsule (chan tai position, truc +Y) qua CollisionMesh: day ra khoi tam giac
// (lap 4 lan; phan capsule duoi stepHeight khong day ngang -> buoc len bac), roi bam nen bang tia xuong. Deterministic,
// khong phu thuoc frame rate ngoai delta dua vao.
#include <te/physics/collision_mesh.h>

namespace te::physics {

struct CapsuleParams {
    f32 radius = 0.4f;
    f32 height = 1.8f;       // tong chieu cao (chan -> dinh)
    f32 stepHeight = 0.5f;   // bac cao toi da buoc len
    f32 maxSlopeDeg = 50.0f; // doc hon -> khong phai nen (truot)
    f32 skin = 0.02f;        // khe ho giu voi tam giac
};

struct MoveResult {
    float3 position;       // chan sau khi di chuyen
    bool grounded = false; // co nen trong tam snapDown duoi chan
    float3 groundNormal{0.0f, 1.0f, 0.0f};
    u32 groundLayers = 0;
    u32 pushes = 0; // so lan day ra khoi tam giac (debug)
};

// position = chan capsule; delta = dich chuyen mong muon (the gioi). snapDown = khoang cach toi da bam xuong nen
// (0 = chi nhan nen khi cham, dung khi dang roi).
TE_API MoveResult moveCapsule(const CollisionMesh& world, const CapsuleParams& cap, float3 position, float3 delta,
                              f32 snapDown = 0.5f);
// Nen duoi/tren diem (tia tu position + maxUp xuong maxUp + maxDown). true = co nen, position.y = nen.
TE_API bool snapToGround(const CollisionMesh& world, float3& position, f32 maxUp, f32 maxDown, float3* normal = nullptr,
                         u32 layerMask = ~0u);
// Diem gan nhat tren tam giac toi p (Ericson 5.1.5).
TE_API float3 closestPointOnTriangle(float3 p, float3 a, float3 b, float3 c) noexcept;
// Khoang cach^2 ngan nhat giua doan [p0, p1] va tam giac; tra ve 2 diem gan nhat.
TE_API f32 closestSegmentTriangle(float3 p0, float3 p1, float3 a, float3 b, float3 c, float3& onSeg,
                                  float3& onTri) noexcept;

} // namespace te::physics
