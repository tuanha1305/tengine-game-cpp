#pragma once
// Entity/registry cua world/ (docs/02 §4.6): EnTT (header-only, SYSTEM include, khong RTTI/exception). Registry dung
// std::allocator (ngoai te allocator) - chap nhan vi so entity nho (nghin), dung cho gameplay; du lieu render/skin van
// nam trong renderer.
#include <te/core/types.h>

#include <entt/entity/registry.hpp>

namespace te::world {

using Entity = entt::entity;
using Registry = entt::registry;
inline constexpr Entity kNullEntity = entt::null;

inline bool valid(Entity e) noexcept { return e != kNullEntity; }

} // namespace te::world
