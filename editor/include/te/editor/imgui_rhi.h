#pragma once
// Backend renderer Dear ImGui tren RHI cua TEngine (editor desktop, roadmap 64). Ve ImDrawData len swapchain bang
// pass rieng (LoadOp::Load) sau UI cua app; texture theo giao thuc ImTextureData 1.92 (WantCreate/WantUpdates/
// WantDestroy) -> font atlas co the doi dong (DPI, them font) khong can rebuild tay. Khong phu thuoc SDL.
#include <te/core/containers/vector.h>
#include <te/core/types.h>
#include <te/renderer/scene_renderer.h>
#include <te/rhi/rhi.h>

struct ImDrawData;
struct ImTextureData;

namespace te::editor {

struct ImGuiRhiStats {
    u32 draws = 0, vertices = 0, indices = 0, textures = 0, textureUploads = 0;
    u64 vertexBytes = 0, indexBytes = 0; // dung luong buffer dong hien tai (1 slot)
    f32 cpuMs = 0.0f;                    // thoi gian ghi lenh frame cuoi
};

class ImGuiRhiRenderer {
public:
    ImGuiRhiRenderer() = default;
    ~ImGuiRhiRenderer() { shutdown(); }
    TE_NONCOPYABLE(ImGuiRhiRenderer);

    // framesInFlight: so slot buffer dong (>= DeviceDesc::framesInFlight). Dat io.BackendFlags (textures, vtx offset).
    TE_API bool init(rhi::Device* dev, u32 framesInFlight = 3);
    TE_API void shutdown();
    bool isInitialized() const noexcept { return m_dev != nullptr; }
    // Xu ly yeu cau texture roi ve dd len rt.color (kich thuoc that rt.width/height, pre-rotation rt.preRotation).
    // Goi sau ImGui::Render(), truoc Device::endFrame(). dd == nullptr hoac rong -> van xu ly texture (huy/tao).
    TE_API void render(const renderer::SceneRenderTarget& rt, ImDrawData* dd);
    const ImGuiRhiStats& stats() const noexcept { return m_stats; }

private:
    struct Tex {
        rhi::TextureHandle tex;
        rhi::BindGroupHandle group;
        u32 width = 0, height = 0;
        bool alive = false;
    };
    struct Slot {
        rhi::BufferHandle vb, ib, ubo;
        rhi::BindGroupHandle group;
        u64 vbCap = 0, ibCap = 0;
    };
    struct Upload {
        rhi::BufferHandle staging;
        rhi::TextureHandle tex;
    };
    bool ensureBuffers(Slot& s, u64 vbBytes, u64 ibBytes);
    u32 createTexture(u32 w, u32 h);
    void destroyTexture(u32 index);
    void queueUpload(u32 index, ImTextureData* td);
    void updateTextures(ImDrawData* dd);

    rhi::Device* m_dev = nullptr;
    rhi::ShaderHandle m_vs, m_fs;
    rhi::BindGroupLayoutHandle m_layoutUbo, m_layoutTex;
    rhi::SamplerHandle m_sampler;
    rhi::PipelineHandle m_pso;
    rhi::Format m_psoFormat = rhi::Format::Undefined;
    Vector<Slot> m_slots;
    u32 m_slot = 0;
    u64 m_uboStride = 0;
    Vector<Tex> m_textures;
    Vector<Upload> m_uploads;
    ImGuiRhiStats m_stats;
};

} // namespace te::editor
