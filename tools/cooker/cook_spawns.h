#pragma once
// Bang spawn NPC theo zone (docs/02 §4.6 world/): doc file text "<zone>.txt" (tools/unity_extract/export_spawns.py),
// do cao do nen bang ray xuong tam giac tinh opaque cua zone (uu tien terrain splat; san/bac them cao hon nen <= 2,5 m),
// ghi asset SpawnTable "spawns/<zone>" (asset_format.h). Scene NPC ("scenes/<ten>") cook rieng (cung lan hoac lan khac).
#include "cook_material.h"
#include "cook_types.h"

#include <te/resource/manifest.h>

#include <string>
#include <vector>

namespace te::cook {

struct SpawnItem {
    std::string scene;   // ten scene prefab (khong co "scenes/")
    std::string clip;    // ten clip ("" / "none" = bind pose)
    std::string name;    // ten hien thi (UTF-8)
    f32 x = 0, y = 0, z = 0;
    bool hasY = false;   // y cho san trong file (khong do nen)
    f32 yawDeg = 0.0f;   // do quanh +Y
    f32 scale = 1.0f;
    u32 uid = 0, prefab = 0;
    bool isStatic = false;
    u32 quest[4] = {0, 0, 0, 0}; // quest=batdau,kieu,ketthuc,kieu (0 = khong dieu kien)
};

struct SpawnSource {
    std::string file;
    std::string zone;
    std::vector<SpawnItem> items;
};

struct SpawnCookStats {
    u32 tables = 0, entries = 0, grounded = 0, onFloor = 0, noGround = 0, gated = 0;
};

// File text: "zone <ten>", "npc key=value ... name=<phan con lai>" (x z yaw scale clip scene uid prefab static y quest),
// "#" chu thich.
bool loadSpawns(const char* path, SpawnSource& out);

// Cook bang spawn cua 1 zone -> pak. zoneScene/classes = scene zone da import (co the null: khong do nen, y tu file/0).
bool cookSpawnTable(const SpawnSource& src, const ImportedScene* zoneScene, const std::vector<MaterialClass>* classes,
                    resource::PakSetWriter& pak, SpawnCookStats& stats);

} // namespace te::cook
