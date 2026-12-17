#pragma once
// Sample 03: stress RHI voi N cube (mac dinh 10k), 3 cach submit de do baseline CPU:
//  - DynamicUbo : 1 drawIndexed / object, transform qua dynamic UBO offset (duong di "cu", moi object 1 draw)
//  - Instanced  : 1 drawIndexed instanceCount = N, transform qua per-instance vertex buffer
//  - Indirect   : drawIndexedIndirect N lenh (moi lenh 1 instance, firstInstance = i), cung instance VB
// Do: cpu update (ghi transform), cpu record (begin command list -> submit). Frame time do o host.
#include <te/core/core.h>
#include <te/rhi/rhi.h>

enum class StressMode : te::u8 { DynamicUbo = 0, Instanced, Indirect, Count };
const char* stressModeName(StressMode m);

struct StressFrameStats {
    te::f64 updateMs = 0.0;
    te::f64 recordMs = 0.0;
    te::u32 drawCalls = 0;
};

// Gom so lieu theo mode, bo qua warmup. Dung chung cho host desktop + Android.
struct StressBench {
    static constexpr te::u32 kWarmupFrames = 30;
    struct Acc {
        te::f64 frameMs = 0, updateMs = 0, recordMs = 0, maxFrameMs = 0;
        te::u32 frames = 0, drawCalls = 0;
    };
    Acc acc[static_cast<te::u32>(StressMode::Count)];
    te::u32 framesInMode = 0;

    void beginMode() { framesInMode = 0; }
    // Xoa so lieu cu cua mode (Android chay vong tron: moi luot bao cao rieng).
    void resetMode(StressMode m) { acc[static_cast<te::u32>(m)] = Acc{}; }
    void add(StressMode m, te::f64 frameMs, const StressFrameStats& s) {
        if (++framesInMode <= kWarmupFrames) {
            return;
        }
        Acc& a = acc[static_cast<te::u32>(m)];
        a.frameMs += frameMs;
        a.updateMs += s.updateMs;
        a.recordMs += s.recordMs;
        a.maxFrameMs = frameMs > a.maxFrameMs ? frameMs : a.maxFrameMs;
        a.drawCalls = s.drawCalls;
        ++a.frames;
    }
    // In 1 dong ket qua cua mode (TE_LOG_INFO tag "stress").
    void report(StressMode m, te::u32 objects) const;
};

class StressApp {
public:
    bool init(te::rhi::Device* dev, te::u32 objectCount);
    void shutdown();
    bool modeSupported(StressMode m) const;
    void setMode(StressMode m) { m_mode = m; }
    StressMode mode() const { return m_mode; }
    te::u32 objectCount() const { return m_count; }
    // Host da goi beginFrame() truoc va endFrame() sau.
    void render(te::u32 width, te::u32 height, te::f32 timeSec);
    const StressFrameStats& lastStats() const { return m_stats; }
    bool saveScreenshotPpm(const char* path);

private:
    static constexpr te::u32 kSlots = 3;

    void ensureDepth(te::u32 width, te::u32 height);
    void writeInstances(te::u8* dst, te::u32 stride, te::f32 t);

    te::rhi::Device* m_dev = nullptr;
    StressMode m_mode = StressMode::DynamicUbo;
    StressFrameStats m_stats;
    te::u32 m_count = 0, m_grid = 1;
    te::rhi::BufferHandle m_vb, m_ib, m_indirect;
    te::rhi::BufferHandle m_frameUbo[kSlots], m_objectUbo[kSlots], m_instanceVb[kSlots];
    te::rhi::TextureHandle m_depth;
    te::rhi::ShaderHandle m_vsDynamic, m_vsInstanced, m_fs;
    te::rhi::BindGroupLayoutHandle m_frameLayout, m_emptyLayout, m_objectLayout;
    te::rhi::BindGroupHandle m_frameGroup[kSlots], m_objectGroup[kSlots];
    te::rhi::PipelineHandle m_psoDynamic, m_psoInstanced;
    te::u32 m_indexCount = 0;
    te::u32 m_objectStride = 0; // stride dynamic UBO (align theo caps)
    te::u32 m_depthW = 0, m_depthH = 0;
    te::u32 m_slot = 0;
};
