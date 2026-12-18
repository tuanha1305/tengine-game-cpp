#pragma once
// Tien ich sample Android: chon backend / scene luc chay bang system property (khong can build lai):
//   adb shell setprop debug.tengine.backend gles3   (vulkan | gles3; rong = Vulkan)
//   adb shell setprop debug.tengine.scene Fox       (ten zone trong manifest; rong = mac dinh cua sample)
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

// Ten scene tu property (buffer caller giu), hoac fallback.
inline const char* androidScene(char (&buf)[PROP_VALUE_MAX], const char* fallback) {
    if (__system_property_get("debug.tengine.scene", buf) > 0 && buf[0] != '\0') {
        return buf;
    }
    return fallback;
}

} // namespace sample
