#include "skeleton_utils.h"
#include "base_model.h"
#include "character_config.h"

#include "compiled/warning_off.h"
#include <array>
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

BasePart GetJointPart(const JointId id)
{
    switch (id)
    {
    case JointId::HEAD:
        return BasePart::HEAD;
    case JointId::LEFT_UPPER_ARM:
    case JointId::LEFT_LOWER_ARM:
    case JointId::LEFT_HAND:
        return BasePart::LEFT_ARM;
    case JointId::RIGHT_UPPER_ARM:
    case JointId::RIGHT_LOWER_ARM:
    case JointId::RIGHT_HAND:
        return BasePart::RIGHT_ARM;
    case JointId::LEFT_FOOT:
    case JointId::LEFT_TOES:
        return BasePart::LEFT_FOOT;
    case JointId::RIGHT_FOOT:
    case JointId::RIGHT_TOES:
        return BasePart::RIGHT_FOOT;
    default:
        return BasePart::TORSO;
    }
}

Skeleton CreateSkeleton(const CharacterConfig &config)
{
    Skeleton skeleton;
    skeleton.metrics.scale = config.height;
    skeleton.metrics.build = config.build;
    skeleton.metrics.headScale = config.headSize;

    // The joints are the base model's, moved along with its mesh for height, build and head size.
    const BaseModel &model = GetBaseModel();
    const FaceShape face;
    skeleton.joints.reserve(JOINT_DEFINITIONS.size());
    for (size_t i = 0; i < JOINT_DEFINITIONS.size(); ++i)
    {
        const JointId id = static_cast<JointId>(i);
        Joint joint;
        joint.name = JOINT_DEFINITIONS[i].name;
        joint.parent = JOINT_DEFINITIONS[i].parent == NO_PARENT
                           ? -1
                           : static_cast<Int32>(JOINT_DEFINITIONS[i].parent);
        joint.worldPosition = DeformBasePoint(model, GetJointPart(id), model.joints[i], config, face);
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
