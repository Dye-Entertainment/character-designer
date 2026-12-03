#pragma once
#include "platform/types.h"
#include "primitive/fvec2.h"
#include "primitive/fvec3.h"

#include "compiled/warning_off.h"
#include <array>
#include <functional>
#include <vector>
#include "compiled/warning_on.h"

enum class ColorSlot : UInt8
{
    SKIN,
    HAIR,
    TOP,
    TOP_SECONDARY,
    BOTTOM,
    SHOE,
    SOLE,
    HAT,
    HAT_SECONDARY,
    ACCESSORY,
    LENS,
    WHITE,
    DARK,
    GOLD,
    LEATHER,
    EYE,
    // Darker and lighter strands of the hair from the face scan pictures.
    HAIR_DARK,
    HAIR_LIGHT,
    COUNT
};

struct SkinWeights
{
    std::array<UInt8, 4> joints{0, 0, 0, 0};
    std::array<Float, 4> weights{1.0f, 0.0f, 0.0f, 0.0f};
};

struct SurfacePoint
{
    FVec3 position{0.0f, 0.0f, 0.0f};
    FVec2 uv{0.0f, 0.0f};
    SkinWeights skin;
};

struct MeshVertex
{
    FVec3 position{0.0f, 0.0f, 0.0f};
    FVec3 normal{0.0f, 1.0f, 0.0f};
    FVec2 uv{0.0f, 0.0f};
    SkinWeights skin;
};

struct MeshBuilder
{
    std::vector<MeshVertex> vertices;
    std::vector<UInt32> indices;
};

struct TubeRing
{
    FVec3 center{0.0f, 0.0f, 0.0f};
    FVec3 axisU{1.0f, 0.0f, 0.0f};
    FVec3 axisV{0.0f, 0.0f, 1.0f};
    SkinWeights skin;
    // Optional radius multiplier per side (index matches the side), for muscle and bone shapes.
    std::vector<Float> sideScale;
};

struct TubeDescription
{
    std::vector<TubeRing> rings;
    std::vector<ColorSlot> bandSlots;
    UInt32 sides = 6;
    Float angleOffset = 0.0f;
    Bool capStart = false;
    Bool capEnd = false;
    ColorSlot startCapSlot = ColorSlot::SKIN;
    ColorSlot endCapSlot = ColorSlot::SKIN;
    Bool doubleSided = false;
    std::function<ColorSlot(size_t band, UInt32 side, ColorSlot slot)> slotOverride;
};

struct CubeSphereDescription
{
    FVec3 center{0.0f, 0.0f, 0.0f};
    FVec3 axisX{1.0f, 0.0f, 0.0f};
    FVec3 axisY{0.0f, 1.0f, 0.0f};
    FVec3 axisZ{0.0f, 0.0f, 1.0f};
    UInt32 subdivisions = 1;
    Float roundness = 0.0f;
    ColorSlot slot = ColorSlot::SKIN;
    SkinWeights skin;
    std::function<Bool(const FVec3 &cube_point)> include;
    std::function<SkinWeights(const FVec3 &position)> skinAt;
};
