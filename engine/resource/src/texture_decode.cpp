#include <te/resource/texture_decode.h>

#include <te/core/log.h>

#if defined(TE_ASTC_DECODE)
#include <astcenc.h>

#include <mutex>
#endif

namespace te::resource {

#if defined(TE_ASTC_DECODE)
namespace {

// Cache context giai nen theo (block, srgb): alloc context ton bang tinh toan; 1 texture ~10 mip dung chung.
struct DecodeCtx {
    u32 bw = 0, bh = 0;
    bool srgb = false;
    astcenc_context* ctx = nullptr;
};
constexpr u32 kMaxCtx = 8;
DecodeCtx g_ctx[kMaxCtx];
u32 g_ctxCount = 0;
std::mutex g_mutex; // astcenc context khong dung dong thoi tren 1 anh -> giai nen tuan tu (desktop dev, du nhanh)

astcenc_context* getContext(u32 bw, u32 bh, bool srgb) {
    for (u32 i = 0; i < g_ctxCount; ++i) {
        if (g_ctx[i].bw == bw && g_ctx[i].bh == bh && g_ctx[i].srgb == srgb) {
            return g_ctx[i].ctx;
        }
    }
    astcenc_config cfg{};
    astcenc_error err = astcenc_config_init(srgb ? ASTCENC_PRF_LDR_SRGB : ASTCENC_PRF_LDR, bw, bh, 1,
                                            ASTCENC_PRE_FASTEST, ASTCENC_FLG_DECOMPRESS_ONLY, &cfg);
    if (err != ASTCENC_SUCCESS) {
        TE_LOG_ERROR("resource", "astcenc config %ux%u: %s", bw, bh, astcenc_get_error_string(err));
        return nullptr;
    }
    astcenc_context* ctx = nullptr;
    err = astcenc_context_alloc(&cfg, 1, &ctx);
    if (err != ASTCENC_SUCCESS) {
        TE_LOG_ERROR("resource", "astcenc context %ux%u: %s", bw, bh, astcenc_get_error_string(err));
        return nullptr;
    }
    if (g_ctxCount < kMaxCtx) {
        g_ctx[g_ctxCount++] = {bw, bh, srgb, ctx};
    } else {
        // Qua nhieu bien the (khong xay ra voi 3 block x 2 profile): thay slot cuoi.
        astcenc_context_free(g_ctx[kMaxCtx - 1].ctx);
        g_ctx[kMaxCtx - 1] = {bw, bh, srgb, ctx};
    }
    return ctx;
}

} // namespace

bool hasAstcDecoder() { return true; }

bool decodeAstcMip(u32 bw, u32 bh, bool srgb, const u8* data, usize size, u32 width, u32 height, u8* outRgba) {
    if (!data || !outRgba || bw == 0 || bh == 0 || width == 0 || height == 0) {
        return false;
    }
    const usize need = static_cast<usize>((width + bw - 1) / bw) * ((height + bh - 1) / bh) * 16;
    if (size < need) {
        TE_LOG_WARN("resource", "ASTC %ux%u mip %ux%u: thieu du lieu (%zu < %zu)", bw, bh, width, height, size, need);
        return false;
    }
    std::lock_guard<std::mutex> lock(g_mutex);
    astcenc_context* ctx = getContext(bw, bh, srgb);
    if (!ctx) {
        return false;
    }
    void* slices[1] = {outRgba};
    astcenc_image img{};
    img.dim_x = width;
    img.dim_y = height;
    img.dim_z = 1;
    img.data_type = ASTCENC_TYPE_U8;
    img.data = slices;
    const astcenc_swizzle swz{ASTCENC_SWZ_R, ASTCENC_SWZ_G, ASTCENC_SWZ_B, ASTCENC_SWZ_A};
    const astcenc_error err = astcenc_decompress_image(ctx, data, need, &img, &swz, 0);
    astcenc_decompress_reset(ctx);
    if (err != ASTCENC_SUCCESS) {
        TE_LOG_WARN("resource", "astcenc decompress %ux%u: %s", width, height, astcenc_get_error_string(err));
        return false;
    }
    return true;
}
#else
bool hasAstcDecoder() { return false; }
bool decodeAstcMip(u32, u32, bool, const u8*, usize, u32, u32, u8*) { return false; }
#endif

} // namespace te::resource
