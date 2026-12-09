#pragma once
#include "platform/types.h"

#include "compiled/warning_off.h"
#include <vector>
#include "compiled/warning_on.h"

// Atlas layout: the base character's texture, scaled up to BASE_REGION_SIZE (so a photo face
// gets twice the base texture's resolution), and to its right a palette for the generated hair,
// hats, glasses and accessories. Each palette cell is the slot's colour with the grain of the
// matching part of the base texture (hair, cloth, leather, skin) at the same texel size, so the
// generated parts look like the rest of the model.
constexpr Int32 ATLAS_WIDTH = 1024;
constexpr Int32 ATLAS_HEIGHT = 512;
constexpr Int32 BASE_REGION_SIZE = 512;
constexpr Int32 PALETTE_ORIGIN_X = 512;
constexpr Int32 PALETTE_CELL_SIZE = 64;
// Atlas pixels per palette texel, the same as the scaled up base texture.
constexpr Int32 PALETTE_TEXEL_SIZE = 2;
constexpr Int32 PALETTE_COLUMNS = 8;
// The strands of the generated hair: a larger tile under the palette, with strands running
// down it (v), in the shades of the base character's painted hair. Hair meshes map their
// crown-to-tips direction to v.
constexpr Int32 HAIR_TILE_X = 512;
constexpr Int32 HAIR_TILE_Y = 256;
constexpr Int32 HAIR_TILE_SIZE = 256;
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
