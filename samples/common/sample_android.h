#pragma once
// Tien ich sample Android: chon backend luc chay bang system property (khong can build lai):
//   adb shell setprop debug.tengine.backend gles3   (vulkan | gles3; rong = Vulkan)
#include <te/rhi/rhi.h>

#include <cstring>
#include <sys/system_properties.h>

namespace sample {

inline te::rhi::Backend androidBackend() {
    char v[PROP_VALUE_MAX] = {};
    if (__system_property_get("debug.tengine.backend", v) > 0) {
        if (std::strcmp(v, "gles3") == 0 && te::rhi::isBackendCompiled(te::rhi::Backend::Gles3)) {
            return te::rhi::Backend::Gles3;
        }
    }
    return te::rhi::Backend::Vulkan;
}

} // namespace sample
