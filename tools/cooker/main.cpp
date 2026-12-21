// te_cooker: asset pipeline offline (docs/02 §4.14, docs/06 §7).
// Phase 1 lat 1: glTF -> texture (RGBA8 + mip, dedupe) / mesh (meshoptimizer, quantize, LOD) / material (phan loai
// theo ten) / scene -> pak zstd. Chua: ASTC/ETC2, atlas/merge material, cell split, incremental cache.
#include "cook_audio.h"
#include "cook_cache.h"
#include "cook_script.h"
#include "cook_ui.h"
#include "cook_vfx.h"
#include "cook_character.h"
#include "cook_overrides.h"
#include "cook_scene.h"
#include "import_gltf.h"
#include "import_lacmap.h"

#include <te/platform/platform.h>

#include <thread>
#include <te/resource/manifest.h>

#include <algorithm>
#include <cctype>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <string>
#include <vector>

using namespace te;
using namespace te::cook;

namespace {

void usage() {
    std::puts("te_cooker - TEngine asset cooker\n"
              "Usage: te_cooker --input <file.glb|dir> [--output <dir>] [--name <pak>] [--platform android|ios|desktop]\n"
              "                 [--tier low|mid|high|all] [--source-class production|licensed|reference] [--release]\n"
              "                 [--max-texture N] [--no-lod] [--zstd N] [--verbose] [--threads N]\n"
              "                 [--cache <dir>] [--no-cache]  (cache cook tang dan: texture da nen + mesh da toi uu; mac dinh <output>/.cook_cache)\n"
              "                 [--texture-format auto|rgba8|astc4x4|astc6x6|astc8x8] [--astc-quality fastest|fast|medium|thorough]\n"
              "                 [--overrides <file>] [--texture-dir <dir>]  (gan texture/material theo ten node)\n"
              "                 [--no-atlas] [--atlas-size N] [--merge N] [--merge-cell N]  (gop material/mesh tinh)\n"
              "                 [--cell N] [--hlod-dist N] [--hlod-ratio R] [--hlod-tex N] [--no-hlod]  (chia o 64 m + proxy HLOD)\n"
              "                 [--hlod-levels N] [--no-pvs] [--pvs-rays N]  (HLOD nhieu muc: o nhom 128/256 m; PVS theo cell)\n"
              "                 [--single-pak]  (gop het vao 1 pak thay vi 1 pak/zone + pak chung)\n"
              "                 [--anim-fps N]  (tan so lay mau clip animation, mac dinh 30)\n"
              "                 [--character <file.xml>] (character prefab + motions + equipment, repeatable)\n"
              "                 [--spawns <file>]  (bang spawn NPC theo zone, lap lai duoc; tools/unity_extract/export_spawns.py)\n"
              "                 [--audio <file>]  (bank am thanh zone: nhac/moi truong/nguon dat, lap lai duoc; export_audio.py)\n"
              "                 [--script <file|dir>]  (bien dich Luau -> asset scripts/<ten>, lap lai duoc)\n"
              "                 [--ui <file.xml|dir>]  (UI XML -> asset ui/<ten> + texture ui/<anh> RGBA8, lap lai duoc)\n"
              "                 [--font <file.ttf>]    (asset fonts/<ten>; dau tien them fonts/default, lap lai duoc)\n"
              "                 [--vfx <file.xml|dir>] (hieu ung particle XML -> asset vfx/<ten> + texture vfx/<anh> + mesh vfx/mesh/<glb>, lap lai duoc)\n"
              "                 [--no-collision] [--no-navmesh] [--nav-cell M] [--nav-agent R,H,CLIMB,SLOPE]  (collision BVH + navmesh Recast/Detour)\n"
              "                 [--no-bake] [--sun X,Y,Z] [--bake-texel M] [--bake-max N] [--probe-spacing M] [--bake-rays N]  (light/<zone>: bong mat troi tinh + probe SH)\n"
              "                 [--lacmap <maps/<zone>.json>]  (zone tu bo du lieu lacduong-threejs: lightmap Unity + env + backdrop; lap lai duoc)\n"
              "--input lap lai duoc. Moi file .glb/.gltf -> 1 scene (zone) -> <output>/<zone>.pak; asset >= 2 zone dung\n"
              "-> <output>/<name>_shared.pak; kem <output>/<name>.manifest (mac dinh name = ten file/thu muc dau).");
}

bool parse(int argc, char** argv, Options& o, std::string& pakName, std::vector<std::string>& inputs) {
    for (int i = 1; i < argc; ++i) {
        const char* a = argv[i];
        auto next = [&](std::string& dst) {
            if (i + 1 >= argc) {
                return false;
            }
            dst = argv[++i];
            return true;
        };
        std::string v;
        if (!std::strcmp(a, "--input")) {
            if (!next(o.input)) return false;
            inputs.push_back(o.input);
        } else if (!std::strcmp(a, "--lacmap")) {
            std::string lm;
            if (!next(lm)) return false;
            if (!isLacMapInput(lm.c_str())) {
                TE_LOG_ERROR("cooker", "--lacmap '%s' khong phai <zone>.json co <zone>.bin canh ben", lm.c_str());
                return false;
            }
            o.input = lm;
            inputs.push_back(lm);
        } else if (!std::strcmp(a, "--single-pak")) {
            o.singlePak = true;
        } else if (!std::strcmp(a, "--output")) {
            if (!next(o.output)) return false;
        } else if (!std::strcmp(a, "--name")) {
            if (!next(pakName)) return false;
        } else if (!std::strcmp(a, "--platform")) {
            if (!next(o.platform)) return false;
        } else if (!std::strcmp(a, "--tier")) {
            if (!next(o.tier)) return false;
        } else if (!std::strcmp(a, "--source-class")) {
            if (!next(v)) return false;
            if (v == "production") o.sourceClass = resource::SourceClass::Production;
            else if (v == "licensed") o.sourceClass = resource::SourceClass::Licensed;
            else if (v == "reference") o.sourceClass = resource::SourceClass::Reference;
            else return false;
        } else if (!std::strcmp(a, "--release")) {
            o.release = true;
        } else if (!std::strcmp(a, "--max-texture")) {
            if (!next(v)) return false;
            o.maxTexture = static_cast<u32>(std::strtoul(v.c_str(), nullptr, 10));
        } else if (!std::strcmp(a, "--no-lod")) {
            o.lods = false;
        } else if (!std::strcmp(a, "--zstd")) {
            if (!next(v)) return false;
            o.zstdLevel = std::atoi(v.c_str());
        } else if (!std::strcmp(a, "--verbose")) {
            o.verbose = true;
        } else if (!std::strcmp(a, "--texture-format")) {
            if (!next(o.textureFormat)) return false;
        } else if (!std::strcmp(a, "--astc-quality")) {
            if (!next(o.astcQuality)) return false;
        } else if (!std::strcmp(a, "--cache")) {
            if (!next(o.cache)) return false;
        } else if (!std::strcmp(a, "--no-cache")) {
            o.useCache = false;
        } else if (!std::strcmp(a, "--threads")) {
            if (!next(v)) return false;
            o.threads = static_cast<u32>(std::strtoul(v.c_str(), nullptr, 10));
        } else if (!std::strcmp(a, "--no-atlas")) {
            o.atlas = false;
        } else if (!std::strcmp(a, "--atlas-size")) {
            if (!next(v)) return false;
            o.atlasSize = static_cast<u32>(std::strtoul(v.c_str(), nullptr, 10));
        } else if (!std::strcmp(a, "--merge")) {
            if (!next(v)) return false;
            o.mergeMaxInstances = static_cast<u32>(std::strtoul(v.c_str(), nullptr, 10));
        } else if (!std::strcmp(a, "--merge-cell")) {
            if (!next(v)) return false;
            o.mergeCell = static_cast<f32>(std::atof(v.c_str()));
        } else if (!std::strcmp(a, "--cell")) {
            if (!next(v)) return false;
            o.cellSize = static_cast<f32>(std::atof(v.c_str()));
        } else if (!std::strcmp(a, "--hlod-dist")) {
            if (!next(v)) return false;
            o.hlodDistance = static_cast<f32>(std::atof(v.c_str()));
        } else if (!std::strcmp(a, "--hlod-ratio")) {
            if (!next(v)) return false;
            o.hlodRatio = static_cast<f32>(std::atof(v.c_str()));
        } else if (!std::strcmp(a, "--hlod-tex")) {
            if (!next(v)) return false;
            o.hlodTexture = static_cast<u32>(std::strtoul(v.c_str(), nullptr, 10));
        } else if (!std::strcmp(a, "--no-hlod")) {
            o.hlod = false;
        } else if (!std::strcmp(a, "--hlod-levels")) {
            if (!next(v)) return false;
            o.hlodLevels = static_cast<u32>(std::strtoul(v.c_str(), nullptr, 10));
        } else if (!std::strcmp(a, "--no-pvs")) {
            o.pvs = false;
        } else if (!std::strcmp(a, "--pvs-rays")) {
            if (!next(v)) return false;
            o.pvsRays = static_cast<u32>(std::strtoul(v.c_str(), nullptr, 10));
        } else if (!std::strcmp(a, "--anim-fps")) {
            if (!next(v)) return false;
            o.animFps = static_cast<f32>(std::atof(v.c_str()));
        } else if (!std::strcmp(a, "--overrides")) {
            if (!next(o.overrides)) return false;
        } else if (!std::strcmp(a, "--character")) {
            if (!next(v)) return false;
            o.characters.push_back(v);
        } else if (!std::strcmp(a, "--spawns")) {
            if (!next(v)) return false;
            o.spawns.push_back(v);
        } else if (!std::strcmp(a, "--audio")) {
            if (!next(v)) return false;
            o.audio.push_back(v);
        } else if (!std::strcmp(a, "--script")) {
            if (!next(v)) return false;
            o.scripts.push_back(v);
        } else if (!std::strcmp(a, "--ui")) {
            if (!next(v)) return false;
            o.ui.push_back(v);
        } else if (!std::strcmp(a, "--font")) {
            if (!next(v)) return false;
            o.fonts.push_back(v);
        } else if (!std::strcmp(a, "--vfx")) {
            if (!next(v)) return false;
            o.vfx.push_back(v);
        } else if (!std::strcmp(a, "--no-collision")) {
            o.collision = false;
        } else if (!std::strcmp(a, "--no-navmesh")) {
            o.navmesh = false;
        } else if (!std::strcmp(a, "--no-bake")) {
            o.bake = false;
        } else if (!std::strcmp(a, "--sun")) {
            if (!next(v)) return false;
            if (std::sscanf(v.c_str(), "%f,%f,%f", &o.sunDir.x, &o.sunDir.y, &o.sunDir.z) != 3) {
                std::fprintf(stderr, "--sun can X,Y,Z\n");
                return false;
            }
        } else if (!std::strcmp(a, "--bake-texel")) {
            if (!next(v)) return false;
            o.bakeTexel = static_cast<f32>(std::atof(v.c_str()));
        } else if (!std::strcmp(a, "--bake-max")) {
            if (!next(v)) return false;
            o.bakeMaxSize = static_cast<u32>(std::strtoul(v.c_str(), nullptr, 10));
        } else if (!std::strcmp(a, "--probe-spacing")) {
            if (!next(v)) return false;
            o.probeSpacing = static_cast<f32>(std::atof(v.c_str()));
        } else if (!std::strcmp(a, "--bake-rays")) {
            if (!next(v)) return false;
            o.bakeRays = static_cast<u32>(std::strtoul(v.c_str(), nullptr, 10));
        } else if (!std::strcmp(a, "--nav-cell")) {
            if (!next(v)) return false;
            o.navCell = static_cast<f32>(std::atof(v.c_str()));
        } else if (!std::strcmp(a, "--nav-agent")) {
            if (!next(v)) return false;
            if (std::sscanf(v.c_str(), "%f,%f,%f,%f", &o.navAgentRadius, &o.navAgentHeight, &o.navAgentClimb,
                            &o.navAgentSlope) < 2) {
                std::fprintf(stderr, "--nav-agent can R,H[,CLIMB[,SLOPE]]\n");
                return false;
            }
        } else if (!std::strcmp(a, "--texture-dir")) {
            if (!next(o.textureDir)) return false;
        } else if (!std::strcmp(a, "--help") || !std::strcmp(a, "-h")) {
            return false;
        } else {
            std::fprintf(stderr, "Tham so khong biet: %s\n", a);
            return false;
        }
    }
    if (o.tier == "low" && o.maxTexture > 512) {
        o.maxTexture = 512;
    }
    return !o.input.empty();
}

bool isGltf(const std::filesystem::path& p) {
    std::string e = p.extension().string();
    for (char& c : e) {
        c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    }
    return e == ".glb" || e == ".gltf";
}

} // namespace

int main(int argc, char** argv) {
    setLogLevel(LogLevel::Info);
    Options opt;
    std::string pakName;
    std::vector<std::string> inputs;
    if (!parse(argc, argv, opt, pakName, inputs)) {
        usage();
        return 2;
    }
    // Ranh gioi phap ly (docs/06 §0): asset Reference khong bao gio vao build Release.
    if (opt.release && opt.sourceClass == resource::SourceClass::Reference) {
        TE_LOG_ERROR("cooker", "Tu choi: --source-class reference khong duoc cook voi --release");
        return 3;
    }
    namespace fs = std::filesystem;
    std::error_code ec;
    std::vector<fs::path> files;
    for (const std::string& input : inputs) {
        const fs::path in = fs::path(input);
        if (fs::is_directory(in, ec)) {
            std::vector<fs::path> dirFiles;
            for (const fs::directory_entry& e : fs::directory_iterator(in, ec)) {
                if (e.is_regular_file() && isGltf(e.path())) {
                    dirFiles.push_back(e.path());
                }
            }
            std::sort(dirFiles.begin(), dirFiles.end());
            files.insert(files.end(), dirFiles.begin(), dirFiles.end());
            if (pakName.empty()) {
                pakName = in.filename().string();
            }
        } else if (fs::is_regular_file(in, ec)) {
            files.push_back(in);
            if (pakName.empty()) {
                pakName = in.stem().string();
            }
        } else {
            TE_LOG_ERROR("cooker", "Khong mo duoc input '%s'", input.c_str());
            return 1;
        }
    }
    if (files.empty()) {
        TE_LOG_ERROR("cooker", "Khong co file .glb/.gltf trong input");
        return 1;
    }
    fs::create_directories(opt.output, ec);
    TE_LOG_INFO("cooker", "%zu file, output=%s/ (%s) platform=%s tier=%s maxTex=%u lod=%d sourceClass=%d zstd=%d",
                files.size(), opt.output.c_str(), opt.singlePak ? (pakName + ".pak").c_str() : "1 pak/zone + manifest",
                opt.platform.c_str(), opt.tier.c_str(), opt.maxTexture, opt.lods ? 1 : 0,
                static_cast<int>(opt.sourceClass), opt.zstdLevel);

    // Texture: auto theo platform. Desktop dev van chay duoc pak ASTC nho TE_ASTC_DECODE (giai nen phan mem).
    std::string texFmt = opt.textureFormat;
    if (texFmt == "auto") {
        texFmt = (opt.platform == "android" || opt.platform == "ios") ? "astc6x6" : "rgba8";
    }
    TexEncoding texEnc;
    if (!parseTexEncoding(texFmt, texEnc)) {
        TE_LOG_ERROR("cooker", "--texture-format khong hop le: %s", texFmt.c_str());
        return 1;
    }
    f32 astcQuality = 60.0f; // ASTCENC_PRE_MEDIUM
    if (opt.astcQuality == "fastest") astcQuality = 0.0f;
    else if (opt.astcQuality == "fast") astcQuality = 10.0f;
    else if (opt.astcQuality == "medium") astcQuality = 60.0f;
    else if (opt.astcQuality == "thorough") astcQuality = 98.0f;
    else {
        TE_LOG_ERROR("cooker", "--astc-quality khong hop le: %s", opt.astcQuality.c_str());
        return 1;
    }
    const u32 threads = opt.threads ? opt.threads : (std::thread::hardware_concurrency() ? std::thread::hardware_concurrency() : 4u);
    TE_LOG_INFO("cooker", "texture: %s, astc quality %s, %u thread", texFmt.c_str(), opt.astcQuality.c_str(), threads);
    TextureEncoder texEncoder(texEnc, astcQuality, threads);
    CookCache cache;
    if (opt.useCache) {
        cache.open(opt.cache.empty() ? opt.output + "/.cook_cache" : opt.cache);
        if (cache.enabled()) {
            texEncoder.setCache(&cache);
            TE_LOG_INFO("cooker", "cache: %s", cache.dir().c_str());
        }
    }

    Stopwatch total;
    resource::PakSetWriter pak;
    pak.setSourceClass(opt.sourceClass);
    pak.setCompression(resource::PakCompression::Zstd, opt.zstdLevel);
    pak.setThreads(threads);
    SceneCooker cooker(opt, texEncoder);
    cooker.setCache(cache.enabled() ? &cache : nullptr);
    std::vector<SpawnSource> spawns;
    for (const std::string& sp : opt.spawns) {
        SpawnSource src;
        if (!loadSpawns(sp.c_str(), src)) {
            return 1;
        }
        TE_LOG_INFO("cooker", "spawn '%s': zone %s, %zu NPC", sp.c_str(), src.zone.c_str(), src.items.size());
        spawns.push_back(std::move(src));
    }
    cooker.setSpawns(&spawns);
    CookReport rep;
    for (const fs::path& f : files) {
        const std::string fstr = f.string();
        Stopwatch sw;
        ImportedScene scene;
        if (isLacMapInput(fstr.c_str())) {
            LacMapStats ls;
            if (!importLacMap(fstr.c_str(), scene, ls)) {
                return 1;
            }
            TE_LOG_INFO("cooker", "lacmap '%s': %u draw, %u instance, %u material (%u lightmap, %u cut, %u wind, %u glow, %u specular, "
                        "%u bake dem, %u nuoc sau), %u anh (%u thieu), %u lop nen troi, apron %u, bed %d, skybox %d, env %d, bo qua troi %u",
                        fstr.c_str(), ls.draws, ls.instances, ls.materials, ls.lightmapped, ls.cut, ls.wind, ls.glow, ls.specular,
                        ls.nightBake, ls.waterDepth, ls.images, ls.missingImages, ls.backdropLayers, ls.apron, ls.bed ? 1 : 0,
                        ls.skybox ? 1 : 0, ls.environment ? 1 : 0, ls.skySkipped);
            if (ls.waterCube) TE_LOG_INFO("cooker", "lacmap: %u nuoc co cubemap phan xa (ENV_CUBE)", ls.waterCube);
        } else if (!importGltf(fstr.c_str(), scene)) {
            return 1;
        }
        TE_LOG_INFO("cooker", "import '%s': %zu node, %zu mesh, %zu material, %zu image, %u skinned prim, %zu skin, %zu "
                    "animation (%.0f ms)",
                    fstr.c_str(), scene.nodes.size(), scene.meshes.size(), scene.materials.size(),
                    scene.images.size(), scene.skinnedPrimitives, scene.skins.size(), scene.animations.size(),
                    sw.elapsedMs());
        if (!opt.overrides.empty()) {
            std::vector<NodeOverride> ov;
            if (!loadOverrides(opt.overrides.c_str(), ov)) {
                return 1;
            }
            std::string texDir = opt.textureDir;
            if (texDir.empty()) {
                texDir = (f.parent_path().parent_path() / "textures" / f.stem()).string();
            }
            applyOverrides(ov, texDir, scene);
        }
        if (!cooker.cook(scene, pak, rep)) {
            return 1;
        }
    }
    // bang spawn ma zone khong nam trong lan cook nay: ghi khong do nen (y tu file / 0)
    for (const SpawnSource& sp : spawns) {
        if (cooker.spawnCooked(sp.zone)) continue;
        TE_LOG_WARN("cooker", "spawn '%s': zone '%s' khong co trong --input -> khong do nen", sp.file.c_str(), sp.zone.c_str());
        if (!cookSpawnTable(sp, nullptr, nullptr, pak, cooker.spawnStats())) {
            return 1;
        }
    }
    // bank am thanh theo zone (doc lap voi scene)
    AudioCookStats audioStats;
    for (const std::string& af : opt.audio) {
        AudioSource as;
        if (!loadAudioBank(af.c_str(), as) || !cookAudioBank(as, pak, audioStats)) {
            return 1;
        }
    }
    if (audioStats.banks) {
        TE_LOG_INFO("cooker", "audio: %u bank, %u clip (%.1f MB), %u nguon dat, %u thieu (%.0f ms)", audioStats.banks,
                    audioStats.clips, static_cast<f64>(audioStats.clipBytes) / 1e6, audioStats.sources, audioStats.missing,
                    audioStats.ms);
    }
    // script Luau -> bytecode (doc lap voi scene; asset khong thuoc zone -> pak chung)
    ScriptCookStats scriptStats;
    for (const std::string& sp : opt.scripts) {
        if (!cookScripts(sp, pak, scriptStats)) {
            return 1;
        }
    }
    if (scriptStats.scripts || scriptStats.errors) {
        TE_LOG_INFO("cooker", "script: %u module, %.1f KB bytecode, %u loi (%.0f ms)", scriptStats.scripts,
                    static_cast<f64>(scriptStats.bytecodeBytes) / 1e3, scriptStats.errors, scriptStats.ms);
    }
    // UI: font TTF + XML -> .uib (+ texture UI RGBA8); asset khong thuoc zone -> pak chung
    UiCookStats uiStats;
    for (usize i = 0; i < opt.fonts.size(); ++i) {
        if (!cookFont(opt.fonts[i], pak, i == 0, uiStats)) {
            return 1;
        }
    }
    if (!opt.ui.empty()) {
        TextureEncoder uiEncoder(TexEncoding::Rgba8, 0.0f, 1);
        uiEncoder.setCache(cache.enabled() ? &cache : nullptr);
        for (const std::string& up : opt.ui) {
            if (!cookUi(up, pak, uiEncoder, uiStats)) {
                return 1;
            }
        }
    }
    if (uiStats.screens || uiStats.fonts || uiStats.errors) {
        TE_LOG_INFO("cooker", "ui: %u man hinh, %u node, %u binding, %u template, %u texture, %u font, %u thieu, %u loi (%.1f KB, %.0f ms)",
                    uiStats.screens, uiStats.nodes, uiStats.bindings, uiStats.templates, uiStats.textures, uiStats.fonts,
                    uiStats.missing, uiStats.errors, static_cast<f64>(uiStats.bytes) / 1e3, uiStats.ms);
    }
    // VFX: XML hieu ung -> VfxEffect (+ texture RGBA8 co mip, mesh tu glb); asset khong thuoc zone -> pak chung
    for (const auto& path : opt.characters) {
        if (!cookCharacter(path.c_str(), pak)) {
            TE_LOG_ERROR("cooker", "invalid character '%s'", path.c_str());
            return 1;
        }
    }
    VfxCookStats vfxStats;
    if (!opt.vfx.empty()) {
        TextureEncoder vfxEncoder(TexEncoding::Rgba8, 0.0f, 1);
        vfxEncoder.setCache(cache.enabled() ? &cache : nullptr);
        for (const std::string& vp : opt.vfx) {
            if (!cookVfx(vp, pak, vfxEncoder, vfxStats)) {
                return 1;
            }
        }
    }
    if (vfxStats.effects || vfxStats.errors) {
        TE_LOG_INFO("cooker", "vfx: %u hieu ung, %u emitter, %u texture, %u mesh, %u thieu, %u loi (%.1f KB, %.0f ms)", vfxStats.effects,
                    vfxStats.emitters, vfxStats.textures, vfxStats.meshes, vfxStats.missing, vfxStats.errors,
                    static_cast<f64>(vfxStats.bytes) / 1e3, vfxStats.ms);
    }
    Stopwatch swPak;
    resource::PakSetWriter::Output out;
    pak.setForceSingle(opt.singlePak); // 1 pak <name>.pak chua het (manifest van ghi)
    if (!pak.writeFiles(opt.output.c_str(), pakName.c_str(), &out)) {
        return 1;
    }
    rep.rawBytes = pak.rawBytes();
    rep.pakBytes = 0;
    for (usize i = 0; i < out.paks.size(); ++i) {
        rep.pakBytes += out.paks[i].bytes.size();
        TE_LOG_INFO("cooker", "pak '%s/%s': %u asset, %.1f MB%s", opt.output.c_str(), out.paks[i].name,
                    out.paks[i].assets, static_cast<double>(out.paks[i].bytes.size()) / 1e6,
                    out.paks[i].shared ? " (dung chung)" : "");
    }
    TE_LOG_INFO("cooker", "manifest '%s/%s.manifest': %u pak, %u asset (%u dung chung), %u zone; raw %.1f MB -> %.1f MB "
                "(zstd %d, %.0f ms)",
                opt.output.c_str(), pakName.c_str(), static_cast<u32>(out.paks.size()), pak.count(), out.sharedAssets,
                out.zones, static_cast<double>(rep.rawBytes) / 1e6, static_cast<double>(rep.pakBytes) / 1e6,
                opt.zstdLevel, swPak.elapsedMs());
    TE_LOG_INFO("cooker", "texture: %u decode, %u unique, %u downscale, %u non-pow2, %u alpha, %u loi nen, %.1f MB %s+mip, %u tu cache",
                rep.tex.decoded, rep.tex.unique, rep.tex.downscaled, rep.tex.nonPow2, rep.tex.withAlpha,
                rep.tex.encodeFailed, static_cast<double>(rep.tex.pixelBytes) / 1e6, texEncodingName(texEnc), texEncoder.cacheHits());
    if (cache.enabled()) {
        const CookCache::Stats cs = cache.stats();
        TE_LOG_INFO("cooker", "cache: %u hit (%.1f MB), %u miss, %u ghi, %u loi; mesh %u primitive tu cache, cook mesh %.0f ms",
                    cs.hits, static_cast<double>(cs.hitBytes) / 1e6, cs.misses, cs.writes, cs.errors, rep.mesh.cacheHits,
                    rep.mesh.meshMs);
    }
    TE_LOG_INFO("cooker", "mesh: %u primitive, %u unique, %u co LOD, %u sinh normal, %llu tri / %llu dinh (LOD0), "
                "vb %.1f MB ib %.1f MB",
                rep.mesh.primitives, rep.mesh.unique, rep.mesh.withLods, rep.mesh.generatedNormals,
                static_cast<unsigned long long>(rep.mesh.trianglesLod0),
                static_cast<unsigned long long>(rep.mesh.verticesLod0),
                static_cast<double>(rep.mesh.vertexBytes) / 1e6, static_cast<double>(rep.mesh.indexBytes) / 1e6);
    TE_LOG_INFO("cooker", "material: %u (opaque %u, alpha_test %u, alpha_blend %u, additive %u, unlit %u, water %u); atlas %u trang "
                "(%u material); merge %u nhom (%u instance); scene: %u node, %u renderable",
                rep.materials, rep.materialsByTemplate[0], rep.materialsByTemplate[1], rep.materialsByTemplate[2],
                rep.materialsByTemplate[3], rep.materialsByTemplate[4], rep.materialsByTemplate[5], rep.mesh.atlasPages, rep.mesh.atlasMaterialsIn,
                rep.mesh.mergedGroups, rep.mesh.mergedInstances, rep.nodes, rep.renderables);
    TE_LOG_INFO("cooker", "cell: %u o (%u node global); HLOD %u proxy (%u trang atlas) tu %u instance, %llu -> %llu tri; "
                "%u muc: %u o nhom, %u proxy nhom, %llu tri; PVS %u/%u cap thay nhau (%.0f ms)",
                rep.mesh.cells, rep.mesh.globalNodes, rep.mesh.hlodMeshes, rep.mesh.hlodAtlasPages, rep.mesh.hlodInstances,
                static_cast<unsigned long long>(rep.mesh.hlodTrianglesIn),
                static_cast<unsigned long long>(rep.mesh.hlodTrianglesOut), rep.mesh.hlodLevels, rep.mesh.groupCells,
                rep.mesh.groupMeshes, static_cast<unsigned long long>(rep.mesh.groupTrianglesOut), rep.mesh.pvsVisiblePairs,
                rep.mesh.pvsPairs, rep.mesh.pvsMs);
    if (cooker.spawnStats().tables) {
        const SpawnCookStats& ss = cooker.spawnStats();
        TE_LOG_INFO("cooker", "spawn: %u bang, %u NPC (%u theo nhiem vu); do nen %u (%u tren san), %u khong do", ss.tables,
                    ss.entries, ss.gated, ss.grounded, ss.onFloor, ss.noGround);
    }
    if (cooker.physicsStats().zones) {
        const PhysicsCookStats& ps = cooker.physicsStats();
        TE_LOG_INFO("cooker", "physics: %u zone; collision %u shape, %u instance (%u bo vi nho), %u tam giac, %.1f MB (%.0f ms); "
                    "navmesh %u poly, %u dinh, %.1f KB (%.0f ms)",
                    ps.zones, ps.shapes, ps.instances, ps.instancesSkipped, ps.triangles,
                    static_cast<f64>(ps.collisionBytes) / 1e6, ps.collisionMs, ps.navPolys, ps.navVertices,
                    static_cast<f64>(ps.navBytes) / 1e3, ps.navMs);
    }
    if (cooker.lightStats().zones) {
        const LightBakeStats& ls = cooker.lightStats();
        TE_LOG_INFO("cooker", "light: %u zone; bong %ux%u (%.0f ms), %u probe (%u co dat, %u tia), %u tam giac, %.1f MB (%.0f ms)",
                    ls.zones, ls.shadowWidth, ls.shadowHeight, ls.shadowMs, ls.probes, ls.probesValid, opt.bakeRays,
                    ls.triangles, static_cast<f64>(ls.bytes) / 1e6, ls.probeMs);
    }
    if (rep.mesh.skeletons || rep.mesh.animations) {
        TE_LOG_INFO("cooker", "skin: %u skeleton (toi da %u joint), %u renderable skinned; %u clip, %u track, %u frame "
                    "(%.0f fps), %.1f KB",
                    rep.mesh.skeletons, rep.mesh.jointsMax, rep.mesh.skinnedRenderables, rep.mesh.animations,
                    rep.mesh.animTracks, rep.mesh.animFrames, static_cast<double>(opt.animFps),
                    static_cast<double>(rep.mesh.animBytes) / 1e3);
    }
    TE_LOG_INFO("cooker", "xong: %.1f s", total.elapsedMs() / 1000.0);
    return 0;
}
