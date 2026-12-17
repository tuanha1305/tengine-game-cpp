#pragma once
// Dinh dang blob shader cho backend Metal (va sau nay GLES3): header + bang binding + ma nguon.
// Sinh boi tools/shaderc (te_spv2msl) tu SPIR-V qua SPIRV-Cross; backend doc o createShader.
// Header nay khong phu thuoc te/core de tool offline dung duoc.
#include <cstdint>
#include <cstring>

namespace te::rhi {

// "TMSL" little-endian
constexpr uint32_t kMslBlobMagic = 0x4C534D54u;
constexpr uint32_t kMslBlobVersion = 1;

enum class MslBindingKind : uint8_t { Buffer = 0, Texture = 1, Sampler = 2 };

struct MslBinding {
    uint8_t set = 0;
    uint8_t binding = 0;
    uint8_t kind = 0; // MslBindingKind
    uint8_t slot = 0; // index [[buffer(n)]] / [[texture(n)]] / [[sampler(n)]] trong MSL
};

struct MslBlobHeader {
    uint32_t magic = kMslBlobMagic;
    uint32_t version = kMslBlobVersion;
    uint32_t stage = 0; // 0 vertex, 1 fragment, 2 compute (khop rhi::ShaderStage)
    uint32_t bindingCount = 0;
    uint32_t workgroup[3] = {1, 1, 1}; // compute local size
    uint32_t sourceSize = 0;           // byte MSL ke ca NUL cuoi
    // Theo sau: MslBinding[bindingCount], roi char source[sourceSize]
};

// Vertex buffer cua RHI (binding slot v) nam o [[buffer(kMslVertexBufferBase - v)]] de khong dung UBO (0..).
constexpr uint32_t kMslVertexBufferBase = 30;
constexpr uint32_t kMslMaxVertexBindings = 8;

struct MslBlobView {
    MslBlobHeader header; // ban sao (blob trong mang unsigned char co the khong align)
    const MslBinding* bindings = nullptr;
    const char* source = nullptr;
};

// Tra ve false neu blob sai dinh dang.
inline bool parseMslBlob(const void* data, size_t size, MslBlobView& out) {
    if (!data || size < sizeof(MslBlobHeader)) {
        return false;
    }
    MslBlobHeader h;
    std::memcpy(&h, data, sizeof(h));
    if (h.magic != kMslBlobMagic || h.version != kMslBlobVersion) {
        return false;
    }
    const size_t need = sizeof(MslBlobHeader) + sizeof(MslBinding) * h.bindingCount + h.sourceSize;
    if (need > size || h.sourceSize == 0) {
        return false;
    }
    const uint8_t* p = static_cast<const uint8_t*>(data);
    out.header = h;
    out.bindings = reinterpret_cast<const MslBinding*>(p + sizeof(MslBlobHeader));
    out.source = reinterpret_cast<const char*>(p + sizeof(MslBlobHeader) + sizeof(MslBinding) * h.bindingCount);
    return out.source[h.sourceSize - 1] == '\0';
}

} // namespace te::rhi
