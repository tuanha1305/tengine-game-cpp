#include <te/platform/platform.h>

#include <cstdio>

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

bool fileExists(const char* path) {
    std::FILE* f = std::fopen(path, "rb");
    if (!f) {
        return false;
    }
    std::fclose(f);
    return true;
}

} // namespace te::platform
