#include <te/platform/platform.h>

#include <cstdio>
#include <cstring>

namespace te::platform {

bool readFile(const char* path, Vector<u8>& out) {
    std::FILE* f = std::fopen(path, "rb");
    if (!f) {
        return false;
    }
    std::fseek(f, 0, SEEK_END);
    const long size = std::ftell(f);
    std::fseek(f, 0, SEEK_SET);
    if (size < 0) {
        std::fclose(f);
        return false;
    }
    out.resize(static_cast<usize>(size));
    const usize read = size > 0 ? std::fread(out.data(), 1, static_cast<usize>(size), f) : 0;
    std::fclose(f);
    return read == static_cast<usize>(size);
}

bool writeFile(const char* path, Span<const u8> data) {
    std::FILE* f = std::fopen(path, "wb");
    if (!f) {
        return false;
    }
    const usize written = data.empty() ? 0 : std::fwrite(data.data(), 1, data.size(), f);
    std::fclose(f);
    return written == data.size();
}

bool writeFileAtomic(const char* path, Span<const u8> data) {
    char tmp[1100];
    if (!path || std::strlen(path) + 5 > sizeof(tmp)) {
        return false;
    }
    std::snprintf(tmp, sizeof(tmp), "%s.tmp", path);
    if (!writeFile(tmp, data)) {
        return false;
    }
    if (!replaceFile(tmp, path)) {
        std::remove(tmp);
        return false;
    }
    return true;
}

bool fileExists(const char* path) {
    std::FILE* f = std::fopen(path, "rb");
    if (!f) {
        return false;
    }
    std::fclose(f);
    return true;
}

const char* thermalStatusName(ThermalStatus st) noexcept {
    switch (st) {
    case ThermalStatus::None: return "binh thuong";
    case ThermalStatus::Light: return "am nhe";
    case ThermalStatus::Moderate: return "nong vua";
    case ThermalStatus::Severe: return "nong";
    case ThermalStatus::Critical: return "rat nong";
    case ThermalStatus::Emergency: return "khan cap";
    case ThermalStatus::Shutdown: return "sap tat";
    default: return "khong ro";
    }
}

} // namespace te::platform
