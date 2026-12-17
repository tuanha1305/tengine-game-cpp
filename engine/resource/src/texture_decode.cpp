#include <te/resource/texture_decode.h>

#include <te/core/log.h>

#if defined(TE_ASTC_DECODE)
#include <astcenc.h>
#endif

namespace te::resource {

#if defined(TE_ASTC_DECODE)
namespace {

// Cache context giai nen theo (block, srgb) cho MOI THREAD (thread_local): astcenc context khong dung dong thoi
// tren nhieu anh, nen moi worker giu bo rieng -> giai nen song song, khong khoa. Alloc context ton bang tinh toan
// (vai ms) nhung chi 1 lan/thread/bien the; thread ket thuc thi tu free.
struct DecodeCtx {
    u32 bw = 0, bh = 0;
    bool srgb = false;
    astcenc_context* ctx = nullptr;
};
constexpr u32 kMaxCtx = 8;
struct ThreadCtxCache {
    DecodeCtx slots[kMaxCtx];
    u32 count = 0;
    ~ThreadCtxCache() {
        for (u32 i = 0; i < count; ++i) {
            astcenc_context_free(slots[i].ctx);
        }
    }
};
thread_local ThreadCtxCache t_cache;

astcenc_context* getContext(u32 bw, u32 bh, bool srgb) {
    ThreadCtxCache& c = t_cache;
    for (u32 i = 0; i < c.count; ++i) {
        if (c.slots[i].bw == bw && c.slots[i].bh == bh && c.slots[i].srgb == srgb) {
            return c.slots[i].ctx;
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
    if (c.count < kMaxCtx) {
        c.slots[c.count++] = {bw, bh, srgb, ctx};
    } else {
        // Qua nhieu bien the (khong xay ra voi 3 block x 2 profile): thay slot cuoi.
        astcenc_context_free(c.slots[kMaxCtx - 1].ctx);
        c.slots[kMaxCtx - 1] = {bw, bh, srgb, ctx};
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
