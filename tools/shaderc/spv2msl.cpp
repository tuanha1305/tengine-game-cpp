// te_spv2msl: SPIR-V -> MSL (SPIRV-Cross) + bang binding (set, binding) -> slot Metal, dong goi thanh blob
// (te/rhi/shader_blob.h). Dung trong te_add_spirv_shaders; header .msl.h sinh ra duoc commit.
//   te_spv2msl <in.spv> <out.blob> [--ios]
#include <spirv_msl.hpp>

#include <te/rhi/shader_blob.h>

#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

namespace {

bool readFile(const char* path, std::vector<uint32_t>& words) {
    FILE* f = std::fopen(path, "rb");
    if (!f) {
        return false;
    }
    std::fseek(f, 0, SEEK_END);
    const long len = std::ftell(f);
    std::fseek(f, 0, SEEK_SET);
    if (len <= 0 || (len % 4) != 0) {
        std::fclose(f);
        return false;
    }
    words.resize(static_cast<size_t>(len) / 4);
    const size_t got = std::fread(words.data(), 1, static_cast<size_t>(len), f);
    std::fclose(f);
    return got == static_cast<size_t>(len);
}

void addBindings(spirv_cross::CompilerMSL& comp, const spirv_cross::SmallVector<spirv_cross::Resource>& list,
                 te::rhi::MslBindingKind kind, std::vector<te::rhi::MslBinding>& out, bool secondarySampler = false) {
    for (const spirv_cross::Resource& r : list) {
        te::rhi::MslBinding b;
        b.set = static_cast<uint8_t>(comp.get_decoration(r.id, spv::DecorationDescriptorSet));
        b.binding = static_cast<uint8_t>(comp.get_decoration(r.id, spv::DecorationBinding));
        b.kind = static_cast<uint8_t>(kind);
        b.slot = static_cast<uint8_t>(comp.get_automatic_msl_resource_binding(r.id));
        out.push_back(b);
        if (secondarySampler) { // sampler2D ket hop: them sampler cung (set, binding)
            te::rhi::MslBinding s = b;
            s.kind = static_cast<uint8_t>(te::rhi::MslBindingKind::Sampler);
            s.slot = static_cast<uint8_t>(comp.get_automatic_msl_resource_binding_secondary(r.id));
            out.push_back(s);
        }
    }
}

} // namespace

int main(int argc, char** argv) {
    if (argc < 3) {
        std::fprintf(stderr, "usage: te_spv2msl <in.spv> <out.blob> [--ios]\n");
        return 2;
    }
    bool ios = false;
    for (int i = 3; i < argc; ++i) {
        if (std::strcmp(argv[i], "--ios") == 0) {
            ios = true;
        }
    }
    std::vector<uint32_t> spirv;
    if (!readFile(argv[1], spirv)) {
        std::fprintf(stderr, "te_spv2msl: khong doc duoc %s\n", argv[1]);
        return 1;
    }

    spirv_cross::CompilerMSL comp(std::move(spirv));
    spirv_cross::CompilerMSL::Options opt;
    opt.platform = ios ? spirv_cross::CompilerMSL::Options::iOS : spirv_cross::CompilerMSL::Options::macOS;
    opt.set_msl_version(2, 1);
    opt.enable_decoration_binding = false; // slot do SPIRV-Cross cap, ghi lai trong bang binding
    opt.pad_fragment_output_components = true;
    opt.force_active_argument_buffer_resources = false;
    comp.set_msl_options(opt);

    // Vertex buffer cua RHI o [[buffer(30 - slot)]]: khong can khai bao, app dat trong MTLVertexDescriptor.
    const std::string msl = comp.compile();

    te::rhi::MslBlobHeader h;
    switch (comp.get_execution_model()) {
    case spv::ExecutionModelVertex: h.stage = 0; break;
    case spv::ExecutionModelFragment: h.stage = 1; break;
    case spv::ExecutionModelGLCompute:
        h.stage = 2;
        for (uint32_t i = 0; i < 3; ++i) {
            h.workgroup[i] = comp.get_execution_mode_argument(spv::ExecutionModeLocalSize, i);
            if (h.workgroup[i] == 0) {
                h.workgroup[i] = 1;
            }
        }
        break;
    default: std::fprintf(stderr, "te_spv2msl: execution model khong ho tro\n"); return 1;
    }

    std::vector<te::rhi::MslBinding> bindings;
    const spirv_cross::ShaderResources res = comp.get_shader_resources();
    addBindings(comp, res.uniform_buffers, te::rhi::MslBindingKind::Buffer, bindings);
    addBindings(comp, res.storage_buffers, te::rhi::MslBindingKind::Buffer, bindings);
    addBindings(comp, res.separate_images, te::rhi::MslBindingKind::Texture, bindings);
    addBindings(comp, res.storage_images, te::rhi::MslBindingKind::Texture, bindings);
    addBindings(comp, res.subpass_inputs, te::rhi::MslBindingKind::Texture, bindings);
    addBindings(comp, res.sampled_images, te::rhi::MslBindingKind::Texture, bindings, true);
    addBindings(comp, res.separate_samplers, te::rhi::MslBindingKind::Sampler, bindings);
    h.bindingCount = static_cast<uint32_t>(bindings.size());
    h.sourceSize = static_cast<uint32_t>(msl.size() + 1);

    FILE* out = std::fopen(argv[2], "wb");
    if (!out) {
        std::fprintf(stderr, "te_spv2msl: khong ghi duoc %s\n", argv[2]);
        return 1;
    }
    std::fwrite(&h, sizeof(h), 1, out);
    if (!bindings.empty()) {
        std::fwrite(bindings.data(), sizeof(te::rhi::MslBinding), bindings.size(), out);
    }
    std::fwrite(msl.c_str(), 1, msl.size() + 1, out);
    std::fclose(out);
    return 0;
}
