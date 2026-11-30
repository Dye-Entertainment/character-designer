#pragma once
#include "skeleton.h"

Skeleton CreateSkeleton(const CharacterConfig &config);
const Joint &GetJoint(const Skeleton &skeleton, const JointId id);
FVec3 GetJointPosition(const Skeleton &skeleton, const JointId id);
FVec3 GetLocalTranslation(const Skeleton &skeleton, const UInt32 joint_index);
