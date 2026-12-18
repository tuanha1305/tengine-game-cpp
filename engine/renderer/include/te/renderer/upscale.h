#pragma once
// Render scale (docs/02 §9 bang tier: Low 0.7, Mid 0.85, High 1.0): scene ve vao color/depth nho hon man hinh (CVar
// r.renderScale), ScreenBlit phong anh do len swapchain (quad 6 dinh, loc bilinear, ap pre-rotation vao vi tri quad);
// UI/debug ve sau o do phan giai that. Scale 1 -> app ve thang vao swapchain, khong dung ScreenBlit (TBDR khong them pass).
#include <te/core/core.h>
#include <te/rhi/rhi.h>

namespace te::renderer {

class ScreenBlit {
public:
    ScreenBlit() = default;
    ~ScreenBlit();
    TE_NONCOPYABLE(ScreenBlit);

    // r.renderScale kep [0.5, 1]; nhan kich thuoc logic -> kich thuoc scene (toi thieu 1).
    TE_API static f32 renderScale() noexcept;
    // Scale hieu dung cho man hinh W x H: them gioi han r.renderMaxPixels (ngan sach pixel theo tier)
    TE_API static f32 renderScale(u32 width, u32 height) noexcept;
    TE_API static u32 scaled(u32 v, f32 scale) noexcept;

    TE_API bool init(rhi::Device* dev);
    TE_API void shutdown();
    bool isInitialized() const noexcept { return m_dev != nullptr; }
    // Ve src (TextureUsage::Sampled) phu kin dst (swapchain hoac texture, pass rieng LoadOp::DontCare). preRotation =
    // surfaceRotationMatrix(dev->surfaceTransform()) khi dst la swapchain pre-rotate; identity khi khong.
    TE_API void render(rhi::CommandList* cmd, rhi::TextureHandle src, rhi::TextureHandle dst, u32 dstWidth, u32 dstHeight,
                       const float4x4& preRotation);

private:
    void ensureQuad(const float4x4& preRotation);

    rhi::Device* m_dev = nullptr;
    rhi::ShaderHandle m_vs, m_fs;
    rhi::BindGroupLayoutHandle m_layout;
    rhi::PipelineHandle m_pso;
    rhi::SamplerHandle m_sampler;
    rhi::BufferHandle m_vb;
    rhi::BindGroupHandle m_group;
    rhi::TextureHandle m_groupSrc;
    float4x4 m_quadRot;
    bool m_quadValid = false;
};

} // namespace te::renderer
