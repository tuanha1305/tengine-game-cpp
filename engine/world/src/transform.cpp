#include <te/world/transform.h>

#include <te/core/containers/vector.h>

namespace te::world {

namespace {

void detach(Registry& reg, Entity e, Hierarchy& h) {
    if (!valid(h.parent)) return;
    Hierarchy& p = reg.get<Hierarchy>(h.parent);
    if (valid(h.prevSibling)) {
        reg.get<Hierarchy>(h.prevSibling).nextSibling = h.nextSibling;
    } else {
        p.firstChild = h.nextSibling;
    }
    if (valid(h.nextSibling)) {
        reg.get<Hierarchy>(h.nextSibling).prevSibling = h.prevSibling;
    }
    --p.childCount;
    h.parent = kNullEntity;
    h.prevSibling = h.nextSibling = kNullEntity;
    TE_UNUSED(e);
}

void attach(Registry& reg, Entity e, Hierarchy& h, Entity parent) {
    h.parent = parent;
    Hierarchy& p = reg.get<Hierarchy>(parent);
    // them cuoi danh sach de giu thu tu
    Entity last = p.firstChild;
    if (!valid(last)) {
        p.firstChild = e;
    } else {
        while (valid(reg.get<Hierarchy>(last).nextSibling)) {
            last = reg.get<Hierarchy>(last).nextSibling;
        }
        reg.get<Hierarchy>(last).nextSibling = e;
        h.prevSibling = last;
    }
    ++p.childCount;
}

void setDepthRecursive(Registry& reg, Entity e, u32 depth) {
    Hierarchy& h = reg.get<Hierarchy>(e);
    h.depth = depth;
    for (Entity c = h.firstChild; valid(c); c = reg.get<Hierarchy>(c).nextSibling) {
        setDepthRecursive(reg, c, depth + 1);
    }
}

void updateSubtree(Registry& reg, Entity e, const float3x4& parentWorld, u32& updated) {
    const LocalTransform& l = reg.get<LocalTransform>(e);
    WorldTransform& w = reg.get<WorldTransform>(e);
    w.matrix = parentWorld * l.matrix();
    reg.remove<TransformDirty>(e);
    ++updated;
    const Hierarchy& h = reg.get<Hierarchy>(e);
    for (Entity c = h.firstChild; valid(c); c = reg.get<Hierarchy>(c).nextSibling) {
        updateSubtree(reg, c, w.matrix, updated);
    }
}

} // namespace

Entity createTransformEntity(Registry& reg, const char* name, Entity parent) {
    return createTransformEntity(reg, name, LocalTransform{}, parent);
}

Entity createTransformEntity(Registry& reg, const char* name, const LocalTransform& local, Entity parent) {
    const Entity e = reg.create();
    reg.emplace<Name>(e).set(name);
    reg.emplace<LocalTransform>(e, local);
    reg.emplace<WorldTransform>(e);
    reg.emplace<Hierarchy>(e);
    reg.emplace<TransformDirty>(e);
    if (valid(parent)) {
        setParent(reg, e, parent, false);
    }
    return e;
}

bool isAncestor(const Registry& reg, Entity ancestor, Entity e) {
    if (!valid(ancestor) || !valid(e)) return false;
    for (Entity p = reg.get<Hierarchy>(e).parent; valid(p); p = reg.get<Hierarchy>(p).parent) {
        if (p == ancestor) return true;
    }
    return false;
}

u32 childCount(const Registry& reg, Entity e) {
    const Hierarchy* h = reg.try_get<Hierarchy>(e);
    return h ? h->childCount : 0u;
}

bool setParent(Registry& reg, Entity child, Entity parent, bool keepWorld) {
    if (!reg.valid(child) || child == parent || (valid(parent) && !reg.valid(parent))) return false;
    if (valid(parent) && isAncestor(reg, child, parent)) return false; // vong
    Hierarchy& h = reg.get<Hierarchy>(child);
    if (h.parent == parent) return true;
    if (keepWorld) {
        const float3x4 world = reg.get<WorldTransform>(child).matrix;
        const float3x4 parentWorld = valid(parent) ? reg.get<WorldTransform>(parent).matrix : float3x4::identity();
        const float3x4 local = inverse(parentWorld) * world;
        LocalTransform& l = reg.get<LocalTransform>(child);
        l.position = local.translation();
        l.scale = float3(length(local.column(0)), length(local.column(1)), length(local.column(2)));
        l.rotation = quatFromRotation(local);
    }
    detach(reg, child, h);
    if (valid(parent)) {
        attach(reg, child, h, parent);
        setDepthRecursive(reg, child, reg.get<Hierarchy>(parent).depth + 1);
    } else {
        setDepthRecursive(reg, child, 0);
    }
    reg.emplace_or_replace<TransformDirty>(child);
    return true;
}

void setLocal(Registry& reg, Entity e, const LocalTransform& local) {
    reg.get<LocalTransform>(e) = local;
    reg.emplace_or_replace<TransformDirty>(e);
}

void setLocalPosition(Registry& reg, Entity e, float3 p) {
    reg.get<LocalTransform>(e).position = p;
    reg.emplace_or_replace<TransformDirty>(e);
}

void setLocalRotation(Registry& reg, Entity e, quat q) {
    reg.get<LocalTransform>(e).rotation = q;
    reg.emplace_or_replace<TransformDirty>(e);
}

void markTransformDirty(Registry& reg, Entity e) { reg.emplace_or_replace<TransformDirty>(e); }

void destroyHierarchy(Registry& reg, Entity e) {
    if (!reg.valid(e)) return;
    Hierarchy& h = reg.get<Hierarchy>(e);
    Entity c = h.firstChild;
    while (valid(c)) {
        const Entity next = reg.get<Hierarchy>(c).nextSibling;
        reg.get<Hierarchy>(c).parent = kNullEntity; // tranh detach tung con khoi danh sach dang huy
        destroyHierarchy(reg, c);
        c = next;
    }
    detach(reg, e, h);
    reg.destroy(e);
}

TransformStats updateTransforms(Registry& reg) {
    TransformStats st;
    Vector<Entity> roots;
    auto view = reg.view<TransformDirty, Hierarchy>();
    for (Entity e : view) {
        // goc cay con dirty = khong co to tien nao dirty (to tien se tinh ca cay)
        bool covered = false;
        for (Entity p = view.get<Hierarchy>(e).parent; valid(p); p = reg.get<Hierarchy>(p).parent) {
            if (reg.all_of<TransformDirty>(p)) {
                covered = true;
                break;
            }
        }
        if (!covered) roots.pushBack(e);
    }
    for (usize i = 0; i < roots.size(); ++i) {
        const Entity e = roots[i];
        const Entity parent = reg.get<Hierarchy>(e).parent;
        const float3x4 pw = valid(parent) ? reg.get<WorldTransform>(parent).matrix : float3x4::identity();
        updateSubtree(reg, e, pw, st.updated);
    }
    st.dirtyRoots = static_cast<u32>(roots.size());
    return st;
}

} // namespace te::world
