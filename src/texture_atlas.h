#pragma once
#include "platform/types.h"

#include "compiled/warning_off.h"
#include <vector>
#include "compiled/warning_on.h"

// Atlas layout: the base character's texture, scaled up to BASE_REGION_SIZE (so a photo face
// gets twice the base texture's resolution), and to its right a palette of flat colours for the
// generated hair, hats and accessories.
constexpr Int32 ATLAS_WIDTH = 1024;
constexpr Int32 ATLAS_HEIGHT = 512;
constexpr Int32 BASE_REGION_SIZE = 512;
constexpr Int32 PALETTE_ORIGIN_X = 512;
constexpr Int32 PALETTE_CELL_SIZE = 32;
constexpr Int32 PALETTE_COLUMNS = 8;
// PS1 style colour depth: 5 bits per channel, with ordered dithering.
constexpr Int32 COLOR_LEVELS = 31;

struct FacePhoto
{
    std::vector<UInt8> rgba;
    Int32 width = 0;
    Int32 height = 0;
};

struct TextureAtlas
{
    std::vector<UInt8> rgba;
    Int32 width = ATLAS_WIDTH;
    Int32 height = ATLAS_HEIGHT;
};
