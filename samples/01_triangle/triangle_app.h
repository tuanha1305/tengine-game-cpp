#pragma once
// Noi dung sample 01 dung chung cho moi host (desktop SDL3, Android GameActivity):
// 3 tam giac xoay, UBO per-frame (set 0) + per-draw dynamic offset (set 3).
#include <te/core/core.h>
#include <te/rhi/rhi.h>

class TriangleApp {
public:
    bool init(te::rhi::Device* dev);
    void shutdown();
    // Ghi + submit 1 frame. Host da goi beginFrame() truoc va endFrame() sau.
    void render(te::u32 width, te::u32 height, te::f32 timeSec);
    // Doc swapchain (sau render, truoc endFrame) va ghi file PPM (P6). Debug.
    bool saveScreenshotPpm(const char* path);

private:
    static constexpr te::u32 kObjects = 3;
    static constexpr te::u32 kSlots = 2; // = framesInFlight

    te::rhi::Device* m_dev = nullptr;
    te::rhi::BufferHandle m_vb;
    te::rhi::BufferHandle m_ubo[kSlots];
    te::rhi::ShaderHandle m_vs, m_fs;
    te::rhi::BindGroupLayoutHandle m_frameLayout, m_emptyLayout, m_objectLayout;
    te::rhi::BindGroupHandle m_frameGroup[kSlots], m_objectGroup[kSlots];
    te::rhi::PipelineHandle m_pso;
    te::u32 m_frameUboStride = 0, m_objectUboStride = 0;
    te::u32 m_slot = 0;
};
