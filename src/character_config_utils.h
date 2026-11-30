#pragma once
#include "character_config.h"

#include "compiled/warning_off.h"
#include <string>
#include "compiled/warning_on.h"

Bool ParseCharacterConfig(const std::string &json_text, CharacterConfig &config);
std::string SerializeCharacterConfig(const CharacterConfig &config);
