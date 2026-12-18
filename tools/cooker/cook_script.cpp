#include "cook_script.h"

#include <te/core/log.h>
#include <te/core/time.h>
#include <te/platform/platform.h>
#include <te/resource/asset_views.h>

#include <luacode.h>

#include <algorithm>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <vector>

namespace te::cook {

using namespace resource;

namespace {

u64 fnv1a(const u8* p, usize n) {
    u64 h = 14695981039346656037ull;
    for (usize i = 0; i < n; ++i) {
        h ^= p[i];
        h *= 1099511628211ull;
    }
    return h;
}

bool cookOne(const std::filesystem::path& file, PakSetWriter& pak, ScriptCookStats& stats, int opt) {
    const std::string full = file.generic_string();
    Vector<u8> src;
    if (!platform::readFile(full.c_str(), src)) {
        TE_LOG_ERROR("cooker", "  script '%s': khong doc duoc", full.c_str());
        ++stats.errors;
        return false;
    }
    lua_CompileOptions co{};
    co.optimizationLevel = opt;
    co.debugLevel = 1;
    usize bcSize = 0;
    char* bc = luau_compile(reinterpret_cast<const char*>(src.data()), src.size(), &co, &bcSize);
    if (!bc || bcSize == 0 || bc[0] == 0) {
        TE_LOG_ERROR("cooker", "  script '%s': loi bien dich: %s", full.c_str(), bc && bcSize > 1 ? bc + 1 : "?");
        std::free(bc);
        ++stats.errors;
        return false;
    }
    std::string stem = file.stem().string();
    for (char& c : stem) {
        if (!((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '_' || c == '-')) c = '_';
    }
    ScriptHeader h;
    h.header.type = static_cast<u16>(AssetType::Script);
    h.bytecodeOffset = alignUp(static_cast<u32>(sizeof(ScriptHeader)), 16u);
    h.bytecodeSize = static_cast<u32>(bcSize);
    h.sourceHash = fnv1a(src.data(), src.size());
    h.nameOffset = h.bytecodeOffset + h.bytecodeSize;
    h.nameSize = static_cast<u32>(stem.size() + 1);
    h.header.size = alignUp(h.nameOffset + h.nameSize, 16u);
    Vector<u8> blob;
    blob.resize(h.header.size, 0);
    std::memcpy(blob.data(), &h, sizeof(h));
    std::memcpy(blob.data() + h.bytecodeOffset, bc, bcSize);
    std::memcpy(blob.data() + h.nameOffset, stem.c_str(), stem.size() + 1);
    std::free(bc);
    if (!ScriptView::parse(blob.span()).valid()) {
        TE_LOG_ERROR("cooker", "  script '%s': blob tu kiem tra loi", full.c_str());
        ++stats.errors;
        return false;
    }
    const std::string path = "scripts/" + stem;
    if (!pak.add(path.c_str(), AssetType::Script, blob.span())) {
        TE_LOG_ERROR("cooker", "  script '%s': trung ten", path.c_str());
        ++stats.errors;
        return false;
    }
    ++stats.scripts;
    stats.bytecodeBytes += bcSize;
    TE_LOG_DEBUG("cooker", "  script '%s': %u byte nguon -> %u byte bytecode", path.c_str(), static_cast<u32>(src.size()),
                 static_cast<u32>(bcSize));
    return true;
}

} // namespace

bool cookScripts(const std::string& pathStr, PakSetWriter& pak, ScriptCookStats& stats, int optimizationLevel) {
    Stopwatch sw;
    std::error_code ec;
    const std::filesystem::path path(pathStr);
    bool ok = true;
    if (std::filesystem::is_directory(path, ec)) {
        std::vector<std::filesystem::path> files;
        for (const auto& e : std::filesystem::directory_iterator(path, ec)) {
            const std::string ext = e.path().extension().string();
            if (e.is_regular_file() && (ext == ".luau" || ext == ".lua")) files.push_back(e.path());
        }
        std::sort(files.begin(), files.end());
        for (const auto& f : files) ok = cookOne(f, pak, stats, optimizationLevel) && ok;
    } else {
        ok = cookOne(path, pak, stats, optimizationLevel);
    }
    stats.ms += sw.elapsedMs();
    return ok;
}

} // namespace te::cook
