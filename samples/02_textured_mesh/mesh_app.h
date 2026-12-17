#pragma once
// Sample 02: cube co texture (checkerboard sinh ra), depth buffer memoryless reverse-Z, index buffer,
// camera phoi canh, lambert. set0 frame UBO, set1 material (texture + sampler), set3 object dynamic UBO.
#include <te/core/core.h>
#include <te/rhi/rhi.h>

class MeshApp {
public:
    bool init(te::rhi::Device* dev);
    void shutdown();
    // Host da goi beginFrame() truoc va endFrame() sau.
    void render(te::u32 width, te::u32 height, te::f32 timeSec);
    bool saveScreenshotPpm(const char* path);

private:
    static constexpr te::u32 kObjects = 6;
    static constexpr te::u32 kSlots = 2;

    void ensureDepth(te::u32 width, te::u32 height);

    te::rhi::Device* m_dev = nullptr;
    te::rhi::BufferHandle m_vb, m_ib, m_staging;
    te::rhi::BufferHandle m_ubo[kSlots];
    te::rhi::TextureHandle m_albedo, m_depth;
    te::rhi::SamplerHandle m_sampler;
    te::rhi::ShaderHandle m_vs, m_fs;
    te::rhi::BindGroupLayoutHandle m_frameLayout, m_materialLayout, m_emptyLayout, m_objectLayout;
    te::rhi::BindGroupHandle m_frameGroup[kSlots], m_objectGroup[kSlots], m_materialGroup;
    te::rhi::PipelineHandle m_pso;
    te::u32 m_indexCount = 0;
    te::u32 m_frameUboStride = 0, m_objectUboStride = 0;
    te::u32 m_depthW = 0, m_depthH = 0;
    te::u32 m_slot = 0;
    bool m_uploaded = false;
};
