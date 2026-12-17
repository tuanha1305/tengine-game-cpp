// te_spv2glsl: SPIR-V -> GLSL ES 3.00 (SPIRV-Cross) cho backend GLES3. Ket qua la van ban NUL-terminated
// (header .glsl.h sinh boi te_add_spirv_shaders).
//
// Quy uoc de backend map (set, binding) ma khong can bang binding rieng:
//   - uniform block        -> ten block "te_u<set>_<binding>"
//   - sampler2D ket hop    -> "te_c<set>_<binding>"            (texture + sampler cung binding)
//   - texture2D + sampler  -> "te_t<set>_<binding>_s<sset>_<sbinding>" (SPIRV-Cross ghep thanh sampler2D)
// Vertex shader: them "uniform highp float te_flipY;" va nhan gl_Position.y voi no (FBO: -1, default FB: +1),
// z clip [0, w] -> [-w, w] (fixup_clipspace) de giu reverse-Z cua engine.
//   te_spv2glsl <in.spv> <out.glsl>
#include <spirv_glsl.hpp>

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

uint32_t setOf(const spirv_cross::Compiler& c, uint32_t id) { return c.get_decoration(id, spv::DecorationDescriptorSet); }
uint32_t bindingOf(const spirv_cross::Compiler& c, uint32_t id) { return c.get_decoration(id, spv::DecorationBinding); }

bool replaceOnce(std::string& s, const char* from, const std::string& to) {
    const size_t p = s.find(from);
    if (p == std::string::npos) {
        return false;
    }
    s.replace(p, std::strlen(from), to);
    return true;
}

} // namespace

int main(int argc, char** argv) {
    if (argc < 3) {
        std::fprintf(stderr, "usage: te_spv2glsl <in.spv> <out.glsl>\n");
        return 2;
    }
    std::vector<uint32_t> spirv;
    if (!readFile(argv[1], spirv)) {
        std::fprintf(stderr, "te_spv2glsl: khong doc duoc %s\n", argv[1]);
        return 1;
    }
    spirv_cross::CompilerGLSL comp(std::move(spirv));
    const spv::ExecutionModel model = comp.get_execution_model();
    if (model != spv::ExecutionModelVertex && model != spv::ExecutionModelFragment) {
        std::fprintf(stderr, "te_spv2glsl: GLES3 chi ho tro vertex/fragment (%s)\n", argv[1]);
        return 1;
    }

    spirv_cross::CompilerGLSL::Options opt;
    opt.es = true;
    opt.version = 300;
    opt.vertex.fixup_clipspace = true; // z: [0, w] -> [-w, w]
    opt.vertex.flip_vert_y = true;     // duoc thay bang nhan te_flipY (xem duoi)
    opt.fragment.default_float_precision = spirv_cross::CompilerGLSL::Options::Highp;
    opt.fragment.default_int_precision = spirv_cross::CompilerGLSL::Options::Highp;
    opt.enable_420pack_extension = false;
    opt.emit_uniform_buffer_as_plain_uniforms = false;
    comp.set_common_options(opt);

    const spirv_cross::ShaderResources res = comp.get_shader_resources();
    if (!res.storage_buffers.empty() || !res.storage_images.empty() || !res.subpass_inputs.empty() ||
        !res.push_constant_buffers.empty()) {
        std::fprintf(stderr, "te_spv2glsl: %s dung SSBO/storage image/subpass input/push constant: GLES 3.0 khong ho tro\n",
                     argv[1]);
        return 1;
    }
    char name[64];
    for (const spirv_cross::Resource& r : res.uniform_buffers) {
        std::snprintf(name, sizeof(name), "te_u%u_%u", setOf(comp, r.id), bindingOf(comp, r.id));
        comp.set_name(r.base_type_id, name); // ten block = ten kieu
        std::snprintf(name, sizeof(name), "te_u%u_%u_i", setOf(comp, r.id), bindingOf(comp, r.id));
        comp.set_name(r.id, name); // ten instance (khong dung, tranh trung)
    }
    for (const spirv_cross::Resource& r : res.sampled_images) {
        std::snprintf(name, sizeof(name), "te_c%u_%u", setOf(comp, r.id), bindingOf(comp, r.id));
        comp.set_name(r.id, name);
    }
    // texture2D + sampler rieng -> ghep thanh sampler2D, dat ten theo ca hai (set, binding).
    comp.build_combined_image_samplers();
    for (const spirv_cross::CombinedImageSampler& c : comp.get_combined_image_samplers()) {
        std::snprintf(name, sizeof(name), "te_t%u_%u_s%u_%u", setOf(comp, c.image_id), bindingOf(comp, c.image_id),
                      setOf(comp, c.sampler_id), bindingOf(comp, c.sampler_id));
        comp.set_name(c.combined_id, name);
    }

    std::string glsl = comp.compile();
    if (model == spv::ExecutionModelVertex) {
        if (!replaceOnce(glsl, "gl_Position.y = -gl_Position.y;", "gl_Position.y *= te_flipY;")) {
            std::fprintf(stderr, "te_spv2glsl: khong tim thay dong flip Y cua SPIRV-Cross trong %s\n", argv[1]);
            return 1;
        }
        if (!replaceOnce(glsl, "#version 300 es\n", "#version 300 es\nuniform highp float te_flipY;\n")) {
            std::fprintf(stderr, "te_spv2glsl: thieu #version 300 es trong %s\n", argv[1]);
            return 1;
        }
    }

    FILE* out = std::fopen(argv[2], "wb");
    if (!out) {
        std::fprintf(stderr, "te_spv2glsl: khong ghi duoc %s\n", argv[2]);
        return 1;
    }
    std::fwrite(glsl.c_str(), 1, glsl.size() + 1, out); // ke ca NUL
    std::fclose(out);
    return 0;
}
