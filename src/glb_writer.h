#pragma once
#include "character_generator.h"

#include "compiled/warning_off.h"
#include <string>
#include <vector>
#include "compiled/warning_on.h"

std::vector<UInt8> WriteCharacterGlb(
    const GeneratedCharacter &character, const std::vector<UInt8> &png,
    const std::string &config_json
);
