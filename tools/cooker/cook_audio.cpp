#include "cook_audio.h"

#include <te/audio/audio.h>
#include <te/core/log.h>
#include <te/core/time.h>
#include <te/platform/platform.h>
#include <te/resource/asset_views.h>

#include <cstring>
#include <map>
#include <sstream>

namespace te::cook {

using namespace resource;

namespace {

struct StringTable {
    std::string data;
    u32 add(const std::string& s) {
        const u32 off = static_cast<u32>(data.size());
        data += s;
        data.push_back('\0');
        return off;
    }
};

std::string stemOf(const std::string& file) {
    usize slash = file.find_last_of("/\\");
    std::string s = slash == std::string::npos ? file : file.substr(slash + 1);
    const usize dot = s.find_last_of('.');
    if (dot != std::string::npos) s.erase(dot);
    for (char& c : s) {
        if (!((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '_' || c == '-')) c = '_';
    }
    return s;
}

bool codecOf(const std::string& file, AudioCodec& out) {
    const usize dot = file.find_last_of('.');
    std::string ext = dot == std::string::npos ? "" : file.substr(dot + 1);
    for (char& c : ext) c = static_cast<char>(c >= 'A' && c <= 'Z' ? c + 32 : c);
    if (ext == "ogg" || ext == "oga") {
        out = AudioCodec_Ogg;
        return true;
    }
    if (ext == "wav") {
        out = AudioCodec_Wav;
        return true;
    }
    return false;
}

} // namespace

bool loadAudioBank(const char* path, AudioSource& out) {
    Vector<u8> bytes;
    if (!platform::readFile(path, bytes)) {
        TE_LOG_ERROR("cooker", "Khong doc duoc file audio '%s'", path);
        return false;
    }
    out.file = path;
    const std::string p(path);
    const usize slash = p.find_last_of("/\\");
    out.dir = slash == std::string::npos ? std::string() : p.substr(0, slash + 1);
    std::string text(reinterpret_cast<const char*>(bytes.data()), bytes.size());
    if (text.size() >= 3 && static_cast<u8>(text[0]) == 0xEF && static_cast<u8>(text[1]) == 0xBB &&
        static_cast<u8>(text[2]) == 0xBF) {
        text.erase(0, 3);
    }
    std::istringstream in(text);
    std::string line;
    u32 lineNo = 0;
    while (std::getline(in, line)) {
        ++lineNo;
        if (!line.empty() && line.back() == '\r') line.pop_back();
        std::istringstream ls(line);
        std::string tok;
        if (!(ls >> tok) || tok[0] == '#') continue;
        if (tok == "zone") {
            ls >> out.zone;
            continue;
        }
        const bool isMusic = tok == "music", isAmbient = tok == "ambient", isSource = tok == "source";
        if (!isMusic && !isAmbient && !isSource) {
            TE_LOG_WARN("cooker", "%s:%u: bo qua '%s'", path, lineNo, tok.c_str());
            continue;
        }
        AudioSourceItem it;
        while (ls >> tok) {
            const usize eq = tok.find('=');
            if (eq == std::string::npos) {
                TE_LOG_WARN("cooker", "%s:%u: token '%s' khong co '='", path, lineNo, tok.c_str());
                continue;
            }
            const std::string key = tok.substr(0, eq), val = tok.substr(eq + 1);
            if (key == "name") {
                std::string rest;
                std::getline(ls, rest);
                it.name = val + rest;
                break;
            } else if (key == "file") it.file = val;
            else if (key == "x") it.x = static_cast<f32>(std::atof(val.c_str()));
            else if (key == "y") it.y = static_cast<f32>(std::atof(val.c_str()));
            else if (key == "z") it.z = static_cast<f32>(std::atof(val.c_str()));
            else if (key == "near") it.nearDistance = static_cast<f32>(std::atof(val.c_str()));
            else if (key == "far") it.farDistance = static_cast<f32>(std::atof(val.c_str()));
            else if (key == "volume") it.volume = static_cast<f32>(std::atof(val.c_str()));
            else if (key == "pitch") it.pitch = static_cast<f32>(std::atof(val.c_str()));
            else if (key == "loop") it.loop = val != "0";
            else if (key == "auto") it.autoPlay = val != "0";
            else if (key == "id") it.id = static_cast<u32>(std::strtoul(val.c_str(), nullptr, 10));
            else TE_LOG_WARN("cooker", "%s:%u: khoa '%s' khong biet", path, lineNo, key.c_str());
        }
        if (it.file.empty()) {
            TE_LOG_WARN("cooker", "%s:%u: thieu file=", path, lineNo);
            continue;
        }
        if (isMusic) out.music = it.file;
        else if (isAmbient) out.ambient = it.file;
        else out.sources.push_back(it);
    }
    if (out.zone.empty()) {
        TE_LOG_ERROR("cooker", "%s: thieu dong 'zone <ten>'", path);
        return false;
    }
    return true;
}

bool cookAudioBank(const AudioSource& src, PakSetWriter& pak, AudioCookStats& stats) {
    Stopwatch sw;
    std::map<std::string, AssetId> clipIds; // file -> asset
    u32 missing = 0;
    auto cookClip = [&](const std::string& file, bool stream) -> AssetId {
        if (file.empty()) return kInvalidAssetId;
        auto it = clipIds.find(file);
        if (it != clipIds.end()) return it->second;
        AudioCodec codec;
        if (!codecOf(file, codec)) {
            TE_LOG_WARN("cooker", "  audio '%s': dinh dang khong ho tro (chi ogg/wav)", file.c_str());
            ++missing;
            return clipIds[file] = kInvalidAssetId;
        }
        const std::string full = (file.size() > 1 && (file[0] == '/' || file[1] == ':')) ? file : src.dir + file;
        Vector<u8> bytes;
        if (!platform::readFile(full.c_str(), bytes)) {
            TE_LOG_WARN("cooker", "  audio '%s': khong doc duoc", full.c_str());
            ++missing;
            return clipIds[file] = kInvalidAssetId;
        }
        Vector<u8> blob;
        if (!audio::makeClipBlob(bytes.span(), codec, stream, blob)) {
            TE_LOG_WARN("cooker", "  audio '%s': giai ma that bai (file hong?)", full.c_str());
            ++missing;
            return clipIds[file] = kInvalidAssetId;
        }
        const AudioClipView view = AudioClipView::parse(blob.span());
        // clip ngan (< 10 s) khong stream du goi la nhac
        if (stream && view.durationSec() < 10.0f) {
            const_cast<AudioClipHeader*>(view.header)->header.flags &= ~static_cast<u32>(AudioClipFlag_Stream);
        }
        const std::string path = "audio/" + src.zone + "/" + stemOf(file);
        const AssetId id = makeAssetId(path.c_str());
        if (!pak.add(path.c_str(), AssetType::AudioClip, blob.span())) {
            TE_LOG_WARN("cooker", "  audio '%s': trung id/duong dan", path.c_str());
            return clipIds[file] = id; // da co trong pak (cung file dung o zone khac?) -> van tham chieu
        }
        ++stats.clips;
        stats.clipBytes += blob.size();
        TE_LOG_DEBUG("cooker", "  audio '%s': %s %u kenh %u Hz %.1f s, %u KB%s", path.c_str(),
                     codec == AudioCodec_Wav ? "wav" : "ogg", static_cast<u32>(view.header->channels), view.header->sampleRate,
                     static_cast<f64>(view.durationSec()), static_cast<u32>(blob.size() / 1024),
                     (view.header->header.flags & AudioClipFlag_Stream) ? " (stream)" : "");
        return clipIds[file] = id;
    };
    StringTable strings;
    strings.add("");
    const u32 zoneName = strings.add(src.zone);
    AudioBankHeader h;
    h.header.type = static_cast<u16>(AssetType::AudioBank);
    h.music = cookClip(src.music, true);
    h.ambient = cookClip(src.ambient, true);
    std::vector<AudioSourceEntry> entries;
    for (const AudioSourceItem& it : src.sources) {
        AudioSourceEntry e;
        e.position = float3(it.x, it.y, it.z);
        e.nearDistance = it.nearDistance;
        e.farDistance = it.farDistance > it.nearDistance ? it.farDistance : it.nearDistance + 1.0f;
        e.volume = it.volume;
        e.pitch = it.pitch;
        e.clip = cookClip(it.file, false);
        e.flags = (it.loop ? AudioSourceFlag_Loop : 0u) | (it.autoPlay ? AudioSourceFlag_Auto : 0u);
        e.nameOffset = strings.add(it.name);
        e.id = it.id;
        if (e.clip == kInvalidAssetId) continue;
        entries.push_back(e);
    }
    h.count = static_cast<u32>(entries.size());
    h.entriesOffset = alignUp(static_cast<u32>(sizeof(AudioBankHeader)), 16u);
    h.stringsOffset = h.entriesOffset + h.count * static_cast<u32>(sizeof(AudioSourceEntry));
    h.stringsSize = static_cast<u32>(strings.data.size());
    h.zoneNameOffset = zoneName;
    h.header.size = alignUp(h.stringsOffset + h.stringsSize, 16u);
    Vector<u8> blob;
    blob.resize(h.header.size, 0);
    std::memcpy(blob.data(), &h, sizeof(h));
    if (!entries.empty()) {
        std::memcpy(blob.data() + h.entriesOffset, entries.data(), entries.size() * sizeof(AudioSourceEntry));
    }
    std::memcpy(blob.data() + h.stringsOffset, strings.data.data(), strings.data.size());
    if (!AudioBankView::parse(blob.span()).valid()) {
        TE_LOG_ERROR("cooker", "bank audio '%s' tu kiem tra loi", src.zone.c_str());
        return false;
    }
    const std::string path = "audio/" + src.zone;
    if (!pak.add(path.c_str(), AssetType::AudioBank, blob.span())) {
        TE_LOG_ERROR("cooker", "bank audio '%s' trung id", path.c_str());
        return false;
    }
    ++stats.banks;
    stats.sources += h.count;
    stats.missing += missing;
    stats.ms += sw.elapsedMs();
    TE_LOG_INFO("cooker", "audio '%s': nhac %s, moi truong %s, %u nguon dat, %u clip (%.1f MB), %u thieu, %.0f ms", path.c_str(),
                h.music != kInvalidAssetId ? "co" : "khong", h.ambient != kInvalidAssetId ? "co" : "khong", h.count,
                static_cast<u32>(clipIds.size()), static_cast<f64>(stats.clipBytes) / 1e6, missing, sw.elapsedMs());
    return true;
}

} // namespace te::cook
