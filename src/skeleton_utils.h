#pragma once
#include "skeleton.h"

enum class BasePart : UInt8;

Skeleton CreateSkeleton(const CharacterConfig &config);
// The base mesh part a joint sits in (decides how the joint moves with the body shape).
BasePart GetJointPart(const JointId id);
const Joint &GetJoint(const Skeleton &skeleton, const JointId id);
FVec3 GetJointPosition(const Skeleton &skeleton, const JointId id);
FVec3 GetLocalTranslation(const Skeleton &skeleton, const UInt32 joint_index);
