#pragma once
// Debug overlay (docs/02 §4.4): chu 2D (stb_easy_font), hinh chu nhat 2D, duong/hop/vong tron/capsule 3D.
// Ve sau SceneRenderer::render vao cung render target (LoadOp::Load, khong depth). Moi frame app goi
// text/line/... roi render(); du lieu khong giu qua frame. Toa do 2D = pixel cua so logic (goc trai tren) truoc
// pre-rotation; render() tu xoay theo rt.preRotation.
#include <te/core/containers/vector.h>
#include <te/core/math/aabb.h>
#include <te/core/math/mat.h>
#include <te/renderer/scene_renderer.h>
#include <te/rhi/rhi.h>

namespace te::renderer {

struct DebugDrawStats {
    u32 vertices = 0, lineVertices = 0, draws = 0, dropped = 0; // dropped = dinh bi bo vi qua gioi han
};

class DebugDraw {
public:
    DebugDraw() = default;
    ~DebugDraw();
    TE_NONCOPYABLE(DebugDraw);

    // maxVertices: tong dinh (tam giac + duong) moi frame; buffer CpuToGpu theo framesInFlight.
    TE_API bool init(rhi::Device* dev, u32 framesInFlight = 3, u32 maxVertices = 65536);
    TE_API void shutdown();
    bool isInitialized() const noexcept { return m_dev != nullptr; }

    // 2D (pixel). Mau 0xAABBGGRR (little-endian RGBA8: R o byte thap).
    TE_API void text(f32 x, f32 y, f32 scale, u32 rgba, const char* str);
    TE_API void textf(f32 x, f32 y, f32 scale, u32 rgba, const char* fmt, ...) TE_PRINTF_LIKE(6, 7);
    TE_API void rect(f32 x, f32 y, f32 w, f32 h, u32 rgba);
    // Kich thuoc chu: stb_easy_font ~ 12 px/dong o scale 1 (chu cao 7-8 px).
    TE_API static f32 textWidth(const char* str, f32 scale);
    static constexpr f32 lineHeight(f32 scale) noexcept { return 12.0f * scale; }

    // 3D (world)
    TE_API void line(float3 a, float3 b, u32 rgba);
    TE_API void box(const AABB& b, u32 rgba);
    TE_API void circle(float3 center, f32 radius, u32 rgba, u32 segments = 24); // trong mat phang XZ
    TE_API void capsule(float3 base, f32 radius, f32 height, u32 rgba);         // dung, base = chan
    TE_API void path(Span<const float3> points, u32 rgba, f32 lift = 0.1f);     // noi cac diem (nang len lift)
    TE_API void cross(float3 p, f32 size, u32 rgba);

    // Ve vao rt (LoadOp::Load, khong depth) voi camera cua scene (rt.preRotation * proj * view). Xoa du lieu.
    TE_API void render(const SceneRenderTarget& rt, const SceneCamera& cam);
    TE_API void clear();
    const DebugDrawStats& stats() const noexcept { return m_stats; }

    static constexpr u32 rgba(u8 r, u8 g, u8 b, u8 a = 255) noexcept {
        return static_cast<u32>(r) | (static_cast<u32>(g) << 8) | (static_cast<u32>(b) << 16) |
               (static_cast<u32>(a) << 24);
    }

private:
    struct Vertex {
        float3 pos;
        u32 color;
    };
    struct Slot {
        rhi::BufferHandle vb, ubo;
        rhi::BindGroupHandle group2d, group3d;
    };
    void pushTri(Vector<Vertex>& dst, Vertex a, Vertex b, Vertex c);
    bool ensurePipelines();

    rhi::Device* m_dev = nullptr;
    rhi::ShaderHandle m_vs, m_fs;
    rhi::BindGroupLayoutHandle m_layout;
    rhi::PipelineHandle m_psoTri, m_psoLine;
    Vector<Slot> m_slots{systemAllocator(), MemTag::Renderer};
    u32 m_slot = 0;
    u32 m_maxVertices = 0;
    u64 m_uboStride = 0;
    Vector<Vertex> m_tris2d{systemAllocator(), MemTag::Renderer};
    Vector<Vertex> m_lines3d{systemAllocator(), MemTag::Renderer};
    Vector<u8> m_fontScratch{systemAllocator(), MemTag::Renderer};
    DebugDrawStats m_stats;
};

} // namespace te::renderer
