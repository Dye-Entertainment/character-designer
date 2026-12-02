#pragma once
#include "platform/types.h"

#include "compiled/warning_off.h"
#include <vector>
#include "compiled/warning_on.h"

constexpr Int32 ATLAS_SIZE = 512;
constexpr Int32 FACE_REGION_SIZE = 256;
constexpr Int32 FACE_REGION_INSET = 2;
constexpr Int32 PALETTE_ORIGIN_X = 256;
constexpr Int32 PALETTE_CELL_SIZE = 32;
constexpr Int32 PALETTE_COLUMNS = 8;
// PS1 style face texture: blocks of FACE_PIXEL_SIZE atlas pixels (a 64 x 64 face) in 15 bit colour.
constexpr Int32 FACE_PIXEL_SIZE = 4;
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
    Int32 width = ATLAS_SIZE;
    Int32 height = ATLAS_SIZE;
};
