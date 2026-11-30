#include "skeleton_utils.h"
#include "character_config.h"

#include "compiled/warning_off.h"
#include <array>
#include <cmath>
#include "compiled/warning_on.h"

namespace
{
struct JointDefinition
{
    const char *name;
    JointId parent;
};

constexpr JointId NO_PARENT = JointId::COUNT;

constexpr std::array<JointDefinition, static_cast<size_t>(JointId::COUNT)> JOINT_DEFINITIONS{{
    {"Hips", NO_PARENT},
    {"Spine", JointId::HIPS},
    {"Chest", JointId::SPINE},
    {"Neck", JointId::CHEST},
    {"Head", JointId::NECK},
    {"LeftShoulder", JointId::CHEST},
    {"LeftUpperArm", JointId::LEFT_SHOULDER},
    {"LeftLowerArm", JointId::LEFT_UPPER_ARM},
    {"LeftHand", JointId::LEFT_LOWER_ARM},
    {"RightShoulder", JointId::CHEST},
    {"RightUpperArm", JointId::RIGHT_SHOULDER},
    {"RightLowerArm", JointId::RIGHT_UPPER_ARM},
    {"RightHand", JointId::RIGHT_LOWER_ARM},
    {"LeftUpperLeg", JointId::HIPS},
    {"LeftLowerLeg", JointId::LEFT_UPPER_LEG},
    {"LeftFoot", JointId::LEFT_LOWER_LEG},
    {"LeftToes", JointId::LEFT_FOOT},
    {"RightUpperLeg", JointId::HIPS},
    {"RightLowerLeg", JointId::RIGHT_UPPER_LEG},
    {"RightFoot", JointId::RIGHT_LOWER_LEG},
    {"RightToes", JointId::RIGHT_FOOT},
}};
} // namespace

Skeleton CreateSkeleton(const CharacterConfig &config)
{
    Skeleton skeleton;
    BodyMetrics &metrics = skeleton.metrics;
    const Float s = config.height;
    const Float b = config.build;
    const Float hs = config.headSize;
    const Float limb_build = std::sqrt(b);

    metrics.scale = s;
    metrics.build = b;
    metrics.headScale = hs;
    metrics.chestHalfWidth = 0.165f * s * b;
    metrics.chestHalfDepth = 0.105f * s * b;
    metrics.waistHalfWidth = 0.14f * s * b;
    metrics.hipHalfWidth = 0.15f * s * b;
    metrics.upperArmRadius = 0.046f * s * limb_build;
    metrics.lowerArmRadius = 0.04f * s * limb_build;
    metrics.upperLegRadius = 0.07f * s * limb_build;
    metrics.lowerLegRadius = 0.056f * s * limb_build;
    metrics.neckRadius = 0.05f * s * limb_build;
    metrics.crotchHeight = 0.84f * s;
    metrics.waistHeight = 1.04f * s;
    metrics.shoulderTopHeight = 1.37f * s;
    metrics.neckBaseHeight = 1.40f * s;

    const Float leg_x = 0.085f * s * b;
    const Float shoulder_y = 1.33f * s;
    const Float upper_arm_x = metrics.chestHalfWidth + 0.02f * s;

    std::array<FVec3, static_cast<size_t>(JointId::COUNT)> positions{};
    auto set = [&positions](const JointId id, const FVec3 &position)
    { positions[static_cast<size_t>(id)] = position; };

    set(JointId::HIPS, FVec3(0.0f, 0.92f * s, 0.0f));
    set(JointId::SPINE, FVec3(0.0f, 1.03f * s, 0.0f));
    set(JointId::CHEST, FVec3(0.0f, 1.17f * s, 0.0f));
    set(JointId::NECK, FVec3(0.0f, 1.40f * s, 0.0f));
    set(JointId::HEAD, FVec3(0.0f, 1.47f * s, 0.0f));

    for (const Float side : {1.0f, -1.0f})
    {
        const Bool left = side > 0.0f;
        set(left ? JointId::LEFT_SHOULDER : JointId::RIGHT_SHOULDER,
            FVec3(side * 0.05f * s, shoulder_y, 0.0f));
        set(left ? JointId::LEFT_UPPER_ARM : JointId::RIGHT_UPPER_ARM,
            FVec3(side * upper_arm_x, shoulder_y, 0.0f));
        set(left ? JointId::LEFT_LOWER_ARM : JointId::RIGHT_LOWER_ARM,
            FVec3(side * (upper_arm_x + 0.27f * s), shoulder_y, 0.0f));
        set(left ? JointId::LEFT_HAND : JointId::RIGHT_HAND,
            FVec3(side * (upper_arm_x + 0.52f * s), shoulder_y, 0.0f));
        set(left ? JointId::LEFT_UPPER_LEG : JointId::RIGHT_UPPER_LEG,
            FVec3(side * leg_x, 0.88f * s, 0.0f));
        set(left ? JointId::LEFT_LOWER_LEG : JointId::RIGHT_LOWER_LEG,
            FVec3(side * leg_x, 0.48f * s, 0.0f));
        set(left ? JointId::LEFT_FOOT : JointId::RIGHT_FOOT, FVec3(side * leg_x, 0.08f * s, 0.0f));
        set(left ? JointId::LEFT_TOES : JointId::RIGHT_TOES,
            FVec3(side * leg_x, 0.025f * s, 0.11f * s));
    }

    metrics.headHalfExtents = FVec3(0.12f * s * hs, 0.135f * s * hs, 0.125f * s * hs);
    metrics.headCenter = positions[static_cast<size_t>(JointId::HEAD)] +
                         FVec3(0.0f, metrics.headHalfExtents.y * 0.85f, 0.0f);

    skeleton.joints.reserve(JOINT_DEFINITIONS.size());
    for (size_t i = 0; i < JOINT_DEFINITIONS.size(); ++i)
    {
        Joint joint;
        joint.name = JOINT_DEFINITIONS[i].name;
        joint.parent = JOINT_DEFINITIONS[i].parent == NO_PARENT
                           ? -1
                           : static_cast<Int32>(JOINT_DEFINITIONS[i].parent);
        joint.worldPosition = positions[i];
        skeleton.joints.push_back(joint);
    }
    return skeleton;
}

const Joint &GetJoint(const Skeleton &skeleton, const JointId id)
{
    return skeleton.joints[static_cast<size_t>(id)];
}

FVec3 GetJointPosition(const Skeleton &skeleton, const JointId id)
{
    return GetJoint(skeleton, id).worldPosition;
}

FVec3 GetLocalTranslation(const Skeleton &skeleton, const UInt32 joint_index)
{
    const Joint &joint = skeleton.joints[joint_index];
    if (joint.parent < 0)
    {
        return joint.worldPosition;
    }
    return joint.worldPosition - skeleton.joints[static_cast<size_t>(joint.parent)].worldPosition;
}
