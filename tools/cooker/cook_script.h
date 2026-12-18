#pragma once
// Script Luau (docs/02 §4.12): bien dich .luau/.lua -> bytecode (luau_compile, O1, debug 1) -> asset Script "scripts/<stem>"
// (asset_format.h ScriptHeader). --script <file|thu muc> (lap lai duoc). Runtime (te/script) chi luau_load, khong compiler.
#include "cook_types.h"

#include <te/resource/manifest.h>

#include <string>

namespace te::cook {

struct ScriptCookStats {
    u32 scripts = 0, errors = 0;
    u64 bytecodeBytes = 0;
    f64 ms = 0.0;
};

// path = file .luau/.lua hoac thu muc (quet 1 cap). false = co file loi bien dich.
bool cookScripts(const std::string& path, resource::PakSetWriter& pak, ScriptCookStats& stats, int optimizationLevel = 1);

} // namespace te::cook
