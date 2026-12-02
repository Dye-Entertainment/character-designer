#pragma once
#include "platform/types.h"
#include "primitive/fvec3.h"

#include "compiled/warning_off.h"
#include <string>
#include <vector>
#include "compiled/warning_on.h"

struct CharacterConfig;

enum class JointId : UInt8
{
    HIPS,
    SPINE,
    CHEST,
    NECK,
    HEAD,
    LEFT_SHOULDER,
    LEFT_UPPER_ARM,
    LEFT_LOWER_ARM,
    LEFT_HAND,
    RIGHT_SHOULDER,
    RIGHT_UPPER_ARM,
    RIGHT_LOWER_ARM,
    RIGHT_HAND,
    LEFT_UPPER_LEG,
    LEFT_LOWER_LEG,
    LEFT_FOOT,
    LEFT_TOES,
    RIGHT_UPPER_LEG,
    RIGHT_LOWER_LEG,
    RIGHT_FOOT,
    RIGHT_TOES,
    COUNT
};

struct Joint
{
    std::string name;
    Int32 parent = -1;
    FVec3 worldPosition{0.0f, 0.0f, 0.0f};
};

// Sizes of the built body (after height, build and head size), measured on the deformed base
// mesh. Hair, hats and accessories are placed with these.
struct BodyMetrics
{
    Float scale = 1.0f;
    Float build = 1.0f;
    Float headScale = 1.0f;
    FVec3 headCenter{0.0f, 0.0f, 0.0f};
    FVec3 headHalfExtents{0.0f, 0.0f, 0.0f};
    Float neckRadius = 0.0f;
    Float chestHalfWidth = 0.0f;
    Float chestHalfDepth = 0.0f;
    Float chestCenterZ = 0.0f;
    Float waistHalfWidth = 0.0f;
    Float hipHalfWidth = 0.0f;
    Float hipHalfDepth = 0.0f;
    Float hipCenterZ = 0.0f;
    Float wristRadius = 0.0f;
    Float crotchHeight = 0.0f;
    Float waistHeight = 0.0f;
    Float shoulderTopHeight = 0.0f;
    Float neckBaseHeight = 0.0f;
};

struct Skeleton
{
    std::vector<Joint> joints;
    BodyMetrics metrics;
};
