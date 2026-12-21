#include <te/renderer/zone_env.h>

#include <te/core/math/all.h>
#include <te/resource/asset_views.h>

#include <cmath>

namespace te::renderer {

namespace {

f32 smooth01(f32 x, f32 a, f32 b) noexcept {
    if (b <= a) return x >= b ? 1.0f : 0.0f;
    const f32 t = clamp((x - a) / (b - a), 0.0f, 1.0f);
    return t * t * (3.0f - 2.0f * t);
}

f32 srgbToLinear(f32 c) noexcept { return c <= 0.04045f ? c / 12.92f : std::pow((c + 0.055f) / 1.055f, 2.4f); }
f32 linearToSrgb(f32 c) noexcept {
    c = clamp(c, 0.0f, 1.0f);
    return c <= 0.0031308f ? c * 12.92f : 1.055f * std::pow(c, 1.0f / 2.4f) - 0.055f;
}
float3 hexLinear(u32 hex) noexcept {
    return float3(srgbToLinear(static_cast<f32>((hex >> 16) & 255u) / 255.0f), srgbToLinear(static_cast<f32>((hex >> 8) & 255u) / 255.0f),
                  srgbToLinear(static_cast<f32>(hex & 255u) / 255.0f));
}
float3 lerp3(const float3& a, const float3& b, f32 t) noexcept { return a + (b - a) * t; }
float3 xyz(const float4& v) noexcept { return float3(v.x, v.y, v.z); }

// Palette ambient theo slot (map-environment.js): dem, binh minh, ngay, hoang hon
const u32 kAmbientHex[4] = {0x879edb, 0xffe6d4, 0xe1ebfc, 0xffcfac};
const f32 kNights[4] = {1.0f, 0.31f, 0.0f, 0.16f};

} // namespace

f32 zoneFogScale(f32 distance, u32 mode, f32 density, f32 start, f32 end) noexcept {
    const f32 bound = mode == 1 ? start + 0.32f * (end - start) : ((mode == 2 ? 0.12f : 0.16f) / max(0.00001f, density) + 3.8f);
    return min(1.0f, max(4.0f, bound) / max(1.0f, distance));
}

bool evalZoneEnv(Span<const u8> blob, const ZoneEnvInput& in, SceneLighting& light, ZoneEnvResult* out) {
    using namespace resource;
    const ZoneEnvView v = ZoneEnvView::parse(blob);
    if (!v.valid() || v.header->profileCount == 0) return false;
    const ZoneEnvHeader& h = *v.header;
    const bool cycle = (h.header.flags & ZoneEnvFlag_Cycle) != 0;
    const bool event = !cycle && (h.header.flags & ZoneEnvFlag_Event);
    const bool rain = in.weather == ZoneWeather::Rain && (h.header.flags & ZoneEnvFlag_RainSupported);
    const bool snow = in.weather == ZoneWeather::Snow && (h.header.flags & ZoneEnvFlag_SnowSupported);
    const bool cloud = in.weather != ZoneWeather::Clear;
    const bool supported = !cloud || rain || snow;
    const u32 base = event ? 0u : rain ? 12u : snow ? 16u : 0u;
    f32 hour = std::fmod(in.hour, 24.0f);
    if (hour < 0.0f) hour += 24.0f;

    // --- stage(): cap profile (a, b) + t theo lich ---
    u32 a = 2, b = 2;
    f32 t = 0.0f;
    if (event) {
        a = v.profile(in.eventA) ? in.eventA : 0u;
        b = v.profile(in.eventB) ? in.eventB : a;
        t = clamp(in.eventBlend, 0.0f, 1.0f);
    } else if (cycle) {
        const f32 sched[4] = {h.schedule.x, h.schedule.y, h.schedule.z, h.schedule.w};
        i32 next = -1;
        for (u32 i = 0; i < 4; ++i) {
            if (hour < sched[i]) {
                next = static_cast<i32>(i);
                break;
            }
        }
        const u32 ni = next < 0 ? 0u : static_cast<u32>(next);
        const f32 end = sched[ni];
        const u32 index = h.scheduleSlot[ni] & 3u;
        const f32 until = end + (next < 0 ? 24.0f : 0.0f);
        const f32 previous = sched[(ni + 3u) % 4u];
        const f32 since = previous - (next == 0 ? 24.0f : 0.0f);
        a = (index + 3u) % 4u;
        b = index;
        t = smooth01(hour, max(since, until - (index == 3u ? 4.0f : 3.0f)), until);
    }
    const ZoneEnvProfile* A = v.profile(base + a);
    const ZoneEnvProfile* B = v.profile(base + b);
    if (!A || !B) { // thieu profile mua -> dung troi quang; thieu het -> profile dau tien
        A = v.profile(a);
        B = v.profile(b);
        if (!A || !B) {
            A = B = &v.profiles()[0];
            a = b = A->slot & 3u;
            t = 0.0f;
        }
    }
    const f32 night = cycle ? lerp(kNights[a], kNights[b], t)
                            : lerp((A->flags & ZoneEnvProfileFlag_Night) ? 1.0f : 0.0f,
                                   (B->flags & ZoneEnvProfileFlag_Night) ? 1.0f : 0.0f, t);
    light.bakeGroupA = event && A->bakeGroup < 6 ? A->bakeGroup : 0u;
    light.bakeGroupB = event && B->bakeGroup < 6 ? B->bakeGroup : 0u;
    light.bakeBlend = light.bakeGroupA != light.bakeGroupB ? t : 0.0f;

    // --- illumination(): mat troi quay theo gio quanh huong goc (giu huong goc luc trua) ---
    const f32 angle = ((cycle ? hour : (night > 0.5f ? 0.0f : 12.0f)) - 6.0f) * kPi / 12.0f;
    float3 dir = h.sunDir;
    if (lengthSq(dir) < 1e-8f) dir = float3(0.4f, 1.0f, 0.3f);
    dir = normalize(dir);
    float3 tangent(-dir.z, 0.0f, dir.x);
    if (lengthSq(tangent) < 1e-5f) tangent = float3(1.0f, 0.0f, 0.0f);
    tangent = normalize(tangent);
    const float3 solar = normalize(dir * std::sin(angle) + tangent * std::cos(angle));
    float3 ldir = solar;
    ldir.y = max(0.16f, std::fabs(solar.y));
    light.lightDir = normalize(ldir);
    light.lightIntensity = 1.0f;

    const float3 sunRgb = lerp3(xyz(A->sun), xyz(B->sun), t);
    light.envSun = sunRgb * (lerp(A->sun.w, B->sun.w, t) * (cloud ? 0.3f : 0.57f));
    const u32 i = cycle ? a : (night > 0.5f ? 0u : 2u), j = cycle ? b : i;
    light.envAmbient = lerp3(hexLinear(kAmbientHex[i]), hexLinear(kAmbientHex[j]), t) * ((0.8f - 0.36f * night) * (cloud ? 0.79f : 1.0f));
    float3 haze = lerp3(xyz(A->haze), xyz(B->haze), t);
    if (cloud && !supported) {
        const float3 grey = hexLinear(in.weather == ZoneWeather::Snow ? 0xe3e8f4 : 0x91aab6) * (1.0f - night * 0.68f);
        haze = lerp3(haze, grey, 0.75f);
    }
    if (in.weather == ZoneWeather::Sand) haze = lerp3(haze, hexLinear(0xd4a564) * (1.0f - 0.63f * night), 0.89f);
    light.envHaze = haze;
    light.envSnow = in.weather == ZoneWeather::Snow ? 1.0f : 0.0f;
    light.night = night;

    // --- render(): suong theo RenderSettings + mat do profile (tier) + he so aerial; thoi tiet la: theo kich thuoc canh ---
    const bool fogOn = (h.header.flags & ZoneEnvFlag_Fog) != 0;
    if (supported) {
        const float4& fa = in.qualityTier == 0 ? A->fogLow : A->fogHigh;
        const float4& fb = in.qualityTier == 0 ? B->fogLow : B->fogHigh;
        light.envFogMode = static_cast<u32>(h.fog.x + 0.5f);
        if (light.envFogMode < 1 || light.envFogMode > 3) light.envFogMode = 3;
        light.envFogStart = h.fog.y;
        light.envFogEnd = h.fog.z;
        light.envFogRate = fogOn ? lerp(fa.x, fb.x, t) : 0.0f;
        light.envAerial = true;
        light.envFogScale = zoneFogScale(in.focusDistance, light.envFogMode, light.envFogRate, light.envFogStart, light.envFogEnd);
    } else {
        light.envFogMode = 3;
        light.envFogStart = 0.0f;
        light.envFogEnd = 0.0f;
        light.envFogRate = (in.weather == ZoneWeather::Fog ? 1.14f : 0.59f) / max(8.0f, in.sceneSpan);
        if (in.weather == ZoneWeather::Sand) light.envFogRate = 1.07f / max(8.0f, in.sceneSpan);
        light.envAerial = false;
        light.envFogScale = 1.0f;
    }
    light.envTint = A->mountains + (B->mountains - A->mountains) * t;
    light.envMode = true;
    light.exposure = 0.0f; // game goc khong tonemap
    light.fogColor = haze;
    light.skyColor = light.envAmbient;
    light.groundColor = light.envAmbient;
    light.ambientScale = 1.0f;
    light.clearColor[0] = linearToSrgb(haze.x);
    light.clearColor[1] = linearToSrgb(haze.y);
    light.clearColor[2] = linearToSrgb(haze.z);
    light.clearColor[3] = 1.0f;
    if (out) {
        out->slotA = A->slot;
        out->slotB = B->slot;
        out->t = t;
        out->night = night;
        out->cloud = cloud;
        out->skyA = A->sky;
        out->skyB = B->sky;
        out->lutA = A->lut;
        out->lutB = B->lut;
    }
    return true;
}

} // namespace te::renderer
