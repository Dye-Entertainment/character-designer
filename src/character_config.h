#pragma once
#include "platform/types.h"

enum class HairStyle : UInt8
{
    BALD,
    BUZZ,
    SHORT,
    SPIKY,
    BOB,
    LONG,
    PONYTAIL,
    MOHAWK,
    AFRO
};

enum class FacialHairStyle : UInt8
{
    NONE,
    MUSTACHE,
    GOATEE,
    BEARD
};

enum class FaceStyle : UInt8
{
    HAPPY,
    NEUTRAL,
    GRIN,
    SURPRISED,
    SLEEPY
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
    BOOTS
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
    FaceStyle face = FaceStyle::HAPPY;
    TopStyle top = TopStyle::TSHIRT;
    BottomStyle bottom = BottomStyle::PANTS;
    ShoeStyle shoes = ShoeStyle::SNEAKERS;
    HatStyle hat = HatStyle::NONE;
    AccessoryFlags accessories;

    ColorRGB skinColor{224, 172, 135};
    ColorRGB hairColor{70, 45, 30};
    ColorRGB eyeColor{70, 110, 160};
    ColorRGB topColor{60, 120, 200};
    ColorRGB topSecondaryColor{240, 240, 240};
    ColorRGB bottomColor{50, 55, 70};
    ColorRGB shoeColor{220, 60, 60};
    ColorRGB hatColor{200, 50, 50};
    ColorRGB hatSecondaryColor{250, 250, 250};
    ColorRGB accessoryColor{40, 40, 45};

    Bool usePhotoFace = false;
};
