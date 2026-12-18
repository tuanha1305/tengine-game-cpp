#pragma once
// Backend Vulkan 1.1 (Android + Windows/Linux). Phase 0: swapchain, render pass cache, pipeline,
// buffer/texture qua VMA, descriptor set, 2-3 frame in flight, xoa tre theo frame.
// Quy uoc: ghi lenh don luong theo thu tu submit -> theo doi layout texture luc record.
#include "vk_common.h"

#include <te/core/containers/slot_map.h>
#include <te/core/containers/vector.h>
#include <te/core/hash.h>
#include <te/core/memory/allocator.h>

namespace te::rhi::vk {

constexpr u32 kMaxFramesInFlight = 3;
constexpr u32 kMaxColorAttachments = 4;
constexpr u32 kMaxAttachments = kMaxColorAttachments * 2 + 1; // color + resolve + depth
constexpr u32 kMaxBindGroups = 4;
constexpr u32 kMaxVertexBindings = 8;
constexpr u32 kMaxVertexAttributes = 16;
constexpr u64 kFramebufferTtlFrames = 64;

// ---------------------------------------------------------------------------
// Resource structs
// ---------------------------------------------------------------------------
struct BufferRes {
    VkBuffer buffer = VK_NULL_HANDLE;
    VmaAllocation alloc = VK_NULL_HANDLE;
    void* mapped = nullptr;
    u64 size = 0;
    MemoryUsage memory = MemoryUsage::GpuOnly;
    bool coherent = true;
};
struct TextureRes {
    VkImage image = VK_NULL_HANDLE;
    VkImageView view = VK_NULL_HANDLE;
    VmaAllocation alloc = VK_NULL_HANDLE; // null voi swapchain image
    TextureDesc desc;
    VkFormat vkFormat = VK_FORMAT_UNDEFINED;
    VkImageLayout layout = VK_IMAGE_LAYOUT_UNDEFINED;
    VkImageAspectFlags aspect = VK_IMAGE_ASPECT_COLOR_BIT;
    u64 bytes = 0;
    bool swapchain = false;
};
struct SamplerRes {
    VkSampler sampler = VK_NULL_HANDLE;
};
struct ShaderRes {
    VkShaderModule module = VK_NULL_HANDLE;
    ShaderStage stage = ShaderStage::Vertex;
    char entry[32] = "main";
};
struct PipelineRes {
    VkPipeline pipeline = VK_NULL_HANDLE;
    VkPipelineLayout layout = VK_NULL_HANDLE;
    VkPipelineBindPoint bindPoint = VK_PIPELINE_BIND_POINT_GRAPHICS;
};
struct LayoutRes {
    VkDescriptorSetLayout layout = VK_NULL_HANDLE;
    Vector<BindGroupLayoutEntry> entries;
    u32 dynamicCount = 0;
    LayoutRes() : entries(systemAllocator(), MemTag::Rhi) {}
};
struct GroupRes {
    VkDescriptorSet set = VK_NULL_HANDLE;
    u32 dynamicCount = 0;
};

// Hang doi xoa tre: resource chi bi huy khi moi frame da dung no xong (fence).
struct Garbage {
    enum class Kind : u8 {
        Buffer,
        Image,
        ImageView,
        Sampler,
        ShaderModule,
        Pipeline,
        PipelineLayout,
        DescriptorSetLayout,
        DescriptorSet,
        Framebuffer,
        RenderPass,
        Swapchain,
    };
    Kind kind = Kind::Buffer;
    u64 handle = 0;
    VmaAllocation alloc = VK_NULL_HANDLE;
    u64 frame = 0; // frame index luc xoa
};

// Render pass cache key (memcmp-able: luon memset 0 truoc khi dien).
struct AttachmentKey {
    VkFormat format = VK_FORMAT_UNDEFINED;
    VkAttachmentLoadOp load = VK_ATTACHMENT_LOAD_OP_DONT_CARE;
    VkAttachmentStoreOp store = VK_ATTACHMENT_STORE_OP_DONT_CARE;
    VkImageLayout initial = VK_IMAGE_LAYOUT_UNDEFINED;
    VkImageLayout final = VK_IMAGE_LAYOUT_UNDEFINED;
    u32 samples = 1;
    u32 hasResolve = 0;
};
struct RenderPassKey {
    AttachmentKey colors[kMaxColorAttachments];
    AttachmentKey depth;
    u32 colorCount = 0;
    u32 hasDepth = 0;
    u32 stencil = 0;
};
struct RenderPassEntry {
    RenderPassKey key;
    VkRenderPass pass = VK_NULL_HANDLE;
};
struct FramebufferKey {
    VkRenderPass pass = VK_NULL_HANDLE;
    VkImageView views[kMaxAttachments] = {};
    u32 viewCount = 0;
    u32 width = 0, height = 0;
};
struct FramebufferEntry {
    FramebufferKey key;
    VkFramebuffer fb = VK_NULL_HANDLE;
    u64 lastUsedFrame = 0;
};

class VulkanDevice;

// ---------------------------------------------------------------------------
// CommandList
// ---------------------------------------------------------------------------
class VulkanCommandList final : public CommandList {
public:
    VulkanCommandList(VulkanDevice& dev, VkCommandBuffer cb) : m_dev(dev), m_cb(cb) {}

    void begin();
    void end();
    VkCommandBuffer handle() const noexcept { return m_cb; }

    void beginRenderPass(const RenderPassDesc& desc) override;
    void nextSubpass() override;
    void endRenderPass() override;
    void setViewport(f32 x, f32 y, f32 w, f32 h, f32 minDepth, f32 maxDepth) override;
    void setScissor(i32 x, i32 y, u32 w, u32 h) override;
    void setPipeline(PipelineHandle pipeline) override;
    void setBindGroup(u32 set, BindGroupHandle group, Span<const u32> dynamicOffsets) override;
    void setVertexBuffer(u32 slot, BufferHandle buffer, u64 offset) override;
    void setIndexBuffer(BufferHandle buffer, IndexFormat format, u64 offset) override;
    void draw(u32 vertexCount, u32 instanceCount, u32 firstVertex, u32 firstInstance) override;
    void drawIndexed(u32 indexCount, u32 instanceCount, u32 firstIndex, i32 vertexOffset, u32 firstInstance) override;
    void drawIndexedIndirect(BufferHandle args, u64 offset, u32 drawCount, u32 stride) override;
    void dispatch(u32 x, u32 y, u32 z) override;
    void copyBuffer(BufferHandle src, u64 srcOffset, BufferHandle dst, u64 dstOffset, u64 size) override;
    void copyBufferToTexture(BufferHandle src, u64 srcOffset, TextureHandle dst, u32 mip, u32 layer) override;
    void pushDebugGroup(const char* name) override;
    void writeTimestamp(u32 index) override;
    void popDebugGroup() override;

private:
    // Pre-rotation: pass ve vao swapchain da xoay -> viewport/scissor logic (x,y,w,h) doi sang toa do image that.
    void rotateRect(f32& x, f32& y, f32& w, f32& h) const;

    VulkanDevice& m_dev;
    VkCommandBuffer m_cb;
    VkPipelineLayout m_pipelineLayout = VK_NULL_HANDLE;
    VkPipelineBindPoint m_bindPoint = VK_PIPELINE_BIND_POINT_GRAPHICS;
    SurfaceTransform m_passTransform = SurfaceTransform::Identity;
    u32 m_passPhysW = 0, m_passPhysH = 0; // kich thuoc framebuffer that
    bool m_inPass = false;
    bool m_hasPipeline = false;
};

struct FrameCtx {
    VkCommandPool pool = VK_NULL_HANDLE;
    VkFence fence = VK_NULL_HANDLE;
    VkSemaphore imageAvailable = VK_NULL_HANDLE;
    Vector<VulkanCommandList*> lists; // tai su dung giua cac frame
    u32 used = 0;
    VkQueryPool tsPool = VK_NULL_HANDLE; // kMaxGpuTimestamps timestamp; reset o command list dau frame
    u32 tsCount = 0;                     // so o da ghi trong frame nay (index lon nhat + 1)
    FrameCtx() : lists(systemAllocator(), MemTag::Rhi) {}
};

// ---------------------------------------------------------------------------
// Device
// ---------------------------------------------------------------------------
class VulkanDevice final : public Device {
public:
    friend class VulkanCommandList;

    VulkanDevice();
    ~VulkanDevice() override;

    bool init(const DeviceDesc& desc);

    const DeviceCaps& caps() const override { return m_caps; }
    const DeviceStats& stats() const override { return m_stats; }

    BufferHandle createBuffer(const BufferDesc& desc, Span<const u8> initialData) override;
    TextureHandle createTexture(const TextureDesc& desc) override;
    SamplerHandle createSampler(const SamplerDesc& desc) override;
    ShaderHandle createShader(const ShaderDesc& desc) override;
    PipelineHandle createRenderPipeline(const RenderPipelineDesc& desc) override;
    PipelineHandle createComputePipeline(const ComputePipelineDesc& desc) override;
    BindGroupLayoutHandle createBindGroupLayout(const BindGroupLayoutDesc& desc) override;
    BindGroupHandle createBindGroup(const BindGroupDesc& desc) override;

    void destroyBuffer(BufferHandle h) override;
    void destroyTexture(TextureHandle h) override;
    void destroySampler(SamplerHandle h) override;
    void destroyShader(ShaderHandle h) override;
    void destroyPipeline(PipelineHandle h) override;
    void destroyBindGroupLayout(BindGroupLayoutHandle h) override;
    void destroyBindGroup(BindGroupHandle h) override;

    void* mapBuffer(BufferHandle h) override;
    void unmapBuffer(BufferHandle h) override;

    bool beginFrame() override;
    TextureHandle swapchainTexture() override;
    void swapchainSize(u32& outWidth, u32& outHeight) const override {
        outWidth = m_swapchain ? m_width : 0u;
        outHeight = m_swapchain ? m_height : 0u;
    }
    SurfaceTransform surfaceTransform() const override { return m_transform; }
    CommandList* beginCommandList(QueueType queue) override;
    void submit(Span<CommandList* const> lists) override;
    void endFrame() override;
    void waitIdle() override;
    u32 gpuTimestamps(Span<u64> outNs) override;
    void resize(u32 width, u32 height) override;
    void setTargetFrameNs(u64 ns) override;
    u64 refreshPeriodNs() const override { return m_refreshNs; }
    bool readbackSwapchain(Vector<u8>& outRgba8, u32& outWidth, u32& outHeight) override;
    bool readbackTexture(TextureHandle texture, Vector<u8>& outRgba8, u32& outWidth, u32& outHeight) override;

private:
    // init (vulkan_device.cpp)
    bool createInstance(const DeviceDesc& desc);
    bool createSurface(const DeviceDesc& desc);
    bool pickPhysicalDevice();
    bool createLogicalDevice();
    bool createAllocator();
    bool createFrames();
    bool createDescriptorPool();
    bool createSwapchain();
    void initFramePacing();
    bool surfaceExtentChanged(); // SUBOPTIMAL: chi tao lai khi kich thuoc/xoay surface khac swapchain
    void createPipelineCache(const DeviceDesc& desc);
    void savePipelineCache();
    void destroySwapchain(bool deferred);

    // helpers (vulkan_device.cpp)
    void pushGarbage(Garbage::Kind kind, u64 handle, VmaAllocation alloc = VK_NULL_HANDLE);
    void flushGarbage(u64 completedFrame);
    void destroyGarbage(const Garbage& g);
    VkRenderPass getRenderPass(const RenderPassKey& key);
    VkRenderPass createRenderPassVk(const RenderPassKey& key);
    VkFramebuffer getFramebuffer(const FramebufferKey& key);
    void invalidateFramebuffers(VkImageView view);
    void purgeFramebuffers();
    void submitPending(VkFence fence, VkSemaphore signal); // submit m_pending (cho imageAvailable neu chua)
    bool readbackImage(TextureRes& tex, Vector<u8>& out, u32& w, u32& h);
    bool headless() const noexcept { return m_surface == VK_NULL_HANDLE; }
    VkCommandBuffer beginImmediate();
    void endImmediate(VkCommandBuffer cb);
    void setDebugName(VkObjectType type, u64 handle, const char* name);
    FrameCtx& frame() noexcept { return m_frames[m_frameSlot]; }
    void transitionImage(VkCommandBuffer cb, TextureRes& tex, VkImageLayout newLayout, VkPipelineStageFlags srcStage,
                         VkAccessFlags srcAccess, VkPipelineStageFlags dstStage, VkAccessFlags dstAccess);

    // resources (vulkan_resources.cpp)
    VkPipelineLayout createPipelineLayout(Span<const BindGroupLayoutHandle> layouts);

    static VKAPI_ATTR VkBool32 VKAPI_CALL debugCallback(VkDebugUtilsMessageSeverityFlagBitsEXT severity,
                                                        VkDebugUtilsMessageTypeFlagsEXT type,
                                                        const VkDebugUtilsMessengerCallbackDataEXT* data, void* user);

    // state
    DeviceCaps m_caps;
    DeviceStats m_stats;
    VkInstance m_instance = VK_NULL_HANDLE;
    VkDebugUtilsMessengerEXT m_messenger = VK_NULL_HANDLE;
    VkSurfaceKHR m_surface = VK_NULL_HANDLE;
    VkPhysicalDevice m_physical = VK_NULL_HANDLE;
    VkPhysicalDeviceProperties m_props{};
    bool m_hasTimestamps = false; // queue family timestampValidBits > 0
    u64 m_tsNs[kMaxGpuTimestamps] = {};
    u32 m_tsValid = 0;
    VkPhysicalDeviceMemoryProperties m_memProps{};
    VkDevice m_device = VK_NULL_HANDLE;
    VkQueue m_queue = VK_NULL_HANDLE;
    u32 m_queueFamily = 0;
    VmaAllocator m_vma = VK_NULL_HANDLE;
    VkDescriptorPool m_descPool = VK_NULL_HANDLE;
    VkCommandPool m_uploadPool = VK_NULL_HANDLE;
    VkFence m_uploadFence = VK_NULL_HANDLE;
    VkPipelineCache m_pipelineCache = VK_NULL_HANDLE;
    char m_pipelineCachePath[512] = {};
    u64 m_pipelineCacheDirtyFrame = ~0ull; // frame tao pipeline moi gan nhat (~0 = da luu); tu luu sau 120 frame
    bool m_hasDebugUtils = false;
    u32 m_apiVersion = makeVersion(1, 1, 0);

    SlotMap<BufferRes, BufferTag> m_buffers;
    SlotMap<TextureRes, TextureTag> m_textures;
    SlotMap<SamplerRes, SamplerTag> m_samplers;
    SlotMap<ShaderRes, ShaderTag> m_shaders;
    SlotMap<PipelineRes, PipelineTag> m_pipelines;
    SlotMap<LayoutRes, BindGroupLayoutTag> m_layouts;
    SlotMap<GroupRes, BindGroupTag> m_groups;
    Vector<Garbage> m_garbage;
    Vector<RenderPassEntry> m_renderPasses;
    Vector<FramebufferEntry> m_framebuffers;

    // swapchain
    VkSwapchainKHR m_swapchain = VK_NULL_HANDLE;
    VkFormat m_swapchainVkFormat = VK_FORMAT_B8G8R8A8_UNORM;
    VkColorSpaceKHR m_swapchainColorSpace = VK_COLOR_SPACE_SRGB_NONLINEAR_KHR;
    VkPresentModeKHR m_presentMode = VK_PRESENT_MODE_FIFO_KHR;
    Vector<TextureHandle> m_swapchainImages;
    Vector<VkSemaphore> m_renderFinished; // 1 per swapchain image
    u32 m_imageIndex = 0;
    u32 m_width = 0, m_height = 0;         // kich thuoc swapchain image that (da xoay neu pre-rotate)
    u32 m_logicalW = 0, m_logicalH = 0;    // kich thuoc cua so / currentExtent (huong app nhin thay)
    SurfaceTransform m_transform = SurfaceTransform::Identity;
    VkSurfaceTransformFlagBitsKHR m_vkTransform = VK_SURFACE_TRANSFORM_IDENTITY_BIT_KHR;
    bool m_preRotate = true;
    bool m_vsync = true;
    // Swappy (Android frame pacing): m_swappy = muon dung (co JNI + vsync); m_swappyActive = swapchain hien tai da init.
    bool m_swappy = false;
    bool m_swappyActive = false;
    void* m_jniEnv = nullptr;
    void* m_jactivity = nullptr;
    void* m_androidWindow = nullptr;
    u64 m_targetFrameNs = 0;
    u64 m_refreshNs = 0;
    bool m_swapchainDirty = true;

    // frames
    FrameCtx m_frames[kMaxFramesInFlight];
    u32 m_framesInFlight = 2;
    u32 m_frameSlot = 0;
    u64 m_frameIndex = 0;
    bool m_frameOpen = false;
    bool m_imageAcquiredPending = false; // imageAvailable chua duoc wait trong submit nao
    Vector<VkCommandBuffer> m_pending;
};

// ---------------------------------------------------------------------------
// Enum mapping (vk_utils.cpp)
// ---------------------------------------------------------------------------
VkAttachmentLoadOp toVk(LoadOp op);
VkAttachmentStoreOp toVk(StoreOp op);
VkPrimitiveTopology toVk(PrimitiveTopology t);
VkCullModeFlags toVk(CullMode c);
VkCompareOp toVk(CompareOp c);
VkBlendFactor toVk(BlendFactor f);
VkBlendOp toVk(BlendOp o);
VkFilter toVk(Filter f);
VkSamplerMipmapMode toVkMip(Filter f);
VkSamplerAddressMode toVk(AddressMode m);
VkShaderStageFlagBits toVk(ShaderStage s);
VkShaderStageFlags stageMaskToVk(u8 mask);
VkDescriptorType toVk(BindingType t);
VkSampleCountFlagBits toVkSamples(u32 n);
VkBufferUsageFlags toVk(BufferUsage u);
VkImageUsageFlags toVk(TextureUsage u, bool depth);

} // namespace te::rhi::vk
