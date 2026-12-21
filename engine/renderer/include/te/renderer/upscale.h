#pragma once
// Render scale (docs/02 §9 bang tier: Low 0.7, Mid 0.85, High 1.0): scene ve vao color/depth nho hon man hinh (CVar
// r.renderScale), ScreenBlit phong anh do len swapchain (quad 6 dinh, loc bilinear, ap pre-rotation vao vi tri quad);
// UI/debug ve sau o do phan giai that. Scale 1 -> app ve thang vao swapchain, khong dung ScreenBlit (TBDR khong them pass).
// Post (renderPost): bloom kieu lacduong post.js (RT 1/4 canh lay phan sang > .71, ghep 17 tap, power .34 + night*.72) +
// vignette, CVar r.bloom (tier Mid/High); can scene ve offscreen ke ca scale 1.
#include <te/core/core.h>
#include <te/rhi/rhi.h>

namespace te::renderer {

struct PostParams {
    f32 bloomPower = 0.0f; // 0 = khong bloom (chi ghep + vignette)
    f32 vignette = 1.0f;   // 1 = toi goc 4.5 %
    rhi::TextureHandle lutA, lutB; // 32^3, strip RGBA8_UNORM 1024x32
    f32 lutBlend = 0.0f, grade = 0.0f;
};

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
    TE_API static bool bloomEnabled() noexcept; // CVar r.bloom (tier Low 0 / Mid 1 / High 1)

    TE_API bool init(rhi::Device* dev);
    TE_API void shutdown();
    bool isInitialized() const noexcept { return m_dev != nullptr; }
    bool postAvailable() const noexcept { return m_psoDown.isValid() && m_psoComposite.isValid(); }
    // Ve src (TextureUsage::Sampled) phu kin dst (swapchain hoac texture, pass rieng LoadOp::DontCare). preRotation =
    // surfaceRotationMatrix(dev->surfaceTransform()) khi dst la swapchain pre-rotate; identity khi khong.
    TE_API void render(rhi::CommandList* cmd, rhi::TextureHandle src, rhi::TextureHandle dst, u32 dstWidth, u32 dstHeight,
                       const float4x4& preRotation);
    // Nhu render nhung qua post: bloomPower > 0 -> pass 1 (bright + 1/4 canh cua src) roi pass ghep + vignette. Khong co
    // pipeline post -> render thuong.
    TE_API void renderPost(rhi::CommandList* cmd, rhi::TextureHandle src, u32 srcWidth, u32 srcHeight, rhi::TextureHandle dst,
                           u32 dstWidth, u32 dstHeight, const float4x4& preRotation, const PostParams& params);

private:
    static constexpr u32 kPostRing = 3; // UBO/bind group theo frame (framesInFlight toi da 3)
    void ensureQuad(const float4x4& preRotation);
    bool initPost(const rhi::DeviceCaps& caps);
    void ensureBloomTarget(u32 w, u32 h);
    void ensurePostGroups(rhi::TextureHandle src, rhi::TextureHandle lutA, rhi::TextureHandle lutB);

    rhi::Device* m_dev = nullptr;
    rhi::ShaderHandle m_vs, m_fs;
    rhi::BindGroupLayoutHandle m_layout;
    rhi::PipelineHandle m_pso;
    rhi::SamplerHandle m_sampler;
    rhi::BufferHandle m_vb;      // quad theo pre-rotation (dst = swapchain)
    rhi::BufferHandle m_vbIdent; // quad identity (pass offscreen)
    rhi::BindGroupHandle m_group;
    rhi::TextureHandle m_groupSrc;
    float4x4 m_quadRot;
    bool m_quadValid = false;
    // post
    rhi::ShaderHandle m_fsDown, m_fsComposite;
    rhi::BindGroupLayoutHandle m_postLayout;
    rhi::PipelineHandle m_psoDown, m_psoComposite;
    rhi::TextureHandle m_bloomTex;
    u32 m_bloomW = 0, m_bloomH = 0;
    rhi::BufferHandle m_postUbo[kPostRing];
    rhi::BindGroupHandle m_downGroup[kPostRing], m_compositeGroup[kPostRing];
    rhi::TextureHandle m_postSrc, m_lutA, m_lutB;
    u32 m_postFrame = 0;
};

} // namespace te::renderer
