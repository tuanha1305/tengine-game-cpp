// AudioSystem headless (noDevice): clip WAV tu sinh -> play -> readPcm co tin hieu; bus volume, stop, voice pool uu tien,
// nguon 3D suy giam theo khoang cach, BGM crossfade; bank audio tu ground.pak (fixture ctest te_cooker_ground_spawns).
#include <te/audio/audio.h>
#include <te/platform/platform.h>
#include <te/resource/asset_views.h>
#include <te/resource/resource.h>

#include <doctest/doctest.h>

#include <cmath>
#include <cstdio>
#include <cstring>

using namespace te;
using namespace te::audio;

namespace {

// WAV PCM16 mono: sine freqHz, seconds giay, rate Hz
void makeWav(Vector<u8>& out, u32 rate, f32 seconds, f32 freqHz) {
    const u32 frames = static_cast<u32>(static_cast<f32>(rate) * seconds);
    const u32 dataBytes = frames * 2;
    out.resize(44 + dataBytes);
    u8* p = out.data();
    auto put32 = [&](usize off, u32 v) { std::memcpy(p + off, &v, 4); };
    auto put16 = [&](usize off, u16 v) { std::memcpy(p + off, &v, 2); };
    std::memcpy(p, "RIFF", 4);
    put32(4, 36 + dataBytes);
    std::memcpy(p + 8, "WAVEfmt ", 8);
    put32(16, 16);
    put16(20, 1);
    put16(22, 1);
    put32(24, rate);
    put32(28, rate * 2);
    put16(32, 2);
    put16(34, 16);
    std::memcpy(p + 36, "data", 4);
    put32(40, dataBytes);
    for (u32 i = 0; i < frames; ++i) {
        const f32 s = std::sin(2.0f * kPi * freqHz * static_cast<f32>(i) / static_cast<f32>(rate));
        put16(44 + static_cast<usize>(i) * 2, static_cast<u16>(static_cast<i16>(s * 16000.0f)));
    }
}

f32 rmsOf(AudioSystem& sys, u32 frames, u32 channels) {
    Vector<f32> buf;
    buf.resize(static_cast<usize>(frames) * channels, 0.0f);
    const u32 got = sys.readPcm(buf.data(), frames);
    f64 acc = 0.0;
    for (usize i = 0; i < static_cast<usize>(got) * channels; ++i) acc += static_cast<f64>(buf[i]) * static_cast<f64>(buf[i]);
    return got ? static_cast<f32>(std::sqrt(acc / static_cast<f64>(static_cast<usize>(got) * channels))) : 0.0f;
}

} // namespace

TEST_CASE("audio: clip blob + probe") {
    Vector<u8> wav;
    makeWav(wav, 22050, 0.5f, 440.0f);
    resource::AudioClipHeader h;
    REQUIRE(probeClip(wav.span(), resource::AudioCodec_Wav, h));
    CHECK(h.channels == 1);
    CHECK(h.sampleRate == 22050);
    CHECK(h.frames == 11025);
    Vector<u8> blob;
    REQUIRE(makeClipBlob(wav.span(), resource::AudioCodec_Wav, false, blob));
    const resource::AudioClipView v = resource::AudioClipView::parse(blob.span());
    REQUIRE(v.valid());
    CHECK(v.durationSec() == doctest::Approx(0.5f));
    CHECK(v.data().size() == wav.size());
    // file hong
    Vector<u8> junk;
    junk.resize(64, 7);
    CHECK_FALSE(probeClip(junk.span(), resource::AudioCodec_Wav, h));
    CHECK_FALSE(probeClip(junk.span(), resource::AudioCodec_Ogg, h));
}

TEST_CASE("audio: headless play/stop/bus/pool/3D/bgm") {
    AudioSystem sys;
    AudioConfig cfg;
    cfg.noDevice = true;
    cfg.sampleRate = 22050;
    cfg.channels = 2;
    cfg.voices = 4;
    REQUIRE(sys.init(cfg));
    CHECK(sys.stats().deviceSampleRate == 22050);
    Vector<u8> wav, blob;
    makeWav(wav, 22050, 2.0f, 440.0f);
    REQUIRE(makeClipBlob(wav.span(), resource::AudioCodec_Wav, false, blob));
    const ClipHandle clip = sys.loadClip(blob.span(), "sine");
    REQUIRE(clip.isValid());
    CHECK(sys.clipDurationSec(clip) == doctest::Approx(2.0f));

    SUBCASE("im lang khi khong phat, co tin hieu khi phat, dung lai -> im") {
        CHECK(rmsOf(sys, 2048, 2) == doctest::Approx(0.0f));
        PlayDesc d;
        d.bus = AudioBus::Sfx;
        const VoiceHandle v = sys.play(clip, d);
        REQUIRE(v.isValid());
        CHECK(sys.isPlaying(v));
        const f32 r = rmsOf(sys, 4096, 2);
        CHECK(r > 0.1f); // sine 16000/32768 ~ 0.49 bien do -> rms ~ 0.35
        sys.update(0.016f);
        CHECK(sys.stats().voicesActive == 1);
        sys.stop(v);
        CHECK_FALSE(sys.isPlaying(v));
        rmsOf(sys, 2048, 2); // phan con lai trong bo dem mixer
        CHECK(rmsOf(sys, 2048, 2) < 0.005f);
    }
    SUBCASE("bus volume 0 -> im; master 0 -> im") {
        PlayDesc d;
        d.bus = AudioBus::Ui;
        const VoiceHandle v = sys.play(clip, d);
        REQUIRE(v.isValid());
        const f32 full = rmsOf(sys, 4096, 2);
        CHECK(full > 0.1f);
        sys.setBusVolume(AudioBus::Ui, 0.0f);
        CHECK(sys.busVolume(AudioBus::Ui) == doctest::Approx(0.0f));
        rmsOf(sys, 4096, 2); // qua doan smoothing
        CHECK(rmsOf(sys, 4096, 2) < 0.01f);
        sys.setBusVolume(AudioBus::Ui, 1.0f);
        sys.setBusVolume(AudioBus::Master, 0.0f);
        rmsOf(sys, 4096, 2);
        CHECK(rmsOf(sys, 4096, 2) < 0.01f);
        sys.stop(v);
    }
    SUBCASE("voice pool: day -> lay cho uu tien thap, tu choi uu tien cao hon") {
        PlayDesc low;
        low.priority = 10;
        PlayDesc high;
        high.priority = 200;
        VoiceHandle a = sys.play(clip, low), b = sys.play(clip, low), c = sys.play(clip, high), e = sys.play(clip, high);
        REQUIRE(a.isValid());
        REQUIRE(b.isValid());
        REQUIRE(c.isValid());
        REQUIRE(e.isValid());
        // pool 4 day: uu tien 10 khong lay duoc cho (khong ai thap hon 10)
        CHECK_FALSE(sys.play(clip, low).isValid());
        CHECK(sys.stats().voicesRejected == 1);
        // uu tien 50 lay cho a (thap nhat, cu nhat)
        PlayDesc mid;
        mid.priority = 50;
        const VoiceHandle f = sys.play(clip, mid);
        CHECK(f.isValid());
        CHECK(sys.stats().voicesStolen == 1);
        CHECK_FALSE(sys.isPlaying(a));
        CHECK(sys.isPlaying(b));
        sys.stopAll();
        sys.update(0.016f);
        CHECK(sys.stats().voicesActive == 0);
    }
    SUBCASE("nguon 3D: gan to, xa im") {
        PlayDesc d;
        d.spatial = true;
        d.nearDistance = 2.0f;
        d.farDistance = 10.0f;
        d.position = float3(0.0f, 0.0f, -1.0f);
        sys.setListener(float3(0.0f), float3(0.0f, 0.0f, -1.0f), float3::unitY());
        const VoiceHandle v = sys.play(clip, d);
        REQUIRE(v.isValid());
        rmsOf(sys, 2048, 2);
        const f32 nearRms = rmsOf(sys, 4096, 2);
        CHECK(nearRms > 0.05f);
        sys.setVoicePosition(v, float3(0.0f, 0.0f, -50.0f));
        rmsOf(sys, 4096, 2);
        const f32 farRms = rmsOf(sys, 4096, 2);
        CHECK(farRms < nearRms * 0.1f);
        sys.stop(v);
    }
    SUBCASE("bgm crossfade: bai moi thay bai cu, bai cu fade roi giai phong") {
        sys.playBgm(clip, 0.1f);
        const VoiceHandle b1 = sys.bgmVoice();
        REQUIRE(b1.isValid());
        sys.playBgm(clip, 0.1f);
        const VoiceHandle b2 = sys.bgmVoice();
        REQUIRE(b2.isValid());
        CHECK_FALSE(b1 == b2);
        CHECK_FALSE(sys.isPlaying(b1)); // dang fade out
        sys.update(0.05f);
        CHECK(sys.stats().voicesActive == 2);
        sys.update(0.1f);
        CHECK(sys.stats().voicesActive == 1);
        CHECK(sys.isPlaying(b2));
        sys.playBgm(ClipHandle{}, 0.0f); // tat
        CHECK_FALSE(sys.bgmVoice().isValid());
    }
    SUBCASE("unload clip dang phat: giai phong sau khi voice dung") {
        const VoiceHandle v = sys.play(clip, PlayDesc{});
        REQUIRE(v.isValid());
        sys.unloadClip(clip);
        CHECK_FALSE(sys.clipValid(clip));
        CHECK(sys.isPlaying(v));
        CHECK_FALSE(sys.play(clip, PlayDesc{}).isValid());
        sys.stop(v);
        sys.update(0.016f);
        CHECK(sys.stats().clips == 0);
    }
    sys.shutdown();
    CHECK_FALSE(sys.isInitialized());
}

TEST_CASE("audio: bank tu ground.pak (fixture cooker)") {
    char path[512];
    std::snprintf(path, sizeof(path), "%s/cooked_test/ground_spawns/ground.pak", TE_TEST_BINARY_DIR);
    if (!platform::fileExists(path)) {
        MESSAGE("bo qua: chua co ", path, " (chay ctest te_cooker_ground_spawns truoc)");
        return;
    }
    resource::ResourceSystem res;
    resource::ResourceConfig rc;
    REQUIRE(res.init(rc));
    REQUIRE(res.mountPak(path) >= 0);
    Vector<u8> bank;
    REQUIRE(res.loadBlob(resource::makeAssetId("audio/ground"), bank, resource::AssetType::AudioBank));
    const resource::AudioBankView bv = resource::AudioBankView::parse(bank.span());
    REQUIRE(bv.valid());
    CHECK(std::strcmp(bv.zoneName(), "ground") == 0);
    CHECK(bv.header->music == resource::makeAssetId("audio/ground/beep"));
    CHECK(bv.header->ambient == bv.header->music);
    REQUIRE(bv.entries().size() == 2);
    CHECK(bv.entries()[0].position.x == doctest::Approx(10.0f));
    CHECK(bv.entries()[0].farDistance == doctest::Approx(8.0f));
    CHECK((bv.entries()[0].flags & resource::AudioSourceFlag_Loop) != 0);
    CHECK((bv.entries()[1].flags & resource::AudioSourceFlag_Loop) == 0);
    CHECK(std::strcmp(bv.string(bv.entries()[1].nameOffset), "Bip mot lan") == 0);
    Vector<u8> clip;
    REQUIRE(res.loadBlob(bv.header->music, clip, resource::AssetType::AudioClip));
    const resource::AudioClipView cv = resource::AudioClipView::parse(clip.span());
    REQUIRE(cv.valid());
    CHECK(cv.header->sampleRate == 8000);
    CHECK(cv.header->frames == 2000);
    CHECK((cv.header->header.flags & resource::AudioClipFlag_Stream) == 0); // < 10 s: khong stream du la nhac
    AudioSystem sys;
    AudioConfig cfg;
    cfg.noDevice = true;
    cfg.sampleRate = 8000;
    REQUIRE(sys.init(cfg));
    const ClipHandle h = sys.loadClip(clip.span(), "beep");
    REQUIRE(h.isValid());
    sys.playBgm(h, 0.0f);
    Vector<f32> buf;
    buf.resize(4096, 0.0f);
    CHECK(sys.readPcm(buf.data(), 2048) == 2048);
    f32 peak = 0.0f;
    for (usize i = 0; i < buf.size(); ++i) peak = te::abs(buf[i]) > peak ? te::abs(buf[i]) : peak;
    CHECK(peak > 0.1f);
    sys.shutdown();
    res.shutdown();
}
