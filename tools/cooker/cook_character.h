#pragma once
#include <te/resource/manifest.h>
namespace te::cook {
bool cookCharacter(const char* filename, resource::PakSetWriter& pak);
}
