#include <te/audio/audio.h>

#include <te/core/assert.h>
#include <te/core/log.h>
#include <te/core/math/math.h>
#include <te/core/time.h>
#include <te/resource/asset_views.h>

#include "miniaudio_config.h"
#if defined(__GNUC__) || defined(__clang__)
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wconversion"
#pragma GCC diagnostic ignored "-Wsign-conversion"
#pragma GCC diagnostic ignored "-Wold-style-cast"
#pragma GCC diagnostic ignored "-Wshadow"
#pragma GCC diagnostic ignored "-Wdouble-promotion"
#pragma GCC diagnostic ignored "-Wcast-align"
#pragma GCC diagnostic ignored "-Wunused-function"
#pragma GCC diagnostic ignored "-Wunused-parameter"
#pragma GCC diagnostic ignored "-Wpedantic"
#if defined(__clang__)
#pragma GCC diagnostic ignored "-Wzero-as-null-pointer-constant"
#pragma GCC diagnostic ignored "-Wmissing-braces"
#endif
#endif
#if defined(_MSC_VER)
#pragma warning(push, 0)
#endif
#define STB_VORBIS_HEADER_ONLY
#include "extras/stb_vorbis.c"
#include "miniaudio.h"
#if defined(_MSC_VER)
#pragma warning(pop)
#endif
#if defined(__GNUC__) || defined(__clang__)
#pragma GCC diagnostic pop
#endif

#include <cstdio>
#include <cstring>

namespace te::audio {

using resource::AudioClipHeader;
using resource::AudioClipView;
using resource::AudioCodec;

const char* audioBusName(AudioBus b) {
    switch (b) {
    case AudioBus::Master: return "master";
    case AudioBus::Bgm: return "bgm";
    case AudioBus::Ambient: return "ambient";
    case AudioBus::Sfx: return "sfx";
    case AudioBus::Ui: return "ui";
    case AudioBus::Voice: return "voice";
    default: return "?";
    }
}

namespace {

constexpr u32 kBusCount = static_cast<u32>(AudioBus::Count);
constexpr f32 kDefaultBusVolume[kBusCount] = {1.0f, 0.6f, 0.8f, 1.0f, 1.0f, 1.0f};

ma_encoding_format encodingOf(AudioCodec c) {
    return c == AudioCodec::AudioCodec_Wav ? ma_encoding_format_wav : ma_encoding_format_vorbis;
}

u32 packHandle(u32 index, u32 gen) {
    return ((gen & 0xFFFFu) << 16) | ((index + 1) & 0xFFFFu);
}
u32 handleIndex(u32 value) {
    return (value & 0xFFFFu) - 1u;
}
u32 handleGen(u32 value) {
    return value >> 16;
}

} // namespace

bool probeClip(Span<const u8> fileBytes, AudioCodec codec, AudioClipHeader& out) {
    ma_decoder_config dc = ma_decoder_config_init(ma_format_f32, 0, 0);
    dc.encodingFormat = encodingOf(codec);
    ma_decoder dec;
    if (ma_decoder_init_memory(fileBytes.data(), fileBytes.size(), &dc, &dec) != MA_SUCCESS) {
        return false;
    }
    ma_format fmt;
    ma_uint32 channels = 0, rate = 0;
    ma_decoder_get_data_format(&dec, &fmt, &channels, &rate, nullptr, 0);
    ma_uint64 frames = 0;
    ma_decoder_get_length_in_pcm_frames(&dec, &frames);
    ma_decoder_uninit(&dec);
    if (channels == 0 || rate == 0) {
        return false;
    }
    out.codec = static_cast<u8>(codec);
    out.channels = static_cast<u8>(channels > 255 ? 255 : channels);
    out.sampleRate = rate;
    out.frames = frames > 0xFFFFFFFFull ? 0xFFFFFFFFu : static_cast<u32>(frames);
    return true;
}

bool makeClipBlob(Span<const u8> fileBytes, AudioCodec codec, bool stream, Vector<u8>& out) {
    AudioClipHeader h;
    if (!probeClip(fileBytes, codec, h)) {
        return false;
    }
    h.header.type = static_cast<u16>(resource::AssetType::AudioClip);
    h.header.flags = stream ? resource::AudioClipFlag_Stream : 0u;
    h.dataOffset = alignUp(static_cast<u32>(sizeof(AudioClipHeader)), 16u);
    h.dataSize = static_cast<u32>(fileBytes.size());
    h.header.size = alignUp(h.dataOffset + h.dataSize, 16u);
    out.resize(h.header.size, 0);
    std::memcpy(out.data(), &h, sizeof(h));
    std::memcpy(out.data() + h.dataOffset, fileBytes.data(), fileBytes.size());
    return AudioClipView::parse(out.span()).valid();
}

// ---------------------------------------------------------------------------
struct AudioSystem::Impl {
    struct Clip {
        Vector<u8> blob{systemAllocator(), MemTag::Audio};
        u32 gen = 1;
        u32 refs = 0; // voice dang phat
        bool alive = false;
        bool pendingFree = false;
        f32 durationSec = 0.0f;
    };
    struct Voice {
        ma_decoder decoder;
        ma_sound sound;
        u32 gen = 1;
        u32 clip = ~0u;
        u8 bus = 0;
        u8 priority = 0;
        bool active = false;
        bool loop = false;
        bool stopping = false;
        f32 stopTimer = 0.0f; // fade out con lai
        u64 startSerial = 0;
    };

    ma_engine engine{};
    ma_sound_group groups[kBusCount]{};
    bool groupsInit[kBusCount] = {};
    bool engineInit = false;
    Vector<Clip> clips{systemAllocator(), MemTag::Audio};
    Vector<Voice> voices{systemAllocator(), MemTag::Audio};
    f32 busVolume[kBusCount] = {};
    u64 serial = 0;
    bool paused = false;

    u32 findFreeVoice() const {
        for (u32 i = 0; i < voices.size(); ++i) {
            if (!voices[i].active) return i;
        }
        return ~0u;
    }
    u32 findStealable(u8 priority) const {
        u32 best = ~0u;
        for (u32 i = 0; i < voices.size(); ++i) {
            const Voice& v = voices[i];
            if (!v.active || v.priority >= priority) continue;
            if (best == ~0u || v.priority < voices[best].priority ||
                (v.priority == voices[best].priority && v.startSerial < voices[best].startSerial)) {
                best = i;
            }
        }
        return best;
    }
    void releaseVoice(u32 i) {
        Voice& v = voices[i];
        if (!v.active) return;
        ma_sound_uninit(&v.sound);
        ma_decoder_uninit(&v.decoder);
        v.active = false;
        v.stopping = false;
        v.gen = (v.gen + 1) & 0xFFFFu ? (v.gen + 1) & 0xFFFFu : 1u;
        if (v.clip < clips.size()) {
            Clip& c = clips[v.clip];
            if (c.refs) --c.refs;
            if (c.pendingFree && c.refs == 0) {
                freeClip(v.clip);
            }
        }
        v.clip = ~0u;
    }
    void freeClip(u32 i) {
        Clip& c = clips[i];
        c.blob.clear();
        c.alive = false;
        c.pendingFree = false;
        c.gen = (c.gen + 1) & 0xFFFFu ? (c.gen + 1) & 0xFFFFu : 1u;
    }
    Voice* voiceOf(VoiceHandle h) {
        if (!h.isValid()) return nullptr;
        const u32 i = handleIndex(h.value);
        if (i >= voices.size() || !voices[i].active || voices[i].gen != handleGen(h.value)) return nullptr;
        return &voices[i];
    }
    const Voice* voiceOf(VoiceHandle h) const {
        return const_cast<Impl*>(this)->voiceOf(h);
    }
    Clip* clipOf(ClipHandle h) {
        if (!h.isValid()) return nullptr;
        const u32 i = handleIndex(h.value);
        if (i >= clips.size() || !clips[i].alive || clips[i].gen != handleGen(h.value)) return nullptr;
        return &clips[i];
    }
};

AudioSystem::~AudioSystem() {
    if (m_impl) {
        shutdown();
    }
}

bool AudioSystem::init(const AudioConfig& cfg) {
    TE_ASSERT(!m_impl);
    m_config = cfg;
    m_stats = {};
    Impl* im = systemAllocator().create<Impl>(MemTag::Audio);
    ma_engine_config ec = ma_engine_config_init();
    ec.channels = cfg.channels;
    ec.sampleRate = cfg.sampleRate ? cfg.sampleRate : (cfg.noDevice ? 48000u : 0u);
    ec.noDevice = cfg.noDevice ? MA_TRUE : MA_FALSE;
    ec.listenerCount = 1;
    if (ma_engine_init(&ec, &im->engine) != MA_SUCCESS) {
        TE_LOG_ERROR("audio", "ma_engine_init that bai (noDevice=%d)", cfg.noDevice ? 1 : 0);
        systemAllocator().destroy(im, MemTag::Audio);
        return false;
    }
    im->engineInit = true;
    for (u32 b = 0; b < kBusCount; ++b) {
        ma_sound_group* parent = b == 0 ? nullptr : &im->groups[0];
        if (ma_sound_group_init(&im->engine, 0, parent, &im->groups[b]) != MA_SUCCESS) {
            TE_LOG_ERROR("audio", "khong tao duoc bus %s", audioBusName(static_cast<AudioBus>(b)));
            m_impl = im;
            shutdown();
            return false;
        }
        im->groupsInit[b] = true;
        im->busVolume[b] = kDefaultBusVolume[b];
        ma_sound_group_set_volume(&im->groups[b], kDefaultBusVolume[b]);
    }
    im->voices.resize(cfg.voices ? cfg.voices : 1u);
    for (u32 i = 0; i < im->voices.size(); ++i) {
        im->voices[i].active = false;
        im->voices[i].gen = 1;
    }
    ma_engine_listener_set_position(&im->engine, 0, 0.0f, 0.0f, 0.0f);
    ma_engine_listener_set_direction(&im->engine, 0, 0.0f, 0.0f, -1.0f);
    ma_engine_listener_set_world_up(&im->engine, 0, 0.0f, 1.0f, 0.0f);
    m_impl = im;
    m_stats.deviceSampleRate = ma_engine_get_sample_rate(&im->engine);
    m_stats.deviceChannels = ma_engine_get_channels(&im->engine);
    const char* backend = "none";
    if (!cfg.noDevice) {
        ma_device* dev = ma_engine_get_device(&im->engine);
        if (dev) backend = ma_get_backend_name(dev->pContext->backend);
    }
    std::snprintf(m_stats.backend, sizeof(m_stats.backend), "%s", backend);
    TE_LOG_INFO("audio", "init: %s, %u Hz, %u kenh, %u voice, %u bus", backend, m_stats.deviceSampleRate,
                m_stats.deviceChannels, static_cast<u32>(im->voices.size()), kBusCount);
    return true;
}

void AudioSystem::shutdown() {
    if (!m_impl) {
        return;
    }
    Impl* im = m_impl;
    for (u32 i = 0; i < im->voices.size(); ++i) {
        im->releaseVoice(i);
    }
    for (u32 b = kBusCount; b-- > 0;) {
        if (im->groupsInit[b]) ma_sound_group_uninit(&im->groups[b]);
    }
    if (im->engineInit) ma_engine_uninit(&im->engine);
    systemAllocator().destroy(im, MemTag::Audio);
    m_impl = nullptr;
    m_bgm = {};
    TE_LOG_DEBUG("audio", "shutdown (%llu update, %u voice da phat)", static_cast<unsigned long long>(m_stats.updates),
                 m_stats.voicesStarted);
}

void AudioSystem::update(f32 dt) {
    if (!m_impl) return;
    Stopwatch sw;
    Impl* im = m_impl;
    u32 active = 0;
    for (u32 i = 0; i < im->voices.size(); ++i) {
        Impl::Voice& v = im->voices[i];
        if (!v.active) continue;
        if (v.stopping) {
            v.stopTimer -= dt;
            if (v.stopTimer <= 0.0f) {
                im->releaseVoice(i);
                continue;
            }
        } else if (!v.loop && ma_sound_at_end(&v.sound)) {
            im->releaseVoice(i);
            continue;
        }
        ++active;
    }
    if (m_bgm.isValid() && !im->voiceOf(m_bgm)) m_bgm = {};
    u32 clips = 0;
    for (u32 i = 0; i < im->clips.size(); ++i) clips += im->clips[i].alive ? 1u : 0u;
    m_stats.clips = clips;
    m_stats.voicesActive = active;
    ++m_stats.updates;
    m_stats.updateMs = static_cast<f32>(sw.elapsedMs());
}

ClipHandle AudioSystem::loadClip(Span<const u8> assetBlob, const char* debugName) {
    if (!m_impl) return {};
    const AudioClipView view = AudioClipView::parse(assetBlob);
    if (!view.valid()) {
        TE_LOG_ERROR("audio", "clip '%s': blob AudioClip sai", debugName ? debugName : "?");
        return {};
    }
    Impl* im = m_impl;
    u32 slot = ~0u;
    for (u32 i = 0; i < im->clips.size(); ++i) {
        if (!im->clips[i].alive && !im->clips[i].pendingFree && im->clips[i].refs == 0) {
            slot = i;
            break;
        }
    }
    if (slot == ~0u) {
        im->clips.pushBack(Impl::Clip{});
        slot = static_cast<u32>(im->clips.size() - 1);
    }
    Impl::Clip& c = im->clips[slot];
    c.blob.resize(assetBlob.size());
    std::memcpy(c.blob.data(), assetBlob.data(), assetBlob.size());
    c.alive = true;
    c.refs = 0;
    c.durationSec = view.durationSec();
    TE_LOG_DEBUG("audio", "clip '%s': %s %u kenh %u Hz %.1f s, %u KB", debugName ? debugName : "?",
                 view.header->codec == AudioCodec::AudioCodec_Wav ? "wav" : "ogg", static_cast<u32>(view.header->channels),
                 view.header->sampleRate, static_cast<f64>(c.durationSec), static_cast<u32>(view.header->dataSize / 1024));
    return ClipHandle{packHandle(slot, c.gen)};
}

void AudioSystem::unloadClip(ClipHandle h) {
    if (!m_impl) return;
    Impl::Clip* c = m_impl->clipOf(h);
    if (!c) return;
    if (c->refs == 0) {
        m_impl->freeClip(handleIndex(h.value));
    } else {
        c->alive = false; // khong cho play moi; giai phong khi voice cuoi dung
        c->pendingFree = true;
    }
}

bool AudioSystem::clipValid(ClipHandle h) const noexcept {
    return m_impl && m_impl->clipOf(h) != nullptr;
}

f32 AudioSystem::clipDurationSec(ClipHandle h) const noexcept {
    const Impl::Clip* c = m_impl ? m_impl->clipOf(h) : nullptr;
    return c ? c->durationSec : 0.0f;
}

VoiceHandle AudioSystem::play(ClipHandle clip, const PlayDesc& desc) {
    if (!m_impl) return {};
    Impl* im = m_impl;
    Impl::Clip* c = im->clipOf(clip);
    if (!c) {
        ++m_stats.voicesRejected;
        return {};
    }
    u32 slot = im->findFreeVoice();
    if (slot == ~0u) {
        slot = im->findStealable(desc.priority);
        if (slot == ~0u) {
            ++m_stats.voicesRejected;
            return {};
        }
        im->releaseVoice(slot);
        ++m_stats.voicesStolen;
    }
    const AudioClipView view = AudioClipView::parse(c->blob.span());
    Impl::Voice& v = im->voices[slot];
    ma_decoder_config dc = ma_decoder_config_init(ma_format_f32, 0, 0);
    dc.encodingFormat = encodingOf(static_cast<AudioCodec>(view.header->codec));
    const Span<const u8> data = view.data();
    if (ma_decoder_init_memory(data.data(), data.size(), &dc, &v.decoder) != MA_SUCCESS) {
        ++m_stats.decodeErrors;
        return {};
    }
    const u32 bus = static_cast<u32>(desc.bus) < kBusCount ? static_cast<u32>(desc.bus) : 0u;
    ma_uint32 flags = 0;
    if (!desc.spatial) flags |= MA_SOUND_FLAG_NO_SPATIALIZATION;
    if (ma_sound_init_from_data_source(&im->engine, &v.decoder, flags, &im->groups[bus], &v.sound) != MA_SUCCESS) {
        ma_decoder_uninit(&v.decoder);
        ++m_stats.decodeErrors;
        return {};
    }
    ma_sound_set_looping(&v.sound, desc.loop ? MA_TRUE : MA_FALSE);
    ma_sound_set_volume(&v.sound, desc.volume);
    ma_sound_set_pitch(&v.sound, desc.pitch > 0.01f ? desc.pitch : 1.0f);
    if (desc.spatial) {
        ma_sound_set_positioning(&v.sound, ma_positioning_absolute);
        ma_sound_set_position(&v.sound, desc.position.x, desc.position.y, desc.position.z);
        ma_sound_set_attenuation_model(&v.sound, ma_attenuation_model_linear);
        ma_sound_set_min_distance(&v.sound, desc.nearDistance);
        ma_sound_set_max_distance(&v.sound, desc.farDistance > desc.nearDistance ? desc.farDistance : desc.nearDistance + 0.01f);
        ma_sound_set_rolloff(&v.sound, 1.0f);
        ma_sound_set_min_gain(&v.sound, 0.0f);
    }
    if (desc.fadeInSec > 0.0f) {
        ma_sound_set_fade_in_milliseconds(&v.sound, 0.0f, 1.0f, static_cast<ma_uint64>(desc.fadeInSec * 1000.0f));
    }
    if (ma_sound_start(&v.sound) != MA_SUCCESS) {
        ma_sound_uninit(&v.sound);
        ma_decoder_uninit(&v.decoder);
        ++m_stats.decodeErrors;
        return {};
    }
    v.active = true;
    v.loop = desc.loop;
    v.stopping = false;
    v.bus = static_cast<u8>(bus);
    v.priority = desc.priority;
    v.clip = handleIndex(clip.value);
    v.startSerial = ++im->serial;
    ++c->refs;
    ++m_stats.voicesStarted;
    return VoiceHandle{packHandle(slot, v.gen)};
}

void AudioSystem::stop(VoiceHandle h, f32 fadeOutSec) {
    if (!m_impl) return;
    Impl::Voice* v = m_impl->voiceOf(h);
    if (!v) return;
    const u32 i = handleIndex(h.value);
    if (fadeOutSec <= 0.0f) {
        m_impl->releaseVoice(i);
        return;
    }
    if (!v->stopping) {
        ma_sound_set_fade_in_milliseconds(&v->sound, -1.0f, 0.0f, static_cast<ma_uint64>(fadeOutSec * 1000.0f));
        v->stopping = true;
        v->stopTimer = fadeOutSec;
        v->priority = 0; // dang tat: de bi lay cho
    }
}

void AudioSystem::stopAll(f32 fadeOutSec) {
    if (!m_impl) return;
    for (u32 i = 0; i < m_impl->voices.size(); ++i) {
        if (m_impl->voices[i].active) {
            stop(VoiceHandle{packHandle(i, m_impl->voices[i].gen)}, fadeOutSec);
        }
    }
    m_bgm = {};
}

bool AudioSystem::isPlaying(VoiceHandle h) const noexcept {
    const Impl::Voice* v = m_impl ? m_impl->voiceOf(h) : nullptr;
    return v != nullptr && !v->stopping;
}

void AudioSystem::setVoicePosition(VoiceHandle h, float3 p) {
    Impl::Voice* v = m_impl ? m_impl->voiceOf(h) : nullptr;
    if (v) ma_sound_set_position(&v->sound, p.x, p.y, p.z);
}

void AudioSystem::setVoiceVolume(VoiceHandle h, f32 volume) {
    Impl::Voice* v = m_impl ? m_impl->voiceOf(h) : nullptr;
    if (v) ma_sound_set_volume(&v->sound, volume);
}

void AudioSystem::playBgm(ClipHandle clip, f32 fadeSec, f32 volume) {
    if (!m_impl) return;
    if (m_bgm.isValid()) {
        stop(m_bgm, fadeSec);
        m_bgm = {};
    }
    if (!clipValid(clip)) return;
    PlayDesc d;
    d.bus = AudioBus::Bgm;
    d.loop = true;
    d.volume = volume;
    d.priority = 255;
    d.fadeInSec = fadeSec;
    m_bgm = play(clip, d);
}

void AudioSystem::setBusVolume(AudioBus bus, f32 volume) {
    if (!m_impl || static_cast<u32>(bus) >= kBusCount) return;
    const f32 v = clamp(volume, 0.0f, 4.0f);
    m_impl->busVolume[static_cast<u32>(bus)] = v;
    ma_sound_group_set_volume(&m_impl->groups[static_cast<u32>(bus)], v);
}

f32 AudioSystem::busVolume(AudioBus bus) const noexcept {
    if (!m_impl || static_cast<u32>(bus) >= kBusCount) return 0.0f;
    return m_impl->busVolume[static_cast<u32>(bus)];
}

void AudioSystem::setListener(float3 position, float3 forward, float3 up) {
    if (!m_impl) return;
    ma_engine_listener_set_position(&m_impl->engine, 0, position.x, position.y, position.z);
    ma_engine_listener_set_direction(&m_impl->engine, 0, forward.x, forward.y, forward.z);
    ma_engine_listener_set_world_up(&m_impl->engine, 0, up.x, up.y, up.z);
}

void AudioSystem::setPaused(bool paused) {
    if (!m_impl || m_impl->paused == paused) return;
    m_impl->paused = paused;
    if (m_config.noDevice) return;
    if (paused) {
        ma_engine_stop(&m_impl->engine);
    } else {
        ma_engine_start(&m_impl->engine);
    }
}

u32 AudioSystem::readPcm(f32* out, u32 frameCount) {
    if (!m_impl || !m_config.noDevice) return 0;
    ma_uint64 read = 0;
    ma_engine_read_pcm_frames(&m_impl->engine, out, frameCount, &read);
    return static_cast<u32>(read);
}

} // namespace te::audio
