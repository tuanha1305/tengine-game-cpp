#pragma once
// Module audio (docs/02 §4.10): miniaudio engine, bus (Master/BGM/Ambient/SFX/UI/Voice), voice pool co uu tien,
// nguon 3D (linear near/far), BGM crossfade, clip = asset AudioClip (Ogg/WAV giu nguyen, giai ma khi phat).
// Headless (test/CI): AudioConfig::noDevice -> tu tron bang readPcm().
// Phu thuoc cho phep: te::core te::platform te::resource
#include <te/core/containers/span.h>
#include <te/core/containers/vector.h>
#include <te/core/math/vec.h>
#include <te/core/types.h>
#include <te/resource/asset_format.h>

namespace te::audio {

enum class AudioBus : u8 { Master = 0, Bgm, Ambient, Sfx, Ui, Voice, Count };
TE_API const char* audioBusName(AudioBus b);

struct AudioConfig {
    u32 voices = 24;      // voice pool (Low 16 / High 32)
    u32 sampleRate = 0;   // 0 = theo thiet bi (headless: 48000)
    u32 channels = 2;
    bool noDevice = false; // khong mo thiet bi: readPcm() keo du lieu (test/CI/server)
};

struct AudioStats {
    u64 updates = 0;
    u32 clips = 0;         // clip dang giu
    u32 voicesActive = 0;  // voice dang phat (ke ca dang fade out)
    u32 voicesStarted = 0; // tong lan play() thanh cong
    u32 voicesStolen = 0;  // play() lay cho voice uu tien thap hon
    u32 voicesRejected = 0; // play() bi tu choi (pool day, uu tien khong du)
    u32 decodeErrors = 0;
    f32 updateMs = 0.0f;
    u32 deviceSampleRate = 0, deviceChannels = 0;
    char backend[32] = "";
};

struct ClipHandle {
    u32 value = 0;
    bool isValid() const noexcept { return value != 0; }
    bool operator==(const ClipHandle&) const noexcept = default;
};
struct VoiceHandle {
    u32 value = 0;
    bool isValid() const noexcept { return value != 0; }
    bool operator==(const VoiceHandle&) const noexcept = default;
};

struct PlayDesc {
    AudioBus bus = AudioBus::Sfx;
    f32 volume = 1.0f;
    f32 pitch = 1.0f;
    bool loop = false;
    bool spatial = false; // vi tri 3D + suy giam tuyen tinh near..far
    float3 position;
    f32 nearDistance = 5.0f;
    f32 farDistance = 30.0f;
    u8 priority = 128;    // cao hon = kho bi lay cho (BGM 255)
    f32 fadeInSec = 0.0f;
};

// Doc metadata clip (kenh, tan so, so frame) tu byte Ogg/WAV bang decoder; dung cho cooker va kiem tra.
TE_API bool probeClip(Span<const u8> fileBytes, resource::AudioCodec codec, resource::AudioClipHeader& out);
// Goi blob asset AudioClip (header + byte file) -> out. frames/sampleRate/channels lay tu probe neu = 0.
TE_API bool makeClipBlob(Span<const u8> fileBytes, resource::AudioCodec codec, bool stream, Vector<u8>& out);

class AudioSystem {
public:
    AudioSystem() = default;
    ~AudioSystem();
    TE_NONCOPYABLE(AudioSystem);

    TE_API bool init(const AudioConfig& cfg);
    TE_API void shutdown();
    TE_API void update(f32 dt);
    bool isInitialized() const noexcept { return m_impl != nullptr; }
    const AudioStats& stats() const noexcept { return m_stats; }
    static const char* moduleName() noexcept { return "audio"; }

    // Clip: blob asset AudioClip (sao chep vao he thong; blob goc co the huy sau khi goi).
    TE_API ClipHandle loadClip(Span<const u8> assetBlob, const char* debugName = nullptr);
    TE_API void unloadClip(ClipHandle h); // voice dang dung clip tiep tuc toi khi dung; giai phong sau
    TE_API bool clipValid(ClipHandle h) const noexcept;
    TE_API f32 clipDurationSec(ClipHandle h) const noexcept;

    // Voice
    TE_API VoiceHandle play(ClipHandle clip, const PlayDesc& desc);
    TE_API void stop(VoiceHandle v, f32 fadeOutSec = 0.0f);
    TE_API void stopAll(f32 fadeOutSec = 0.0f);
    TE_API bool isPlaying(VoiceHandle v) const noexcept;
    TE_API void setVoicePosition(VoiceHandle v, float3 p);
    TE_API void setVoiceVolume(VoiceHandle v, f32 volume);

    // BGM: crossfade voi bai dang phat (bus Bgm, loop, uu tien 255). Clip khong hop le = chi fade out bai cu.
    TE_API void playBgm(ClipHandle clip, f32 fadeSec = 1.0f, f32 volume = 1.0f);
    VoiceHandle bgmVoice() const noexcept { return m_bgm; }

    TE_API void setBusVolume(AudioBus bus, f32 volume);
    TE_API f32 busVolume(AudioBus bus) const noexcept;
    TE_API void setListener(float3 position, float3 forward, float3 up);
    TE_API void setPaused(bool paused); // app vao nen (Android onPause)

    // Headless (noDevice): tron frameCount frame f32 xen ke (channels cua cfg) -> out; tra ve so frame tron duoc.
    TE_API u32 readPcm(f32* out, u32 frameCount);

private:
    struct Impl;
    Impl* m_impl = nullptr;
    AudioConfig m_config;
    AudioStats m_stats;
    VoiceHandle m_bgm;
};

} // namespace te::audio
