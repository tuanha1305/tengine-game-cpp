#pragma once
// Dung chung cho backend Vulkan: volk (loader runtime, khong can SDK) + VMA.
#include <te/core/assert.h>
#include <te/core/log.h>
#include <te/core/types.h>
#include <te/rhi/rhi.h>

#include <volk.h>

#define VMA_STATIC_VULKAN_FUNCTIONS 0
#define VMA_DYNAMIC_VULKAN_FUNCTIONS 1
#include <vk_mem_alloc.h>

#include <cstdint>
#include <type_traits>

namespace te::rhi::vk {

const char* resultName(VkResult r);
VkFormat toVkFormat(Format f);
Format fromVkFormat(VkFormat f);
bool formatHasStencil(Format f);

constexpr u32 makeVersion(u32 major, u32 minor, u32 patch) noexcept { return (major << 22) | (minor << 12) | patch; }
constexpr u32 versionMajor(u32 v) noexcept { return (v >> 22) & 0x7Fu; }
constexpr u32 versionMinor(u32 v) noexcept { return (v >> 12) & 0x3FFu; }
constexpr u32 versionPatch(u32 v) noexcept { return v & 0xFFFu; }

// Vulkan handle: pointer (64-bit) hoac uint64 (32-bit) -> luu thong nhat u64 cho hang doi xoa tre.
template <class H>
u64 handleToU64(H h) noexcept {
    if constexpr (std::is_pointer_v<H>) {
        return static_cast<u64>(reinterpret_cast<uintptr_t>(h));
    } else {
        return static_cast<u64>(h);
    }
}
template <class H>
H u64ToHandle(u64 v) noexcept {
    if constexpr (std::is_pointer_v<H>) {
        return reinterpret_cast<H>(static_cast<uintptr_t>(v));
    } else {
        return static_cast<H>(v);
    }
}

} // namespace te::rhi::vk

// Kiem tra ket qua; log + assert khi loi (khong exception).
#define TE_VK_CHECK(expr)                                                                                        \
    do {                                                                                                         \
        const VkResult te_vk_r_ = (expr);                                                                        \
        if (te_vk_r_ != VK_SUCCESS) {                                                                            \
            TE_LOG_ERROR("vk", "%s -> %s (%s:%d)", #expr, ::te::rhi::vk::resultName(te_vk_r_), __FILE__,         \
                         __LINE__);                                                                              \
            TE_ASSERT(false, "Vulkan call that bai");                                                           \
        }                                                                                                        \
    } while (0)
