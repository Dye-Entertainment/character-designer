#pragma once
#include "platform/types.h"

// Bald, buzz and short are painted on the base character's head. SCAN is the hair of the face
// scan pictures (hair_builder.cpp); without them it is painted like SHORT.
enum class HairStyle : UInt8
{
    BALD,
    BUZZ,
    SHORT,
    SCAN
};

enum class FacialHairStyle : UInt8
{
    NONE,
    MUSTACHE,
    GOATEE,
    BEARD
};

enum class TopStyle : UInt8
{
    NONE,
    TSHIRT,
    LONGSLEEVE,
    TANKTOP,
    HOODIE,
    JACKET
};

enum class BottomStyle : UInt8
{
    UNDERWEAR,
    PANTS,
    SHORTS,
    SKIRT
};

enum class ShoeStyle : UInt8
{
    BAREFOOT,
    SNEAKERS,
    BOOTS,
    SHOES
};

enum class HatStyle : UInt8
{
    NONE,
    CAP,
    BEANIE,
    TOPHAT,
    COWBOY,
    WIZARD,
    CROWN,
    VIKING,
    PARTY
};

struct ColorRGB
{
    UInt8 r = 255;
    UInt8 g = 255;
    UInt8 b = 255;
};

struct AccessoryFlags
{
    Bool glasses = false;
    Bool sunglasses = false;
    Bool backpack = false;
    Bool scarf = false;
    Bool cape = false;
    Bool belt = false;
    Bool watch = false;
};

struct CharacterConfig
{
    Float height = 1.0f;
    Float build = 1.0f;
    Float headSize = 1.0f;

    HairStyle hair = HairStyle::SHORT;
    FacialHairStyle facialHair = FacialHairStyle::NONE;
    TopStyle top = TopStyle::TSHIRT;
    BottomStyle bottom = BottomStyle::PANTS;
    ShoeStyle shoes = ShoeStyle::SHOES;
    HatStyle hat = HatStyle::NONE;
    AccessoryFlags accessories;

    // The defaults are the base character's own colours (its texture is shown unchanged).
    ColorRGB skinColor{156, 101, 73};
    ColorRGB hairColor{38, 28, 23};
    ColorRGB eyeColor{92, 70, 52};
    ColorRGB topColor{161, 29, 37};
    ColorRGB topSecondaryColor{180, 176, 177};
    ColorRGB bottomColor{31, 29, 31};
    ColorRGB shoeColor{87, 58, 53};
    ColorRGB hatColor{200, 50, 50};
    ColorRGB hatSecondaryColor{250, 250, 250};
    ColorRGB accessoryColor{40, 40, 45};

    Bool usePhotoFace = false;
};
