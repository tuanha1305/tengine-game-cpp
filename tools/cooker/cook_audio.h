#pragma once
// Bank am thanh theo zone (docs/02 §4.10): doc file text "audio/<zone>.txt" (tools/unity_extract/export_audio.py):
//   zone <ten>
//   music file=<ogg|wav>            (BGM lap)
//   ambient file=<ogg|wav>          (am moi truong lap)
//   source id=<n> x= y= z= near= far= volume= pitch= loop=0|1 auto=0|1 file=<ogg|wav> name=<phan con lai>
// Duong dan file tuong doi voi file txt. Ghi asset AudioClip "audio/<zone>/<stem>" (byte giu nguyen, metadata probe bang
// miniaudio) + AudioBank "audio/<zone>" (asset_format.h). Doc lap voi scene (khong can import zone).
#include "cook_types.h"

#include <te/resource/manifest.h>

#include <string>
#include <vector>

namespace te::cook {

struct AudioSourceItem {
    std::string file, name;
    f32 x = 0, y = 0, z = 0;
    f32 nearDistance = 5.0f, farDistance = 10.0f, volume = 1.0f, pitch = 1.0f;
    bool loop = true, autoPlay = true;
    u32 id = 0;
};

struct AudioSource {
    std::string file; // file txt
    std::string dir;  // thu muc chua file txt (goc duong dan clip)
    std::string zone;
    std::string music, ambient; // file (rong = khong)
    std::vector<AudioSourceItem> sources;
};

struct AudioCookStats {
    u32 banks = 0, clips = 0, sources = 0, missing = 0;
    u64 clipBytes = 0;
    f64 ms = 0.0;
};

bool loadAudioBank(const char* path, AudioSource& out);
bool cookAudioBank(const AudioSource& src, resource::PakSetWriter& pak, AudioCookStats& stats);

} // namespace te::cook
