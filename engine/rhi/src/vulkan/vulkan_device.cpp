// VulkanDevice: khoi tao instance/device/swapchain, frame loop, garbage, cache render pass/framebuffer.
#include "vulkan_device.h"

#include <cstdio>
#include <cstring>

#if TE_HAS_SWAPPY
#include <android/native_window.h>
#include <jni.h>
#include <swappy/swappyVk.h>
#endif

namespace te::rhi::vk {

VulkanDevice::VulkanDevice()
    : m_buffers(systemAllocator(), MemTag::Rhi), m_textures(systemAllocator(), MemTag::Rhi),
      m_samplers(systemAllocator(), MemTag::Rhi), m_shaders(systemAllocator(), MemTag::Rhi),
      m_pipelines(systemAllocator(), MemTag::Rhi), m_layouts(systemAllocator(), MemTag::Rhi),
      m_groups(systemAllocator(), MemTag::Rhi), m_garbage(systemAllocator(), MemTag::Rhi),
      m_renderPasses(systemAllocator(), MemTag::Rhi), m_framebuffers(systemAllocator(), MemTag::Rhi),
      m_swapchainImages(systemAllocator(), MemTag::Rhi), m_renderFinished(systemAllocator(), MemTag::Rhi),
      m_pending(systemAllocator(), MemTag::Rhi) {}

VulkanDevice::~VulkanDevice() {
    if (!m_device) {
        goto instance_only;
    }
    vkDeviceWaitIdle(m_device);
    flushGarbage(~0ull);

    // Resource con song (ro ri phia tren) -> huy truc tiep
    if (m_stats.buffers || m_stats.pipelines || m_stats.bindGroups || m_stats.shaders || m_stats.samplers ||
        m_stats.textures > m_swapchainImages.size()) {
        TE_LOG_WARN("vk", "Ro ri resource: buf=%u tex=%u smp=%u sh=%u pso=%u bg=%u", m_stats.buffers,
                    m_stats.textures - static_cast<u32>(m_swapchainImages.size()), m_stats.samplers, m_stats.shaders,
                    m_stats.pipelines, m_stats.bindGroups);
    }
    m_buffers.forEach([&](BufferHandle, BufferRes& b) { vmaDestroyBuffer(m_vma, b.buffer, b.alloc); });
    m_textures.forEach([&](TextureHandle, TextureRes& t) {
        if (!t.swapchain) {
            vkDestroyImageView(m_device, t.view, nullptr);
            vmaDestroyImage(m_vma, t.image, t.alloc);
        }
    });
    m_samplers.forEach([&](SamplerHandle, SamplerRes& s) { vkDestroySampler(m_device, s.sampler, nullptr); });
    m_shaders.forEach([&](ShaderHandle, ShaderRes& s) { vkDestroyShaderModule(m_device, s.module, nullptr); });
    m_pipelines.forEach([&](PipelineHandle, PipelineRes& p) {
        vkDestroyPipeline(m_device, p.pipeline, nullptr);
        vkDestroyPipelineLayout(m_device, p.layout, nullptr);
    });
    m_layouts.forEach([&](BindGroupLayoutHandle, LayoutRes& l) { vkDestroyDescriptorSetLayout(m_device, l.layout, nullptr); });
    // descriptor set: pool destroy giai phong het

    for (FramebufferEntry& e : m_framebuffers) {
        vkDestroyFramebuffer(m_device, e.fb, nullptr);
    }
    m_framebuffers.clear();
    for (RenderPassEntry& e : m_renderPasses) {
        vkDestroyRenderPass(m_device, e.pass, nullptr);
    }
    m_renderPasses.clear();
    destroySwapchain(false); // co the push garbage moi (framebuffer) -> flush lan cuoi
    flushGarbage(~0ull);
    for (VkSemaphore s : m_renderFinished) {
        vkDestroySemaphore(m_device, s, nullptr);
    }
    for (u32 i = 0; i < kMaxFramesInFlight; ++i) {
        FrameCtx& f = m_frames[i];
        for (VulkanCommandList* l : f.lists) {
            systemAllocator().destroy(l, MemTag::Rhi);
        }
        if (f.pool) {
            vkDestroyCommandPool(m_device, f.pool, nullptr);
        }
        if (f.fence) {
            vkDestroyFence(m_device, f.fence, nullptr);
        }
        if (f.imageAvailable) {
            vkDestroySemaphore(m_device, f.imageAvailable, nullptr);
        }
        if (f.tsPool) {
            vkDestroyQueryPool(m_device, f.tsPool, nullptr);
        }
    }
    if (m_descPool) {
        vkDestroyDescriptorPool(m_device, m_descPool, nullptr);
    }
    if (m_pipelineCache) {
        if (m_pipelineCacheDirtyFrame != ~0ull) {
            savePipelineCache();
        }
        vkDestroyPipelineCache(m_device, m_pipelineCache, nullptr);
    }
    if (m_uploadFence) {
        vkDestroyFence(m_device, m_uploadFence, nullptr);
    }
    if (m_uploadPool) {
        vkDestroyCommandPool(m_device, m_uploadPool, nullptr);
    }
    if (m_vma) {
        vmaDestroyAllocator(m_vma);
    }
#if TE_HAS_SWAPPY
    if (m_swappy) {
        SwappyVk_destroyDevice(m_device);
    }
#endif
    vkDestroyDevice(m_device, nullptr);

instance_only:
    if (m_surface) {
        vkDestroySurfaceKHR(m_instance, m_surface, nullptr);
    }
    if (m_messenger) {
        vkDestroyDebugUtilsMessengerEXT(m_instance, m_messenger, nullptr);
    }
    if (m_instance) {
        vkDestroyInstance(m_instance, nullptr);
    }
}

// ---------------------------------------------------------------------------
// Init
// ---------------------------------------------------------------------------
VKAPI_ATTR VkBool32 VKAPI_CALL VulkanDevice::debugCallback(VkDebugUtilsMessageSeverityFlagBitsEXT severity,
                                                           VkDebugUtilsMessageTypeFlagsEXT,
                                                           const VkDebugUtilsMessengerCallbackDataEXT* data, void*) {
    if (!data || !data->pMessage) {
        return VK_FALSE;
    }
    if (severity & VK_DEBUG_UTILS_MESSAGE_SEVERITY_ERROR_BIT_EXT) {
        TE_LOG_ERROR("vk", "[validation] %s", data->pMessage);
    } else if (severity & VK_DEBUG_UTILS_MESSAGE_SEVERITY_WARNING_BIT_EXT) {
        TE_LOG_WARN("vk", "[validation] %s", data->pMessage);
    } else {
        TE_LOG_DEBUG("vk", "[validation] %s", data->pMessage);
    }
    return VK_FALSE;
}

bool VulkanDevice::init(const DeviceDesc& desc) {
    m_width = m_logicalW = desc.width;
    m_height = m_logicalH = desc.height;
    m_vsync = desc.vsync;
    m_preRotate = desc.preRotate;
    m_targetFrameNs = desc.targetFrameNs;
    m_jniEnv = desc.androidJniEnv;
    m_jactivity = desc.androidActivity;
    m_androidWindow = desc.nativeWindow;
#if TE_HAS_SWAPPY
    m_swappy = desc.framePacing && desc.vsync && m_jniEnv && m_jactivity && desc.nativeWindow;
#endif
    m_framesInFlight = desc.framesInFlight < 1                   ? 1
                       : desc.framesInFlight > kMaxFramesInFlight ? kMaxFramesInFlight
                                                                  : desc.framesInFlight;

    if (volkInitialize() != VK_SUCCESS) {
        TE_LOG_ERROR("vk", "Khong tim thay Vulkan loader (libvulkan / vulkan-1.dll)");
        return false;
    }
    if (!createInstance(desc) || !createSurface(desc) || !pickPhysicalDevice() || !createLogicalDevice() ||
        !createAllocator() || !createFrames() || !createDescriptorPool()) {
        return false;
    }
    createPipelineCache(desc);
    if (!headless() && !createSwapchain()) {
        TE_LOG_WARN("vk", "Swapchain chua tao duoc (cua so 0x0?), se thu lai o beginFrame");
    }
    TE_LOG_INFO("vk", "Vulkan device san sang: %s (frames in flight %u, vsync %d%s)", m_caps.gpuName, m_framesInFlight,
                m_vsync ? 1 : 0, headless() ? ", headless" : "");
    return true;
}

bool VulkanDevice::createInstance(const DeviceDesc& desc) {
    u32 loaderVersion = makeVersion(1, 0, 0);
    if (vkEnumerateInstanceVersion) {
        vkEnumerateInstanceVersion(&loaderVersion);
    }
    if (loaderVersion < makeVersion(1, 1, 0)) {
        TE_LOG_ERROR("vk", "Loader chi ho tro Vulkan %u.%u, can >= 1.1", versionMajor(loaderVersion),
                     versionMinor(loaderVersion));
        return false;
    }
    m_apiVersion = loaderVersion >= makeVersion(1, 3, 0) ? makeVersion(1, 3, 0) : makeVersion(1, 1, 0);

    u32 extCount = 0;
    vkEnumerateInstanceExtensionProperties(nullptr, &extCount, nullptr);
    Vector<VkExtensionProperties> avail(systemAllocator(), MemTag::Rhi);
    avail.resize(extCount);
    vkEnumerateInstanceExtensionProperties(nullptr, &extCount, avail.data());
    auto hasExt = [&](const char* name) {
        for (const VkExtensionProperties& e : avail) {
            if (std::strcmp(e.extensionName, name) == 0) {
                return true;
            }
        }
        return false;
    };

    Vector<const char*> exts(systemAllocator(), MemTag::Rhi);
    for (u32 i = 0; i < desc.instanceExtensionCount; ++i) {
        exts.pushBack(desc.instanceExtensions[i]);
    }
    const bool wantSurface = desc.createSurface != nullptr || desc.nativeWindow != nullptr;
    if (desc.instanceExtensionCount == 0 && wantSurface) {
        exts.pushBack(VK_KHR_SURFACE_EXTENSION_NAME);
#if defined(TE_PLATFORM_ANDROID)
        exts.pushBack("VK_KHR_android_surface");
#endif
    }
    if (desc.enableValidation && hasExt(VK_EXT_DEBUG_UTILS_EXTENSION_NAME)) {
        exts.pushBack(VK_EXT_DEBUG_UTILS_EXTENSION_NAME);
        m_hasDebugUtils = true;
    }
    for (const char* e : exts) {
        if (!hasExt(e)) {
            TE_LOG_ERROR("vk", "Thieu instance extension %s", e);
            return false;
        }
    }

    const char* layers[1] = {"VK_LAYER_KHRONOS_validation"};
    u32 layerCount = 0;
    if (desc.enableValidation) {
        u32 n = 0;
        vkEnumerateInstanceLayerProperties(&n, nullptr);
        Vector<VkLayerProperties> lp(systemAllocator(), MemTag::Rhi);
        lp.resize(n);
        vkEnumerateInstanceLayerProperties(&n, lp.data());
        for (const VkLayerProperties& l : lp) {
            if (std::strcmp(l.layerName, layers[0]) == 0) {
                layerCount = 1;
            }
        }
        if (!layerCount) {
            TE_LOG_WARN("vk", "Khong co VK_LAYER_KHRONOS_validation (cai Vulkan SDK de bat validation)");
        }
    }

    VkApplicationInfo app{};
    app.sType = VK_STRUCTURE_TYPE_APPLICATION_INFO;
    app.pApplicationName = "TEngine";
    app.applicationVersion = makeVersion(0, 1, 0);
    app.pEngineName = "TEngine";
    app.engineVersion = makeVersion(0, 1, 0);
    app.apiVersion = m_apiVersion;

    VkDebugUtilsMessengerCreateInfoEXT dbg{};
    dbg.sType = VK_STRUCTURE_TYPE_DEBUG_UTILS_MESSENGER_CREATE_INFO_EXT;
    dbg.messageSeverity = VK_DEBUG_UTILS_MESSAGE_SEVERITY_WARNING_BIT_EXT | VK_DEBUG_UTILS_MESSAGE_SEVERITY_ERROR_BIT_EXT;
    dbg.messageType = VK_DEBUG_UTILS_MESSAGE_TYPE_VALIDATION_BIT_EXT | VK_DEBUG_UTILS_MESSAGE_TYPE_PERFORMANCE_BIT_EXT;
    dbg.pfnUserCallback = &VulkanDevice::debugCallback;

    VkInstanceCreateInfo ci{};
    ci.sType = VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO;
    ci.pApplicationInfo = &app;
    ci.enabledExtensionCount = static_cast<u32>(exts.size());
    ci.ppEnabledExtensionNames = exts.data();
    ci.enabledLayerCount = layerCount;
    ci.ppEnabledLayerNames = layers;
    if (layerCount && m_hasDebugUtils) {
        ci.pNext = &dbg;
    }
    const VkResult r = vkCreateInstance(&ci, nullptr, &m_instance);
    if (r != VK_SUCCESS) {
        TE_LOG_ERROR("vk", "vkCreateInstance: %s", resultName(r));
        return false;
    }
    volkLoadInstanceOnly(m_instance);
    if (m_hasDebugUtils && layerCount) {
        TE_VK_CHECK(vkCreateDebugUtilsMessengerEXT(m_instance, &dbg, nullptr, &m_messenger));
    }
    TE_LOG_INFO("vk", "Instance Vulkan %u.%u (loader %u.%u.%u), validation=%u, %u extension",
                versionMajor(m_apiVersion), versionMinor(m_apiVersion), versionMajor(loaderVersion),
                versionMinor(loaderVersion), versionPatch(loaderVersion), layerCount, static_cast<u32>(exts.size()));
    return true;
}

bool VulkanDevice::createSurface(const DeviceDesc& desc) {
    if (desc.createSurface) {
        if (!desc.createSurface(m_instance, desc.createSurfaceUser, &m_surface)) {
            TE_LOG_ERROR("vk", "Host khong tao duoc VkSurfaceKHR");
            return false;
        }
        return true;
    }
#if defined(TE_PLATFORM_ANDROID)
    if (desc.nativeWindow) {
        VkAndroidSurfaceCreateInfoKHR ci{};
        ci.sType = VK_STRUCTURE_TYPE_ANDROID_SURFACE_CREATE_INFO_KHR;
        ci.window = static_cast<ANativeWindow*>(desc.nativeWindow);
        const VkResult r = vkCreateAndroidSurfaceKHR(m_instance, &ci, nullptr, &m_surface);
        if (r != VK_SUCCESS) {
            TE_LOG_ERROR("vk", "vkCreateAndroidSurfaceKHR: %s", resultName(r));
            return false;
        }
        return true;
    }
#endif
    TE_LOG_INFO("vk", "Khong co surface: device headless (offscreen)");
    m_surface = VK_NULL_HANDLE;
    return true;
}

bool VulkanDevice::pickPhysicalDevice() {
    u32 count = 0;
    vkEnumeratePhysicalDevices(m_instance, &count, nullptr);
    if (count == 0) {
        TE_LOG_ERROR("vk", "Khong co GPU Vulkan");
        return false;
    }
    Vector<VkPhysicalDevice> devs(systemAllocator(), MemTag::Rhi);
    devs.resize(count);
    vkEnumeratePhysicalDevices(m_instance, &count, devs.data());

    int bestScore = -1;
    for (VkPhysicalDevice pd : devs) {
        VkPhysicalDeviceProperties props;
        vkGetPhysicalDeviceProperties(pd, &props);
        if (props.apiVersion < makeVersion(1, 1, 0)) {
            TE_LOG_INFO("vk", "  bo qua %s (Vulkan %u.%u < 1.1)", props.deviceName, versionMajor(props.apiVersion),
                        versionMinor(props.apiVersion));
            continue;
        }
        // Queue family: graphics + present cung mot family (don gian, du cho mobile)
        u32 qCount = 0;
        vkGetPhysicalDeviceQueueFamilyProperties(pd, &qCount, nullptr);
        Vector<VkQueueFamilyProperties> qs(systemAllocator(), MemTag::Rhi);
        qs.resize(qCount);
        vkGetPhysicalDeviceQueueFamilyProperties(pd, &qCount, qs.data());
        u32 family = ~0u;
        for (u32 i = 0; i < qCount; ++i) {
            VkBool32 present = VK_TRUE;
            if (m_surface) {
                vkGetPhysicalDeviceSurfaceSupportKHR(pd, i, m_surface, &present);
            }
            if ((qs[i].queueFlags & VK_QUEUE_GRAPHICS_BIT) && present) {
                family = i;
                break;
            }
        }
        if (family == ~0u) {
            continue;
        }
        int score = 0;
        switch (props.deviceType) {
        case VK_PHYSICAL_DEVICE_TYPE_DISCRETE_GPU: score = 300; break;
        case VK_PHYSICAL_DEVICE_TYPE_INTEGRATED_GPU: score = 200; break;
        case VK_PHYSICAL_DEVICE_TYPE_VIRTUAL_GPU: score = 100; break;
        default: score = 10; break;
        }
        TE_LOG_INFO("vk", "  GPU: %s (Vulkan %u.%u.%u, type %d)", props.deviceName, versionMajor(props.apiVersion),
                    versionMinor(props.apiVersion), versionPatch(props.apiVersion), static_cast<int>(props.deviceType));
        if (score > bestScore) {
            bestScore = score;
            m_physical = pd;
            m_props = props;
            m_queueFamily = family;
            m_hasTimestamps = qs[family].timestampValidBits > 0 && props.limits.timestampPeriod > 0.0f;
        }
    }
    if (!m_physical) {
        TE_LOG_ERROR("vk", "Khong GPU nao ho tro Vulkan 1.1 + present");
        return false;
    }
    vkGetPhysicalDeviceMemoryProperties(m_physical, &m_memProps);

    VkPhysicalDeviceFeatures feats;
    vkGetPhysicalDeviceFeatures(m_physical, &feats);
    m_caps.backend = Backend::Vulkan;
    m_caps.compute = true;
    m_caps.subpassInput = true;
    m_caps.indirectDraw = feats.multiDrawIndirect == VK_TRUE;
    m_caps.indirectFirstInstance = feats.drawIndirectFirstInstance == VK_TRUE;
    m_caps.astc = feats.textureCompressionASTC_LDR == VK_TRUE;
    m_caps.etc2 = feats.textureCompressionETC2 == VK_TRUE;
    m_caps.bc = feats.textureCompressionBC == VK_TRUE;
    m_caps.maxTextureSize = m_props.limits.maxImageDimension2D;
    {
        const VkSampleCountFlags sc = m_props.limits.framebufferColorSampleCounts & m_props.limits.framebufferDepthSampleCounts;
        m_caps.maxSampleCount = (sc & VK_SAMPLE_COUNT_8_BIT) ? 8u : (sc & VK_SAMPLE_COUNT_4_BIT) ? 4u : (sc & VK_SAMPLE_COUNT_2_BIT) ? 2u : 1u;
    }
    m_caps.maxUniformBufferRange = m_props.limits.maxUniformBufferRange;
    m_caps.maxBoundBindGroups = kMaxBindGroups;
    m_caps.uniformBufferAlignment = static_cast<u32>(m_props.limits.minUniformBufferOffsetAlignment);
    for (u32 i = 0; i < m_memProps.memoryTypeCount; ++i) {
        if (m_memProps.memoryTypes[i].propertyFlags & VK_MEMORY_PROPERTY_LAZILY_ALLOCATED_BIT) {
            m_caps.memorylessAttachment = true;
        }
    }
    std::snprintf(m_caps.gpuName, sizeof(m_caps.gpuName), "%s", m_props.deviceName);
    std::snprintf(m_caps.driverInfo, sizeof(m_caps.driverInfo), "Vulkan %u.%u.%u driver 0x%08x vendor 0x%04x",
                  versionMajor(m_props.apiVersion), versionMinor(m_props.apiVersion), versionPatch(m_props.apiVersion),
                  m_props.driverVersion, m_props.vendorID);
    TE_LOG_INFO("vk", "Chon GPU: %s | %s | astc=%d etc2=%d bc=%d lazy=%d uboAlign=%u", m_caps.gpuName,
                m_caps.driverInfo, m_caps.astc ? 1 : 0, m_caps.etc2 ? 1 : 0, m_caps.bc ? 1 : 0,
                m_caps.memorylessAttachment ? 1 : 0, m_caps.uniformBufferAlignment);
    return true;
}

bool VulkanDevice::createLogicalDevice() {
    const f32 prio = 1.0f;
    VkDeviceQueueCreateInfo qci{};
    qci.sType = VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO;
    qci.queueFamilyIndex = m_queueFamily;
    qci.queueCount = 1;
    qci.pQueuePriorities = &prio;

    VkPhysicalDeviceFeatures avail;
    vkGetPhysicalDeviceFeatures(m_physical, &avail);
    VkPhysicalDeviceFeatures feats{};
    feats.textureCompressionASTC_LDR = avail.textureCompressionASTC_LDR;
    feats.textureCompressionETC2 = avail.textureCompressionETC2;
    feats.textureCompressionBC = avail.textureCompressionBC;
    feats.multiDrawIndirect = avail.multiDrawIndirect;
    feats.drawIndirectFirstInstance = avail.drawIndirectFirstInstance;
    feats.samplerAnisotropy = avail.samplerAnisotropy;
    feats.independentBlend = avail.independentBlend;

    Vector<const char*> exts(systemAllocator(), MemTag::Rhi);
    if (!headless()) {
        exts.pushBack(VK_KHR_SWAPCHAIN_EXTENSION_NAME);
    }
#if TE_HAS_SWAPPY
    // Swappy muon them extension (VK_GOOGLE_display_timing neu co) de do thoi diem present.
    Vector<char> swappyExtStorage(systemAllocator(), MemTag::Rhi);
    Vector<char*> swappyExts(systemAllocator(), MemTag::Rhi);
    if (m_swappy) {
        u32 availCount = 0;
        vkEnumerateDeviceExtensionProperties(m_physical, nullptr, &availCount, nullptr);
        Vector<VkExtensionProperties> availExts(systemAllocator(), MemTag::Rhi);
        availExts.resize(availCount);
        vkEnumerateDeviceExtensionProperties(m_physical, nullptr, &availCount, availExts.data());
        u32 reqCount = 0;
        SwappyVk_determineDeviceExtensions(m_physical, availCount, availExts.data(), &reqCount, nullptr);
        swappyExtStorage.resize(static_cast<usize>(reqCount) * VK_MAX_EXTENSION_NAME_SIZE);
        for (u32 i = 0; i < reqCount; ++i) {
            swappyExts.pushBack(&swappyExtStorage[static_cast<usize>(i) * VK_MAX_EXTENSION_NAME_SIZE]);
        }
        SwappyVk_determineDeviceExtensions(m_physical, availCount, availExts.data(), &reqCount, swappyExts.data());
        for (u32 i = 0; i < reqCount; ++i) {
            if (std::strcmp(swappyExts[i], VK_KHR_SWAPCHAIN_EXTENSION_NAME) != 0) {
                exts.pushBack(swappyExts[i]);
                TE_LOG_INFO("vk", "Swappy yeu cau extension %s", swappyExts[i]);
            }
        }
    }
#endif
    VkDeviceCreateInfo ci{};
    ci.sType = VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO;
    ci.queueCreateInfoCount = 1;
    ci.pQueueCreateInfos = &qci;
    ci.enabledExtensionCount = static_cast<u32>(exts.size());
    ci.ppEnabledExtensionNames = exts.data();
    ci.pEnabledFeatures = &feats;
    const VkResult r = vkCreateDevice(m_physical, &ci, nullptr, &m_device);
    if (r != VK_SUCCESS) {
        TE_LOG_ERROR("vk", "vkCreateDevice: %s", resultName(r));
        return false;
    }
    volkLoadDevice(m_device);
    vkGetDeviceQueue(m_device, m_queueFamily, 0, &m_queue);
#if TE_HAS_SWAPPY
    if (m_swappy) {
        SwappyVk_setQueueFamilyIndex(m_device, m_queue, m_queueFamily);
    }
#endif

    VkCommandPoolCreateInfo pci{};
    pci.sType = VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO;
    pci.flags = VK_COMMAND_POOL_CREATE_TRANSIENT_BIT | VK_COMMAND_POOL_CREATE_RESET_COMMAND_BUFFER_BIT;
    pci.queueFamilyIndex = m_queueFamily;
    TE_VK_CHECK(vkCreateCommandPool(m_device, &pci, nullptr, &m_uploadPool));
    VkFenceCreateInfo fci{};
    fci.sType = VK_STRUCTURE_TYPE_FENCE_CREATE_INFO;
    TE_VK_CHECK(vkCreateFence(m_device, &fci, nullptr, &m_uploadFence));
    return true;
}

bool VulkanDevice::createAllocator() {
    VmaVulkanFunctions fn{};
    fn.vkGetInstanceProcAddr = vkGetInstanceProcAddr;
    fn.vkGetDeviceProcAddr = vkGetDeviceProcAddr;
    VmaAllocatorCreateInfo ci{};
    ci.physicalDevice = m_physical;
    ci.device = m_device;
    ci.instance = m_instance;
    ci.vulkanApiVersion = m_apiVersion;
    ci.pVulkanFunctions = &fn;
    const VkResult r = vmaCreateAllocator(&ci, &m_vma);
    if (r != VK_SUCCESS) {
        TE_LOG_ERROR("vk", "vmaCreateAllocator: %s", resultName(r));
        return false;
    }
    return true;
}

bool VulkanDevice::createFrames() {
    for (u32 i = 0; i < m_framesInFlight; ++i) {
        FrameCtx& f = m_frames[i];
        VkCommandPoolCreateInfo pci{};
        pci.sType = VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO;
        pci.flags = VK_COMMAND_POOL_CREATE_TRANSIENT_BIT;
        pci.queueFamilyIndex = m_queueFamily;
        TE_VK_CHECK(vkCreateCommandPool(m_device, &pci, nullptr, &f.pool));
        VkFenceCreateInfo fci{};
        fci.sType = VK_STRUCTURE_TYPE_FENCE_CREATE_INFO;
        fci.flags = VK_FENCE_CREATE_SIGNALED_BIT;
        TE_VK_CHECK(vkCreateFence(m_device, &fci, nullptr, &f.fence));
        VkSemaphoreCreateInfo sci{};
        sci.sType = VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO;
        TE_VK_CHECK(vkCreateSemaphore(m_device, &sci, nullptr, &f.imageAvailable));
        if (m_hasTimestamps) {
            VkQueryPoolCreateInfo qci{};
            qci.sType = VK_STRUCTURE_TYPE_QUERY_POOL_CREATE_INFO;
            qci.queryType = VK_QUERY_TYPE_TIMESTAMP;
            qci.queryCount = kMaxGpuTimestamps;
            if (vkCreateQueryPool(m_device, &qci, nullptr, &f.tsPool) != VK_SUCCESS) {
                f.tsPool = VK_NULL_HANDLE;
            }
        }
    }
    return true;
}

bool VulkanDevice::createDescriptorPool() {
    // Pool lon dung chung (Phase 0). Sau nay: pool per-frame cho set 2/3 (per-material/per-draw).
    const VkDescriptorPoolSize sizes[] = {
        {VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER, 4096}, {VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER_DYNAMIC, 2048},
        {VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 2048}, {VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE, 8192},
        {VK_DESCRIPTOR_TYPE_SAMPLER, 1024},        {VK_DESCRIPTOR_TYPE_INPUT_ATTACHMENT, 256},
    };
    VkDescriptorPoolCreateInfo ci{};
    ci.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO;
    ci.flags = VK_DESCRIPTOR_POOL_CREATE_FREE_DESCRIPTOR_SET_BIT;
    ci.maxSets = 8192;
    ci.poolSizeCount = static_cast<u32>(TE_ARRAY_COUNT(sizes));
    ci.pPoolSizes = sizes;
    TE_VK_CHECK(vkCreateDescriptorPool(m_device, &ci, nullptr, &m_descPool));
    return m_descPool != VK_NULL_HANDLE;
}

// ---------------------------------------------------------------------------
// Swapchain
// ---------------------------------------------------------------------------
bool VulkanDevice::createSwapchain() {
    VkSurfaceCapabilitiesKHR sc;
    VkResult r = vkGetPhysicalDeviceSurfaceCapabilitiesKHR(m_physical, m_surface, &sc);
    if (r != VK_SUCCESS) {
        TE_LOG_ERROR("vk", "SurfaceCapabilities: %s", resultName(r));
        return false;
    }
    VkExtent2D extent = sc.currentExtent; // huong cua so (logic)
    if (extent.width == 0xFFFFFFFFu) {
        extent.width = m_logicalW < sc.minImageExtent.width   ? sc.minImageExtent.width
                       : m_logicalW > sc.maxImageExtent.width ? sc.maxImageExtent.width
                                                              : m_logicalW;
        extent.height = m_logicalH < sc.minImageExtent.height   ? sc.minImageExtent.height
                        : m_logicalH > sc.maxImageExtent.height ? sc.maxImageExtent.height
                                                                : m_logicalH;
    }
    if (extent.width == 0 || extent.height == 0) {
        return false; // minimized
    }
    const VkExtent2D logical = extent;

    // Pre-rotation (Android): preTransform = currentTransform, image theo huong tu nhien cua man hinh
    // (ROTATE_90/270 -> doi cho W/H). App xoay clip space bang surfaceRotationMatrix(); backend xoay viewport/scissor.
    VkSurfaceTransformFlagBitsKHR preTransform = VK_SURFACE_TRANSFORM_IDENTITY_BIT_KHR;
    SurfaceTransform transform = SurfaceTransform::Identity;
    const VkSurfaceTransformFlagBitsKHR cur = sc.currentTransform;
    if (m_preRotate && (cur == VK_SURFACE_TRANSFORM_ROTATE_90_BIT_KHR || cur == VK_SURFACE_TRANSFORM_ROTATE_180_BIT_KHR ||
                        cur == VK_SURFACE_TRANSFORM_ROTATE_270_BIT_KHR)) {
        preTransform = cur;
        transform = cur == VK_SURFACE_TRANSFORM_ROTATE_90_BIT_KHR    ? SurfaceTransform::Rotate90
                    : cur == VK_SURFACE_TRANSFORM_ROTATE_180_BIT_KHR ? SurfaceTransform::Rotate180
                                                                     : SurfaceTransform::Rotate270;
        if (transform != SurfaceTransform::Rotate180) {
            extent = {logical.height, logical.width};
        }
    } else if (cur != VK_SURFACE_TRANSFORM_IDENTITY_BIT_KHR) {
        if (sc.supportedTransforms & VK_SURFACE_TRANSFORM_IDENTITY_BIT_KHR) {
            TE_LOG_WARN("vk", "Surface currentTransform=0x%x, dung IDENTITY (compositor xoay ho)", static_cast<unsigned>(cur));
        } else {
            preTransform = cur; // khong co IDENTITY: chap nhan, hinh co the sai
        }
    }

    // Format: uu tien BGRA8/RGBA8 UNORM (sRGB encode trong shader tonemap)
    u32 fmtCount = 0;
    vkGetPhysicalDeviceSurfaceFormatsKHR(m_physical, m_surface, &fmtCount, nullptr);
    Vector<VkSurfaceFormatKHR> fmts(systemAllocator(), MemTag::Rhi);
    fmts.resize(fmtCount);
    vkGetPhysicalDeviceSurfaceFormatsKHR(m_physical, m_surface, &fmtCount, fmts.data());
    VkSurfaceFormatKHR chosen{VK_FORMAT_B8G8R8A8_UNORM, VK_COLOR_SPACE_SRGB_NONLINEAR_KHR};
    if (!fmts.empty()) {
        chosen = fmts[0];
    }
    for (const VkSurfaceFormatKHR& f : fmts) {
        if ((f.format == VK_FORMAT_B8G8R8A8_UNORM || f.format == VK_FORMAT_R8G8B8A8_UNORM) &&
            f.colorSpace == VK_COLOR_SPACE_SRGB_NONLINEAR_KHR) {
            chosen = f;
            break;
        }
    }
    m_swapchainVkFormat = chosen.format;
    m_swapchainColorSpace = chosen.colorSpace;
    m_caps.swapchainFormat = fromVkFormat(chosen.format);

    u32 pmCount = 0;
    vkGetPhysicalDeviceSurfacePresentModesKHR(m_physical, m_surface, &pmCount, nullptr);
    Vector<VkPresentModeKHR> pms(systemAllocator(), MemTag::Rhi);
    pms.resize(pmCount);
    vkGetPhysicalDeviceSurfacePresentModesKHR(m_physical, m_surface, &pmCount, pms.data());
    m_presentMode = VK_PRESENT_MODE_FIFO_KHR;
    if (!m_vsync) {
        for (VkPresentModeKHR pm : pms) {
            if (pm == VK_PRESENT_MODE_MAILBOX_KHR) {
                m_presentMode = pm;
                break;
            }
            if (pm == VK_PRESENT_MODE_IMMEDIATE_KHR) {
                m_presentMode = pm;
            }
        }
    }

    u32 imageCount = sc.minImageCount + 1;
    if (imageCount < m_framesInFlight + 1) {
        imageCount = m_framesInFlight + 1;
    }
    if (sc.maxImageCount > 0 && imageCount > sc.maxImageCount) {
        imageCount = sc.maxImageCount;
    }
    VkCompositeAlphaFlagBitsKHR alpha = VK_COMPOSITE_ALPHA_OPAQUE_BIT_KHR;
    if (!(sc.supportedCompositeAlpha & static_cast<VkCompositeAlphaFlagsKHR>(alpha))) {
        alpha = (sc.supportedCompositeAlpha & VK_COMPOSITE_ALPHA_INHERIT_BIT_KHR)
                    ? VK_COMPOSITE_ALPHA_INHERIT_BIT_KHR
                    : VK_COMPOSITE_ALPHA_PRE_MULTIPLIED_BIT_KHR;
    }
    VkImageUsageFlags usage = VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT;
    if (sc.supportedUsageFlags & VK_IMAGE_USAGE_TRANSFER_DST_BIT) {
        usage |= VK_IMAGE_USAGE_TRANSFER_DST_BIT;
    }

    // Optional on presentation surfaces. Screenshots copy from the acquired image.
    usage |= sc.supportedUsageFlags & VK_IMAGE_USAGE_TRANSFER_SRC_BIT;
    VkSwapchainKHR old = m_swapchain;
    VkSwapchainCreateInfoKHR ci{};
    ci.sType = VK_STRUCTURE_TYPE_SWAPCHAIN_CREATE_INFO_KHR;
    ci.surface = m_surface;
    ci.minImageCount = imageCount;
    ci.imageFormat = m_swapchainVkFormat;
    ci.imageColorSpace = m_swapchainColorSpace;
    ci.imageExtent = extent;
    ci.imageArrayLayers = 1;
    ci.imageUsage = usage;
    ci.imageSharingMode = VK_SHARING_MODE_EXCLUSIVE;
    ci.preTransform = preTransform;
    ci.compositeAlpha = alpha;
    ci.presentMode = m_presentMode;
    ci.clipped = VK_TRUE;
    ci.oldSwapchain = old;
    VkSwapchainKHR sw = VK_NULL_HANDLE;
    r = vkCreateSwapchainKHR(m_device, &ci, nullptr, &sw);
    if (r != VK_SUCCESS) {
        TE_LOG_ERROR("vk", "vkCreateSwapchainKHR: %s", resultName(r));
        return false;
    }
    destroySwapchain(true); // huy swapchain cu (deferred) sau khi tao moi thanh cong
    m_swapchain = sw;
    m_width = extent.width;
    m_height = extent.height;
    m_logicalW = logical.width;
    m_logicalH = logical.height;
    m_transform = transform;
    m_vkTransform = cur;

    u32 n = 0;
    vkGetSwapchainImagesKHR(m_device, m_swapchain, &n, nullptr);
    Vector<VkImage> images(systemAllocator(), MemTag::Rhi);
    images.resize(n);
    vkGetSwapchainImagesKHR(m_device, m_swapchain, &n, images.data());
    for (u32 i = 0; i < n; ++i) {
        TextureRes t;
        t.image = images[i];
        t.swapchain = true;
        t.vkFormat = m_swapchainVkFormat;
        t.desc.format = m_caps.swapchainFormat;
        t.desc.width = extent.width;
        t.desc.height = extent.height;
        t.desc.usage = TextureUsage::RenderTarget;
        if (usage & VK_IMAGE_USAGE_TRANSFER_DST_BIT) t.desc.usage = t.desc.usage | TextureUsage::TransferDst;
        if (usage & VK_IMAGE_USAGE_TRANSFER_SRC_BIT) t.desc.usage = t.desc.usage | TextureUsage::TransferSrc;
        t.desc.debugName = "swapchain";
        t.bytes = static_cast<u64>(extent.width) * extent.height * 4;
        VkImageViewCreateInfo vci{};
        vci.sType = VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO;
        vci.image = t.image;
        vci.viewType = VK_IMAGE_VIEW_TYPE_2D;
        vci.format = m_swapchainVkFormat;
        vci.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
        TE_VK_CHECK(vkCreateImageView(m_device, &vci, nullptr, &t.view));
        char name[32];
        std::snprintf(name, sizeof(name), "swapchain[%u]", i);
        setDebugName(VK_OBJECT_TYPE_IMAGE, handleToU64(t.image), name);
        m_swapchainImages.pushBack(m_textures.insert(t));
        ++m_stats.textures;
        m_stats.textureBytes += t.bytes;
    }
    // Semaphore render-finished: 1 per image (tranh reuse semaphore dang cho present)
    while (m_renderFinished.size() < n) {
        VkSemaphoreCreateInfo sci{};
        sci.sType = VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO;
        VkSemaphore s = VK_NULL_HANDLE;
        TE_VK_CHECK(vkCreateSemaphore(m_device, &sci, nullptr, &s));
        m_renderFinished.pushBack(s);
    }
    m_swapchainDirty = false;
    TE_LOG_INFO("vk", "Swapchain %ux%u x%u, format %d, present mode %d, transform %u (cua so %ux%u)", m_width, m_height,
                n, static_cast<int>(m_swapchainVkFormat), static_cast<int>(m_presentMode),
                static_cast<unsigned>(m_transform), m_logicalW, m_logicalH);
    initFramePacing();
    return true;
}

void VulkanDevice::initFramePacing() {
    m_swappyActive = false;
    m_caps.framePacing = false;
#if TE_HAS_SWAPPY
    if (!m_swappy) {
        return;
    }
    u64 refresh = 0;
    if (!SwappyVk_initAndGetRefreshCycleDuration(static_cast<JNIEnv*>(m_jniEnv), static_cast<jobject>(m_jactivity),
                                                 m_physical, m_device, m_swapchain, &refresh)) {
        TE_LOG_WARN("vk", "Swappy init that bai, present thuong");
        return;
    }
    m_refreshNs = refresh;
    m_swappyActive = true;
    m_caps.framePacing = true;
    SwappyVk_setWindow(m_device, m_swapchain, static_cast<ANativeWindow*>(m_androidWindow));
    // Engine tu quyet dinh nhip (dynamic resolution/chat luong) thay vi de Swappy tu ha swap interval.
    SwappyVk_setAutoSwapInterval(false);
    SwappyVk_setSwapIntervalNS(m_device, m_swapchain, m_targetFrameNs ? m_targetFrameNs : refresh);
    const u64 target = m_targetFrameNs ? m_targetFrameNs : refresh;
    TE_LOG_INFO("vk", "Swappy: chu ky man hinh %.2f ms, frame muc tieu %.2f ms", static_cast<f64>(refresh) / 1e6,
                static_cast<f64>(target) / 1e6);
#endif
}

void VulkanDevice::setTargetFrameNs(u64 ns) {
    m_targetFrameNs = ns;
#if TE_HAS_SWAPPY
    if (m_swappyActive) {
        SwappyVk_setSwapIntervalNS(m_device, m_swapchain, ns ? ns : m_refreshNs);
    }
#endif
}

bool VulkanDevice::surfaceExtentChanged() {
    VkSurfaceCapabilitiesKHR sc;
    if (vkGetPhysicalDeviceSurfaceCapabilitiesKHR(m_physical, m_surface, &sc) != VK_SUCCESS) {
        return true;
    }
    if (sc.currentTransform != m_vkTransform) {
        return true; // may xoay -> tao lai voi pre-rotation moi
    }
    if (sc.currentExtent.width == 0xFFFFFFFFu) {
        return false; // surface theo swapchain (desktop): resize() da bao rieng
    }
    return sc.currentExtent.width != m_logicalW || sc.currentExtent.height != m_logicalH;
}

void VulkanDevice::destroySwapchain(bool deferred) {
    for (TextureHandle h : m_swapchainImages) {
        if (TextureRes* t = m_textures.get(h)) {
            invalidateFramebuffers(t->view);
            if (deferred) {
                pushGarbage(Garbage::Kind::ImageView, handleToU64(t->view));
            } else {
                vkDestroyImageView(m_device, t->view, nullptr);
            }
            m_stats.textureBytes -= t->bytes;
            --m_stats.textures;
            m_textures.erase(h);
        }
    }
    m_swapchainImages.clear();
    if (m_swapchain) {
#if TE_HAS_SWAPPY
        if (m_swappyActive) {
            SwappyVk_destroySwapchain(m_device, m_swapchain); // khong con present vao swapchain nay nua
            m_swappyActive = false;
        }
#endif
        if (deferred) {
            pushGarbage(Garbage::Kind::Swapchain, handleToU64(m_swapchain));
        } else {
            vkDestroySwapchainKHR(m_device, m_swapchain, nullptr);
        }
        m_swapchain = VK_NULL_HANDLE;
    }
}

// ---------------------------------------------------------------------------
// Frame loop
// ---------------------------------------------------------------------------
bool VulkanDevice::beginFrame() {
    TE_ASSERT(!m_frameOpen, "beginFrame goi 2 lan");
    if (!headless() && (m_swapchainDirty || !m_swapchain)) {
        vkDeviceWaitIdle(m_device);
        if (!createSwapchain()) {
            return false;
        }
    }
    FrameCtx& f = frame();
    TE_VK_CHECK(vkWaitForFences(m_device, 1, &f.fence, VK_TRUE, ~0ull));
    if (f.tsPool && f.tsCount > 0) {
        // Frame truoc dung slot nay da xong -> doc timestamp (64-bit + availability: o khong ghi = 0)
        u64 raw[kMaxGpuTimestamps * 2] = {};
        const VkResult qr = vkGetQueryPoolResults(m_device, f.tsPool, 0, f.tsCount, sizeof(raw), raw, sizeof(u64) * 2,
                                                  VK_QUERY_RESULT_64_BIT | VK_QUERY_RESULT_WITH_AVAILABILITY_BIT);
        if (qr == VK_SUCCESS || qr == VK_NOT_READY) {
            const f64 period = static_cast<f64>(m_props.limits.timestampPeriod);
            for (u32 i = 0; i < kMaxGpuTimestamps; ++i) {
                m_tsNs[i] = (i < f.tsCount && raw[i * 2 + 1] != 0) ? static_cast<u64>(static_cast<f64>(raw[i * 2]) * period) : 0;
            }
            m_tsValid = f.tsCount;
        }
        f.tsCount = 0;
    }
    // Frame slot nay da xong -> moi frame <= m_frameIndex - framesInFlight da hoan tat
    if (m_frameIndex >= m_framesInFlight) {
        flushGarbage(m_frameIndex - m_framesInFlight);
    }

    if (!headless()) {
        const VkResult r =
            vkAcquireNextImageKHR(m_device, m_swapchain, ~0ull, f.imageAvailable, VK_NULL_HANDLE, &m_imageIndex);
        if (r == VK_ERROR_OUT_OF_DATE_KHR) {
            m_swapchainDirty = true;
            return false;
        }
        if (r == VK_SUBOPTIMAL_KHR) {
            // SUBOPTIMAL cung xay ra khi preTransform != currentTransform (compositor xoay ho): khong tao lai vi the.
            m_swapchainDirty = surfaceExtentChanged();
        } else if (r != VK_SUCCESS) {
            TE_LOG_ERROR("vk", "vkAcquireNextImageKHR: %s", resultName(r));
            return false;
        }
    }
    TE_VK_CHECK(vkResetFences(m_device, 1, &f.fence));
    TE_VK_CHECK(vkResetCommandPool(m_device, f.pool, 0));
    f.used = 0;
    m_pending.clear();
    m_stats.drawCalls = m_stats.dispatches = m_stats.renderPasses = 0;
    m_frameOpen = true;
    m_imageAcquiredPending = !headless();
    return true;
}

TextureHandle VulkanDevice::swapchainTexture() {
    TE_ASSERT(m_frameOpen, "swapchainTexture() ngoai frame");
    if (headless()) {
        return {};
    }
    return m_swapchainImages[m_imageIndex];
}

CommandList* VulkanDevice::beginCommandList(QueueType) {
    TE_ASSERT(m_frameOpen, "beginCommandList ngoai frame");
    FrameCtx& f = frame();
    if (f.used == f.lists.size()) {
        VkCommandBufferAllocateInfo ai{};
        ai.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO;
        ai.commandPool = f.pool;
        ai.level = VK_COMMAND_BUFFER_LEVEL_PRIMARY;
        ai.commandBufferCount = 1;
        VkCommandBuffer cb = VK_NULL_HANDLE;
        TE_VK_CHECK(vkAllocateCommandBuffers(m_device, &ai, &cb));
        f.lists.pushBack(systemAllocator().create<VulkanCommandList>(MemTag::Rhi, *this, cb));
    }
    VulkanCommandList* l = f.lists[f.used++];
    l->begin();
    if (f.used == 1 && f.tsPool) {
        vkCmdResetQueryPool(l->handle(), f.tsPool, 0, kMaxGpuTimestamps); // command list dau frame: reset pool
    }
    return l;
}

void VulkanDevice::submit(Span<CommandList* const> lists) {
    TE_ASSERT(m_frameOpen);
    for (CommandList* l : lists) {
        VulkanCommandList* vl = static_cast<VulkanCommandList*>(l);
        vl->end();
        m_pending.pushBack(vl->handle());
    }
}

void VulkanDevice::endFrame() {
    TE_ASSERT(m_frameOpen, "endFrame khi chua beginFrame");
    FrameCtx& f = frame();
    // Android co the kill process khong qua destructor -> tu luu cache mot luc sau khi co pipeline moi.
    if (m_pipelineCacheDirtyFrame != ~0ull && m_frameIndex - m_pipelineCacheDirtyFrame >= 120) {
        savePipelineCache();
    }
    if (headless()) {
        submitPending(f.fence, VK_NULL_HANDLE); // submit rong van ok: fence de beginFrame cho
        m_frameOpen = false;
        ++m_frameIndex;
        m_frameSlot = static_cast<u32>(m_frameIndex % m_framesInFlight);
        purgeFramebuffers();
        return;
    }

    // Dam bao swapchain image o PRESENT_SRC (frame khong ve gi van present duoc)
    TextureRes* sw = m_textures.get(m_swapchainImages[m_imageIndex]);
    if (sw && sw->layout != VK_IMAGE_LAYOUT_PRESENT_SRC_KHR) {
        VulkanCommandList* l = static_cast<VulkanCommandList*>(beginCommandList(QueueType::Graphics));
        sw->layout = VK_IMAGE_LAYOUT_UNDEFINED; // noi dung khong quan trong
        transitionImage(l->handle(), *sw, VK_IMAGE_LAYOUT_PRESENT_SRC_KHR, VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT,
                        0, VK_PIPELINE_STAGE_BOTTOM_OF_PIPE_BIT, 0);
        l->end();
        m_pending.pushBack(l->handle());
    }

    VkSemaphore signal = m_renderFinished[m_imageIndex];
    submitPending(f.fence, signal);

    VkPresentInfoKHR pi{};
    pi.sType = VK_STRUCTURE_TYPE_PRESENT_INFO_KHR;
    pi.waitSemaphoreCount = 1;
    pi.pWaitSemaphores = &signal;
    pi.swapchainCount = 1;
    pi.pSwapchains = &m_swapchain;
    pi.pImageIndices = &m_imageIndex;
#if TE_HAS_SWAPPY
    const VkResult r = m_swappyActive ? SwappyVk_queuePresent(m_queue, &pi) : vkQueuePresentKHR(m_queue, &pi);
#else
    const VkResult r = vkQueuePresentKHR(m_queue, &pi);
#endif
    if (r == VK_ERROR_OUT_OF_DATE_KHR) {
        m_swapchainDirty = true;
    } else if (r == VK_SUBOPTIMAL_KHR) {
        m_swapchainDirty = m_swapchainDirty || surfaceExtentChanged();
    } else if (r != VK_SUCCESS) {
        TE_LOG_ERROR("vk", "vkQueuePresentKHR: %s", resultName(r));
    }

    m_frameOpen = false;
    ++m_frameIndex;
    m_frameSlot = static_cast<u32>(m_frameIndex % m_framesInFlight);
    purgeFramebuffers();
}

void VulkanDevice::waitIdle() {
    if (m_device) {
        vkDeviceWaitIdle(m_device);
        // A resize or lazy pipeline rebuild can wait while recording the current frame.
        // vkDeviceWaitIdle covers only submitted work. Its pending command buffers may
        // still reference staging buffers and descriptors retired during this frame.
        if (!m_frameOpen) flushGarbage(~0ull);
        else if (m_frameIndex > 0) flushGarbage(m_frameIndex - 1);
    }
}

void VulkanDevice::resize(u32 width, u32 height) {
    if (!headless() && (width != m_logicalW || height != m_logicalH)) {
        m_logicalW = width;
        m_logicalH = height;
        m_swapchainDirty = true;
    }
}

// ---------------------------------------------------------------------------
// Pipeline cache file
// ---------------------------------------------------------------------------
void VulkanDevice::createPipelineCache(const DeviceDesc& desc) {
    Vector<u8> data(systemAllocator(), MemTag::Rhi);
    if (desc.pipelineCachePath && desc.pipelineCachePath[0]) {
        std::snprintf(m_pipelineCachePath, sizeof(m_pipelineCachePath), "%s", desc.pipelineCachePath);
        if (FILE* f = std::fopen(m_pipelineCachePath, "rb")) {
            std::fseek(f, 0, SEEK_END);
            const long len = std::ftell(f);
            std::fseek(f, 0, SEEK_SET);
            if (len > 0) {
                data.resize(static_cast<usize>(len));
                if (std::fread(data.data(), 1, data.size(), f) != data.size()) {
                    data.clear();
                }
            }
            std::fclose(f);
        }
    }
    // Driver tu kiem tra header (vendor/device/UUID); du lieu khong khop se bi bo qua.
    VkPipelineCacheCreateInfo ci{};
    ci.sType = VK_STRUCTURE_TYPE_PIPELINE_CACHE_CREATE_INFO;
    ci.initialDataSize = data.size();
    ci.pInitialData = data.empty() ? nullptr : data.data();
    if (vkCreatePipelineCache(m_device, &ci, nullptr, &m_pipelineCache) != VK_SUCCESS && !data.empty()) {
        ci.initialDataSize = 0;
        ci.pInitialData = nullptr;
        vkCreatePipelineCache(m_device, &ci, nullptr, &m_pipelineCache);
    }
    if (m_pipelineCachePath[0]) {
        TE_LOG_INFO("vk", "Pipeline cache '%s': %llu byte", m_pipelineCachePath, static_cast<unsigned long long>(data.size()));
    }
}

void VulkanDevice::savePipelineCache() {
    if (!m_pipelineCache || !m_pipelineCachePath[0]) {
        return;
    }
    size_t size = 0;
    if (vkGetPipelineCacheData(m_device, m_pipelineCache, &size, nullptr) != VK_SUCCESS || size == 0) {
        return;
    }
    Vector<u8> data(systemAllocator(), MemTag::Rhi);
    data.resize(size);
    if (vkGetPipelineCacheData(m_device, m_pipelineCache, &size, data.data()) != VK_SUCCESS) {
        return;
    }
    if (FILE* f = std::fopen(m_pipelineCachePath, "wb")) {
        const bool ok = std::fwrite(data.data(), 1, size, f) == size;
        std::fclose(f);
        TE_LOG_INFO("vk", "Luu pipeline cache '%s': %llu byte (%s)", m_pipelineCachePath,
                    static_cast<unsigned long long>(size), ok ? "ok" : "LOI");
    }
    m_pipelineCacheDirtyFrame = ~0ull;
}

// ---------------------------------------------------------------------------
// Garbage / caches
// ---------------------------------------------------------------------------
void VulkanDevice::pushGarbage(Garbage::Kind kind, u64 handle, VmaAllocation alloc) {
    if (!handle && !alloc) {
        return;
    }
    Garbage g;
    g.kind = kind;
    g.handle = handle;
    g.alloc = alloc;
    g.frame = m_frameIndex;
    m_garbage.pushBack(g);
}

void VulkanDevice::destroyGarbage(const Garbage& g) {
    switch (g.kind) {
    case Garbage::Kind::Buffer: vmaDestroyBuffer(m_vma, u64ToHandle<VkBuffer>(g.handle), g.alloc); break;
    case Garbage::Kind::Image: vmaDestroyImage(m_vma, u64ToHandle<VkImage>(g.handle), g.alloc); break;
    case Garbage::Kind::ImageView: vkDestroyImageView(m_device, u64ToHandle<VkImageView>(g.handle), nullptr); break;
    case Garbage::Kind::Sampler: vkDestroySampler(m_device, u64ToHandle<VkSampler>(g.handle), nullptr); break;
    case Garbage::Kind::ShaderModule:
        vkDestroyShaderModule(m_device, u64ToHandle<VkShaderModule>(g.handle), nullptr);
        break;
    case Garbage::Kind::Pipeline: vkDestroyPipeline(m_device, u64ToHandle<VkPipeline>(g.handle), nullptr); break;
    case Garbage::Kind::PipelineLayout:
        vkDestroyPipelineLayout(m_device, u64ToHandle<VkPipelineLayout>(g.handle), nullptr);
        break;
    case Garbage::Kind::DescriptorSetLayout:
        vkDestroyDescriptorSetLayout(m_device, u64ToHandle<VkDescriptorSetLayout>(g.handle), nullptr);
        break;
    case Garbage::Kind::DescriptorSet: {
        VkDescriptorSet s = u64ToHandle<VkDescriptorSet>(g.handle);
        vkFreeDescriptorSets(m_device, m_descPool, 1, &s);
        break;
    }
    case Garbage::Kind::Framebuffer:
        vkDestroyFramebuffer(m_device, u64ToHandle<VkFramebuffer>(g.handle), nullptr);
        break;
    case Garbage::Kind::RenderPass: vkDestroyRenderPass(m_device, u64ToHandle<VkRenderPass>(g.handle), nullptr); break;
    case Garbage::Kind::Swapchain:
        vkDestroySwapchainKHR(m_device, u64ToHandle<VkSwapchainKHR>(g.handle), nullptr);
        break;
    }
}

// Xoa moi garbage co frame <= completedFrame (GPU da xong). Garbage duoc them theo thu tu frame tang dan.
void VulkanDevice::flushGarbage(u64 completedFrame) {
    usize n = 0;
    while (n < m_garbage.size() && m_garbage[n].frame <= completedFrame) {
        destroyGarbage(m_garbage[n]);
        ++n;
    }
    if (n > 0) {
        const usize rest = m_garbage.size() - n;
        for (usize i = 0; i < rest; ++i) {
            m_garbage[i] = m_garbage[i + n];
        }
        m_garbage.resize(rest);
    }
}

VkRenderPass VulkanDevice::getRenderPass(const RenderPassKey& key) {
    for (const RenderPassEntry& e : m_renderPasses) {
        if (std::memcmp(&e.key, &key, sizeof(key)) == 0) {
            return e.pass;
        }
    }
    RenderPassEntry e;
    e.key = key;
    e.pass = createRenderPassVk(key);
    m_renderPasses.pushBack(e);
    return e.pass;
}

VkRenderPass VulkanDevice::createRenderPassVk(const RenderPassKey& key) {
    VkAttachmentDescription atts[kMaxAttachments] = {};
    VkAttachmentReference colorRefs[kMaxColorAttachments] = {};
    VkAttachmentReference resolveRefs[kMaxColorAttachments] = {};
    VkAttachmentReference depthRef{};
    u32 n = 0;
    bool anyResolve = false;
    for (u32 i = 0; i < key.colorCount; ++i) {
        const AttachmentKey& k = key.colors[i];
        VkAttachmentDescription& a = atts[n];
        a.format = k.format;
        a.samples = toVkSamples(k.samples);
        a.loadOp = k.load;
        a.storeOp = k.hasResolve ? VK_ATTACHMENT_STORE_OP_DONT_CARE : k.store; // MSAA: chi store resolve
        a.stencilLoadOp = VK_ATTACHMENT_LOAD_OP_DONT_CARE;
        a.stencilStoreOp = VK_ATTACHMENT_STORE_OP_DONT_CARE;
        a.initialLayout = k.initial;
        a.finalLayout = k.hasResolve ? VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL : k.final;
        colorRefs[i] = {n, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL};
        ++n;
        resolveRefs[i] = {VK_ATTACHMENT_UNUSED, VK_IMAGE_LAYOUT_UNDEFINED};
        if (k.hasResolve) {
            anyResolve = true;
            VkAttachmentDescription& rd = atts[n];
            rd.format = k.format;
            rd.samples = VK_SAMPLE_COUNT_1_BIT;
            rd.loadOp = VK_ATTACHMENT_LOAD_OP_DONT_CARE;
            rd.storeOp = k.store;
            rd.stencilLoadOp = VK_ATTACHMENT_LOAD_OP_DONT_CARE;
            rd.stencilStoreOp = VK_ATTACHMENT_STORE_OP_DONT_CARE;
            rd.initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;
            rd.finalLayout = k.final;
            resolveRefs[i] = {n, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL};
            ++n;
        }
    }
    if (key.hasDepth) {
        const AttachmentKey& k = key.depth;
        VkAttachmentDescription& a = atts[n];
        a.format = k.format;
        a.samples = toVkSamples(k.samples);
        a.loadOp = k.load;
        a.storeOp = k.store;
        a.stencilLoadOp = key.stencil ? k.load : VK_ATTACHMENT_LOAD_OP_DONT_CARE;
        a.stencilStoreOp = key.stencil ? k.store : VK_ATTACHMENT_STORE_OP_DONT_CARE;
        a.initialLayout = k.initial;
        a.finalLayout = k.final;
        depthRef = {n, VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL};
        ++n;
    }

    VkSubpassDescription sp{};
    sp.pipelineBindPoint = VK_PIPELINE_BIND_POINT_GRAPHICS;
    sp.colorAttachmentCount = key.colorCount;
    sp.pColorAttachments = colorRefs;
    sp.pResolveAttachments = anyResolve ? resolveRefs : nullptr;
    sp.pDepthStencilAttachment = key.hasDepth ? &depthRef : nullptr;

    // Dependency bao thu: moi ghi truoc do (color/depth/shader/transfer) -> attachment; attachment -> doc sau.
    VkSubpassDependency deps[2] = {};
    deps[0].srcSubpass = VK_SUBPASS_EXTERNAL;
    deps[0].dstSubpass = 0;
    deps[0].srcStageMask = VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT | VK_PIPELINE_STAGE_EARLY_FRAGMENT_TESTS_BIT |
                           VK_PIPELINE_STAGE_LATE_FRAGMENT_TESTS_BIT | VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT |
                           VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT | VK_PIPELINE_STAGE_TRANSFER_BIT;
    deps[0].srcAccessMask = VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT | VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT |
                            VK_ACCESS_SHADER_READ_BIT | VK_ACCESS_SHADER_WRITE_BIT | VK_ACCESS_TRANSFER_WRITE_BIT |
                            VK_ACCESS_TRANSFER_READ_BIT;
    deps[0].dstStageMask = VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT | VK_PIPELINE_STAGE_EARLY_FRAGMENT_TESTS_BIT |
                           VK_PIPELINE_STAGE_LATE_FRAGMENT_TESTS_BIT;
    deps[0].dstAccessMask = VK_ACCESS_COLOR_ATTACHMENT_READ_BIT | VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT |
                            VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_READ_BIT | VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT;
    deps[0].dependencyFlags = VK_DEPENDENCY_BY_REGION_BIT;
    deps[1].srcSubpass = 0;
    deps[1].dstSubpass = VK_SUBPASS_EXTERNAL;
    deps[1].srcStageMask = VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT | VK_PIPELINE_STAGE_EARLY_FRAGMENT_TESTS_BIT |
                           VK_PIPELINE_STAGE_LATE_FRAGMENT_TESTS_BIT;
    deps[1].srcAccessMask = VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT | VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT;
    deps[1].dstStageMask = VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT | VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT |
                           VK_PIPELINE_STAGE_TRANSFER_BIT | VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT |
                           VK_PIPELINE_STAGE_EARLY_FRAGMENT_TESTS_BIT;
    deps[1].dstAccessMask = VK_ACCESS_SHADER_READ_BIT | VK_ACCESS_TRANSFER_READ_BIT | VK_ACCESS_COLOR_ATTACHMENT_READ_BIT |
                            VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT | VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_READ_BIT |
                            VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT;

    VkRenderPassCreateInfo ci{};
    ci.sType = VK_STRUCTURE_TYPE_RENDER_PASS_CREATE_INFO;
    ci.attachmentCount = n;
    ci.pAttachments = atts;
    ci.subpassCount = 1;
    ci.pSubpasses = &sp;
    ci.dependencyCount = 2;
    ci.pDependencies = deps;
    VkRenderPass rp = VK_NULL_HANDLE;
    TE_VK_CHECK(vkCreateRenderPass(m_device, &ci, nullptr, &rp));
    return rp;
}

VkFramebuffer VulkanDevice::getFramebuffer(const FramebufferKey& key) {
    for (FramebufferEntry& e : m_framebuffers) {
        if (std::memcmp(&e.key, &key, sizeof(key)) == 0) {
            e.lastUsedFrame = m_frameIndex;
            return e.fb;
        }
    }
    VkFramebufferCreateInfo ci{};
    ci.sType = VK_STRUCTURE_TYPE_FRAMEBUFFER_CREATE_INFO;
    ci.renderPass = key.pass;
    ci.attachmentCount = key.viewCount;
    ci.pAttachments = key.views;
    ci.width = key.width;
    ci.height = key.height;
    ci.layers = 1;
    FramebufferEntry e;
    e.key = key;
    e.lastUsedFrame = m_frameIndex;
    TE_VK_CHECK(vkCreateFramebuffer(m_device, &ci, nullptr, &e.fb));
    m_framebuffers.pushBack(e);
    return e.fb;
}

void VulkanDevice::invalidateFramebuffers(VkImageView view) {
    for (usize i = 0; i < m_framebuffers.size();) {
        bool hit = false;
        for (u32 v = 0; v < m_framebuffers[i].key.viewCount; ++v) {
            if (m_framebuffers[i].key.views[v] == view) {
                hit = true;
            }
        }
        if (hit) {
            pushGarbage(Garbage::Kind::Framebuffer, handleToU64(m_framebuffers[i].fb));
            m_framebuffers.eraseSwap(i);
        } else {
            ++i;
        }
    }
}

void VulkanDevice::purgeFramebuffers() {
    for (usize i = 0; i < m_framebuffers.size();) {
        if (m_frameIndex - m_framebuffers[i].lastUsedFrame > kFramebufferTtlFrames) {
            pushGarbage(Garbage::Kind::Framebuffer, handleToU64(m_framebuffers[i].fb));
            m_framebuffers.eraseSwap(i);
        } else {
            ++i;
        }
    }
}

void VulkanDevice::submitPending(VkFence fence, VkSemaphore signal) {
    const VkPipelineStageFlags waitStage = VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT;
    VkSubmitInfo si{};
    si.sType = VK_STRUCTURE_TYPE_SUBMIT_INFO;
    si.waitSemaphoreCount = m_imageAcquiredPending ? 1u : 0u;
    si.pWaitSemaphores = &frame().imageAvailable;
    si.pWaitDstStageMask = &waitStage;
    si.commandBufferCount = static_cast<u32>(m_pending.size());
    si.pCommandBuffers = m_pending.data();
    si.signalSemaphoreCount = signal ? 1u : 0u;
    si.pSignalSemaphores = &signal;
    TE_VK_CHECK(vkQueueSubmit(m_queue, 1, &si, fence));
    m_imageAcquiredPending = false;
    m_pending.clear();
}

bool VulkanDevice::readbackSwapchain(Vector<u8>& out, u32& w, u32& h) {
    TE_ASSERT(m_frameOpen, "readbackSwapchain: goi giua beginFrame/endFrame");
    if (headless() || !m_frameOpen) {
        return false;
    }
    TextureRes* sw = m_textures.get(m_swapchainImages[m_imageIndex]);
    if (!sw || !has(sw->desc.usage, TextureUsage::TransferSrc) || !readbackImage(*sw, out, w, h)) {
        return false;
    }
    if (m_transform == SurfaceTransform::Identity) {
        return true;
    }
    // Xoay nguoc ve huong logic (W x H cua cua so) de screenshot/golden test khong phu thuoc may.
    const u32 pw = w, ph = h;
    const u32 lw = m_transform == SurfaceTransform::Rotate180 ? pw : ph;
    const u32 lh = m_transform == SurfaceTransform::Rotate180 ? ph : pw;
    Vector<u8> rot(systemAllocator(), MemTag::Rhi);
    rot.resize(out.size());
    for (u32 y = 0; y < lh; ++y) {
        for (u32 x = 0; x < lw; ++x) {
            u32 sx, sy; // pixel trong image that
            switch (m_transform) {
            case SurfaceTransform::Rotate90: sx = lh - 1 - y; sy = x; break;
            case SurfaceTransform::Rotate270: sx = y; sy = lw - 1 - x; break;
            default: sx = lw - 1 - x; sy = lh - 1 - y; break;
            }
            std::memcpy(&rot[(static_cast<usize>(y) * lw + x) * 4], &out[(static_cast<usize>(sy) * pw + sx) * 4], 4);
        }
    }
    out = std::move(rot);
    w = lw;
    h = lh;
    return true;
}

bool VulkanDevice::readbackTexture(TextureHandle texture, Vector<u8>& out, u32& w, u32& h) {
    TE_ASSERT(m_frameOpen, "readbackTexture: goi giua beginFrame/endFrame");
    TextureRes* t = m_textures.get(texture);
    if (!t || !m_frameOpen) {
        return false;
    }
    if (t->vkFormat != VK_FORMAT_B8G8R8A8_UNORM && t->vkFormat != VK_FORMAT_B8G8R8A8_SRGB &&
        t->vkFormat != VK_FORMAT_R8G8B8A8_UNORM && t->vkFormat != VK_FORMAT_R8G8B8A8_SRGB) {
        TE_LOG_ERROR("vk", "readbackTexture: chi ho tro RGBA8/BGRA8");
        return false;
    }
    return readbackImage(*t, out, w, h);
}

bool VulkanDevice::readbackImage(TextureRes& img, Vector<u8>& out, u32& w, u32& h) {
    TextureRes* sw = &img;
    // 1. Day moi lenh da submit() xuong GPU va cho xong.
    submitPending(m_uploadFence, VK_NULL_HANDLE);
    TE_VK_CHECK(vkWaitForFences(m_device, 1, &m_uploadFence, VK_TRUE, ~0ull));
    TE_VK_CHECK(vkResetFences(m_device, 1, &m_uploadFence));

    // 2. Copy image -> staging.
    w = sw->desc.width;
    h = sw->desc.height;
    const u64 bytes = static_cast<u64>(w) * h * 4;
    VkBufferCreateInfo bci{};
    bci.sType = VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO;
    bci.size = bytes;
    bci.usage = VK_BUFFER_USAGE_TRANSFER_DST_BIT;
    VmaAllocationCreateInfo aci{};
    aci.usage = VMA_MEMORY_USAGE_AUTO;
    aci.flags = VMA_ALLOCATION_CREATE_HOST_ACCESS_RANDOM_BIT | VMA_ALLOCATION_CREATE_MAPPED_BIT;
    VkBuffer staging = VK_NULL_HANDLE;
    VmaAllocation alloc = VK_NULL_HANDLE;
    VmaAllocationInfo info{};
    if (vmaCreateBuffer(m_vma, &bci, &aci, &staging, &alloc, &info) != VK_SUCCESS) {
        return false;
    }
    const VkImageLayout prev = sw->layout;
    VkCommandBuffer cb = beginImmediate();
    transitionImage(cb, *sw, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT,
                    VK_ACCESS_MEMORY_WRITE_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_ACCESS_TRANSFER_READ_BIT);
    VkBufferImageCopy region{};
    region.imageSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1};
    region.imageExtent = {w, h, 1};
    vkCmdCopyImageToBuffer(cb, sw->image, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, staging, 1, &region);
    if (prev != VK_IMAGE_LAYOUT_UNDEFINED) {
        transitionImage(cb, *sw, prev, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_ACCESS_TRANSFER_READ_BIT,
                        VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, VK_ACCESS_MEMORY_READ_BIT);
    }
    endImmediate(cb);
    vmaInvalidateAllocation(m_vma, alloc, 0, VK_WHOLE_SIZE);

    // 3. Chep ve CPU, doi BGRA -> RGBA neu can.
    out.resize(static_cast<usize>(bytes));
    const u8* src = static_cast<const u8*>(info.pMappedData);
    const bool bgra = sw->vkFormat == VK_FORMAT_B8G8R8A8_UNORM || sw->vkFormat == VK_FORMAT_B8G8R8A8_SRGB;
    for (usize i = 0; i < out.size(); i += 4) {
        out[i + 0] = bgra ? src[i + 2] : src[i + 0];
        out[i + 1] = src[i + 1];
        out[i + 2] = bgra ? src[i + 0] : src[i + 2];
        out[i + 3] = src[i + 3];
    }
    vmaDestroyBuffer(m_vma, staging, alloc);
    return true;
}

VkCommandBuffer VulkanDevice::beginImmediate() {
    VkCommandBufferAllocateInfo ai{};
    ai.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO;
    ai.commandPool = m_uploadPool;
    ai.level = VK_COMMAND_BUFFER_LEVEL_PRIMARY;
    ai.commandBufferCount = 1;
    VkCommandBuffer cb = VK_NULL_HANDLE;
    TE_VK_CHECK(vkAllocateCommandBuffers(m_device, &ai, &cb));
    VkCommandBufferBeginInfo bi{};
    bi.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO;
    bi.flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;
    TE_VK_CHECK(vkBeginCommandBuffer(cb, &bi));
    return cb;
}

void VulkanDevice::endImmediate(VkCommandBuffer cb) {
    TE_VK_CHECK(vkEndCommandBuffer(cb));
    VkSubmitInfo si{};
    si.sType = VK_STRUCTURE_TYPE_SUBMIT_INFO;
    si.commandBufferCount = 1;
    si.pCommandBuffers = &cb;
    TE_VK_CHECK(vkQueueSubmit(m_queue, 1, &si, m_uploadFence));
    TE_VK_CHECK(vkWaitForFences(m_device, 1, &m_uploadFence, VK_TRUE, ~0ull));
    TE_VK_CHECK(vkResetFences(m_device, 1, &m_uploadFence));
    vkFreeCommandBuffers(m_device, m_uploadPool, 1, &cb);
}

void VulkanDevice::setDebugName(VkObjectType type, u64 handle, const char* name) {
    if (!m_hasDebugUtils || !name || !vkSetDebugUtilsObjectNameEXT) {
        return;
    }
    VkDebugUtilsObjectNameInfoEXT ni{};
    ni.sType = VK_STRUCTURE_TYPE_DEBUG_UTILS_OBJECT_NAME_INFO_EXT;
    ni.objectType = type;
    ni.objectHandle = handle;
    ni.pObjectName = name;
    vkSetDebugUtilsObjectNameEXT(m_device, &ni);
}

void VulkanDevice::transitionImage(VkCommandBuffer cb, TextureRes& tex, VkImageLayout newLayout,
                                   VkPipelineStageFlags srcStage, VkAccessFlags srcAccess, VkPipelineStageFlags dstStage,
                                   VkAccessFlags dstAccess) {
    if (tex.layout == newLayout) {
        return;
    }
    VkImageMemoryBarrier b{};
    b.sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER;
    b.srcAccessMask = srcAccess;
    b.dstAccessMask = dstAccess;
    b.oldLayout = tex.layout;
    b.newLayout = newLayout;
    b.srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
    b.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
    b.image = tex.image;
    b.subresourceRange = {tex.aspect, 0, VK_REMAINING_MIP_LEVELS, 0, VK_REMAINING_ARRAY_LAYERS};
    vkCmdPipelineBarrier(cb, srcStage, dstStage, 0, 0, nullptr, 0, nullptr, 1, &b);
    tex.layout = newLayout;
}

u32 VulkanDevice::gpuTimestamps(Span<u64> outNs) {
    const u32 n = outNs.size() < m_tsValid ? static_cast<u32>(outNs.size()) : m_tsValid;
    for (u32 i = 0; i < n; ++i) {
        outNs[i] = m_tsNs[i];
    }
    return n;
}

} // namespace te::rhi::vk

namespace te::rhi {

Device* createVulkanDevice(const DeviceDesc& desc) {
    vk::VulkanDevice* dev = new vk::VulkanDevice();
    if (!dev->init(desc)) {
        delete dev;
        return nullptr;
    }
    return dev;
}

} // namespace te::rhi
