#pragma once
// Transform hierarchy (docs/02 §4.6): LocalTransform + Hierarchy -> WorldTransform theo thu tu depth, chi cay con cua
// entity dirty. Entity tao bang createTransformEntity co du 4 component (Name, LocalTransform, WorldTransform,
// Hierarchy) + TransformDirty. Scale khong deu ho tro (renderer dung normalMatrix).
#include <te/world/components.h>

namespace te::world {

struct TransformStats {
    u32 dirtyRoots = 0; // goc cay con duoc tinh lai
    u32 updated = 0;    // WorldTransform ghi
};

TE_API Entity createTransformEntity(Registry& reg, const char* name, Entity parent = kNullEntity);
TE_API Entity createTransformEntity(Registry& reg, const char* name, const LocalTransform& local,
                                    Entity parent = kNullEntity);
// Doi cha (kNullEntity = goc). keepWorld: giu WorldTransform hien tai (tinh lai local theo cha moi; can world cua ca
// hai da cap nhat). Tu lam cha cua to tien minh -> bo qua, false.
TE_API bool setParent(Registry& reg, Entity child, Entity parent, bool keepWorld = false);
TE_API void setLocal(Registry& reg, Entity e, const LocalTransform& local);
TE_API void setLocalPosition(Registry& reg, Entity e, float3 p);
TE_API void setLocalRotation(Registry& reg, Entity e, quat q);
TE_API void markTransformDirty(Registry& reg, Entity e);
// Huy entity + toan bo con chau (go khoi cha). Khong goi removeScene: dung WorldSystem::destroyEntity cho SceneInstance.
TE_API void destroyHierarchy(Registry& reg, Entity e);
TE_API bool isAncestor(const Registry& reg, Entity ancestor, Entity e);
TE_API u32 childCount(const Registry& reg, Entity e);
// Duyet con truc tiep theo thu tu them vao.
template <typename F>
void forEachChild(const Registry& reg, Entity e, F&& f) {
    const Hierarchy* h = reg.try_get<Hierarchy>(e);
    if (!h) return;
    for (Entity c = h->firstChild; valid(c); c = reg.get<Hierarchy>(c).nextSibling) {
        f(c);
    }
}
// Tinh WorldTransform cho moi entity dirty (va con chau), xoa TransformDirty.
TE_API TransformStats updateTransforms(Registry& reg);

} // namespace te::world
