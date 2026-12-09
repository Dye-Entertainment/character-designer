#include "character_config_utils.h"
#include "utils/logger.h"

#include "compiled/warning_off.h"
#include <nlohmann/json.hpp>
#include <algorithm>
#include <array>
#include <cstdio>
#include <string_view>
#include "compiled/warning_on.h"

namespace
{
constexpr std::array<std::string_view, 9> HAIR_NAMES{
    "bald", "buzz", "short", "spiky", "bob", "long", "ponytail", "mohawk", "afro"
};
constexpr std::array<std::string_view, 4> FACIAL_HAIR_NAMES{"none", "mustache", "goatee", "beard"};
constexpr std::array<std::string_view, 6> TOP_NAMES{
    "none", "tshirt", "longsleeve", "tanktop", "hoodie", "jacket"
};
constexpr std::array<std::string_view, 4> BOTTOM_NAMES{"underwear", "pants", "shorts", "skirt"};
constexpr std::array<std::string_view, 4> SHOE_NAMES{"barefoot", "sneakers", "boots", "shoes"};
constexpr std::array<std::string_view, 9> HAT_NAMES{
    "none", "cap", "beanie", "tophat", "cowboy", "wizard", "crown", "viking", "party"
};
constexpr std::array<std::string_view, 6> GLASSES_NAMES{
    "none", "square", "round", "sunglasses", "aviator", "visor"
};

template <typename TEnum, size_t TCount>
void ReadEnum(
    const nlohmann::json &json, const char *key,
    const std::array<std::string_view, TCount> &names, TEnum &value
)
{
    if (!json.contains(key) || !json[key].is_string())
    {
        return;
    }
    const std::string text = json[key].get<std::string>();
    const auto it = std::find(names.begin(), names.end(), text);
    if (it == names.end())
    {
        LOGWARNING("Unknown value %s for %s", text.c_str(), key);
        return;
    }
    value = static_cast<TEnum>(std::distance(names.begin(), it));
}

template <typename TEnum, size_t TCount>
std::string_view EnumName(const std::array<std::string_view, TCount> &names, const TEnum value)
{
    return names[static_cast<size_t>(value)];
}

void ReadFloat(
    const nlohmann::json &json, const char *key, const Float minimum, const Float maximum,
    Float &value
)
{
    if (!json.contains(key) || !json[key].is_number())
    {
        return;
    }
    value = std::clamp(json[key].get<Float>(), minimum, maximum);
}

void ReadBool(const nlohmann::json &json, const char *key, Bool &value)
{
    if (json.contains(key) && json[key].is_boolean())
    {
        value = json[key].get<Bool>();
    }
}

void ReadColor(const nlohmann::json &json, const char *key, ColorRGB &color)
{
    if (!json.contains(key) || !json[key].is_string())
    {
        return;
    }
    const std::string text = json[key].get<std::string>();
    if (text.size() != 7 || text[0] != '#')
    {
        return;
    }
    unsigned int value = 0;
    if (std::sscanf(text.c_str() + 1, "%06x", &value) != 1)
    {
        return;
    }
    color.r = static_cast<UInt8>((value >> 16) & 0xFF);
    color.g = static_cast<UInt8>((value >> 8) & 0xFF);
    color.b = static_cast<UInt8>(value & 0xFF);
}

std::string ColorToHex(const ColorRGB &color)
{
    char buffer[8];
    std::snprintf(buffer, sizeof(buffer), "#%02x%02x%02x", color.r, color.g, color.b);
    return buffer;
}
} // namespace

Bool ParseCharacterConfig(const std::string &json_text, CharacterConfig &config)
{
    const nlohmann::json json = nlohmann::json::parse(json_text, nullptr, false);
    if (json.is_discarded() || !json.is_object())
    {
        LOGERROR("Character config is not valid json");
        return false;
    }

    ReadFloat(json, "height", 0.8f, 1.2f, config.height);
    ReadFloat(json, "build", 0.7f, 1.4f, config.build);
    ReadFloat(json, "headSize", 0.8f, 1.3f, config.headSize);

    ReadEnum(json, "hair", HAIR_NAMES, config.hair);
    ReadEnum(json, "facialHair", FACIAL_HAIR_NAMES, config.facialHair);
    ReadEnum(json, "top", TOP_NAMES, config.top);
    ReadEnum(json, "bottom", BOTTOM_NAMES, config.bottom);
    ReadEnum(json, "shoes", SHOE_NAMES, config.shoes);
    ReadEnum(json, "hat", HAT_NAMES, config.hat);
    ReadFloat(json, "hatSize", 0.8f, 1.4f, config.hatSize);
    ReadEnum(json, "glasses", GLASSES_NAMES, config.glasses);

    if (json.contains("accessories") && json["accessories"].is_object())
    {
        const auto &accessories = json["accessories"];
        // Designs from before glasses had their own styles kept them with the accessories.
        if (!json.contains("glasses"))
        {
            Bool glasses = false;
            Bool sunglasses = false;
            ReadBool(accessories, "glasses", glasses);
            ReadBool(accessories, "sunglasses", sunglasses);
            config.glasses = sunglasses ? GlassesStyle::SUNGLASSES
                             : glasses  ? GlassesStyle::SQUARE
                                        : config.glasses;
        }
        ReadBool(accessories, "backpack", config.accessories.backpack);
        ReadBool(accessories, "scarf", config.accessories.scarf);
        ReadBool(accessories, "cape", config.accessories.cape);
        ReadBool(accessories, "belt", config.accessories.belt);
        ReadBool(accessories, "watch", config.accessories.watch);
    }

    ReadColor(json, "skinColor", config.skinColor);
    ReadColor(json, "hairColor", config.hairColor);
    ReadColor(json, "eyeColor", config.eyeColor);
    ReadColor(json, "topColor", config.topColor);
    ReadColor(json, "topSecondaryColor", config.topSecondaryColor);
    ReadColor(json, "bottomColor", config.bottomColor);
    ReadColor(json, "shoeColor", config.shoeColor);
    ReadColor(json, "hatColor", config.hatColor);
    ReadColor(json, "hatSecondaryColor", config.hatSecondaryColor);
    ReadColor(json, "accessoryColor", config.accessoryColor);
    ReadColor(json, "glassesColor", config.glassesColor);
    ReadColor(json, "lensColor", config.lensColor);

    ReadBool(json, "usePhotoFace", config.usePhotoFace);
    return true;
}

std::string SerializeCharacterConfig(const CharacterConfig &config)
{
    nlohmann::json json;
    json["height"] = config.height;
    json["build"] = config.build;
    json["headSize"] = config.headSize;
    json["hair"] = EnumName(HAIR_NAMES, config.hair);
    json["facialHair"] = EnumName(FACIAL_HAIR_NAMES, config.facialHair);
    json["top"] = EnumName(TOP_NAMES, config.top);
    json["bottom"] = EnumName(BOTTOM_NAMES, config.bottom);
    json["shoes"] = EnumName(SHOE_NAMES, config.shoes);
    json["hat"] = EnumName(HAT_NAMES, config.hat);
    json["hatSize"] = config.hatSize;
    json["glasses"] = EnumName(GLASSES_NAMES, config.glasses);
    json["accessories"] = {
        {"backpack", config.accessories.backpack}, {"scarf", config.accessories.scarf},
        {"cape", config.accessories.cape},         {"belt", config.accessories.belt},
        {"watch", config.accessories.watch}
    };
    json["skinColor"] = ColorToHex(config.skinColor);
    json["hairColor"] = ColorToHex(config.hairColor);
    json["eyeColor"] = ColorToHex(config.eyeColor);
    json["topColor"] = ColorToHex(config.topColor);
    json["topSecondaryColor"] = ColorToHex(config.topSecondaryColor);
    json["bottomColor"] = ColorToHex(config.bottomColor);
    json["shoeColor"] = ColorToHex(config.shoeColor);
    json["hatColor"] = ColorToHex(config.hatColor);
    json["hatSecondaryColor"] = ColorToHex(config.hatSecondaryColor);
    json["accessoryColor"] = ColorToHex(config.accessoryColor);
    json["glassesColor"] = ColorToHex(config.glassesColor);
    json["lensColor"] = ColorToHex(config.lensColor);
    json["usePhotoFace"] = config.usePhotoFace;
    return json.dump();
}
