#pragma once
#include "platform/types.h"

// Face structure of the scanned face views. The front photo gives the landmarks in photo space
// (u runs left to right and v top to bottom, both 0..1, see ScanFacePhoto): the photo is put on
// the base character's face texture by its eye, mouth and chin landmarks and its eye spacing,
// and the head mesh is widened or narrowed by the forehead, cheek, jaw and chin widths (relative
// to these defaults). The side views (see ScanFaceProfile) give the depths: how far the brow,
// nose, lips and chin stick out and how long the head is from front to back, relative to the
// base character's own profile. The defaults are a typical face filling the capture guide and
// the base character's profile; they are used when a feature or a view is missing.
//
// The front photo is measured in its own face frame: centerU and eyeV are the point between the
// eyes, eyeTilt the angle of the line through the eyes (radians, positive when the right eye of
// the photo is lower), and the other v values are heights below that point along the face, as
// if the photo were turned so the eyes are level.
struct FaceShape
{
    Float browV = 0.34f;
    Float eyeV = 0.45f;
    Float centerU = 0.5f;
    Float eyeTilt = 0.0f;
    Float eyeHalfSpacing = 0.18f;
    Float noseV = 0.57f;
    Float noseHalfWidth = 0.065f;
    Float mouthV = 0.68f;
    Float mouthHalfWidth = 0.1f;
    Float chinV = 0.9f;
    Float foreheadWidth = 0.97f;
    Float cheekWidth = 1.0f;
    Float jawWidth = 0.9f;
    Float chinWidth = 0.68f;
    // Half the width of the face at the ears (u), from the skin outline or the ear dots.
    Float faceHalfWidth = 0.37f;
    // True when the front landmarks were placed by hand (FrontDots) instead of detected.
    Bool manualDots = false;

    // From the side views. Multipliers (1 = the base character) and forward offsets in
    // eye-to-mouth heights (0 = the base character).
    Float noseDepth = 1.0f;
    Float browForward = 0.0f;
    Float lipForward = 0.0f;
    Float chinForward = 0.0f;
    Float headLength = 1.0f;
    Int32 sideViews = 0;
};

// A point on a face photo (u to the right, v down, both 0..1).
struct DotPoint
{
    Float u = 0.0f;
    Float v = 0.0f;
};

// Landmarks of the front photo placed by hand in the face scan dialog. "Left" and "right" are
// the sides of the photo. When set, they replace the detected landmarks.
struct FrontDots
{
    Bool set = false;
    DotPoint leftEye;
    DotPoint rightEye;
    DotPoint nose;  // where the nose meets the upper lip
    DotPoint mouth; // the middle of the mouth
    DotPoint chin;
    DotPoint leftEar;
    DotPoint rightEar;
};

// Landmarks of a side view placed by hand. The eye and the mouth set the scale of the profile
// (instead of the guide lines); the nose tip and the chin say where to look for them on the
// outline.
struct SideDots
{
    Bool set = false;
    DotPoint eye;
    DotPoint nose;
    DotPoint mouth;
    DotPoint chin;
};

// A face profile: how far forward the face reaches (and where the back of the head is) at rows
// t = PROFILE_T0 + i * PROFILE_DT, where t is the height below the eyes in eye-to-mouth heights
// (0 = eyes, 1 = mouth). Positions are in eye-to-mouth heights too; only differences matter.
constexpr Float PROFILE_T0 = -1.6f;
constexpr Float PROFILE_DT = 0.02f;
constexpr Int32 PROFILE_ROWS = 181; // t up to 2.0

struct FaceProfile
{
    Float front[PROFILE_ROWS];
    Float back[PROFILE_ROWS];
    Bool hasFront[PROFILE_ROWS] = {};
    Bool hasBack[PROFILE_ROWS] = {};

    // Where the rows are on the photo: row t is at v = eyeV + t * unitV, forward position f at
    // u = 0.5 + f * unitU.
    Float eyeV = 0.45f;
    Float unitV = 0.25f;
    Float unitU = 0.25f;
    // From side dots: the rows the nose tip and the chin were marked on.
    Bool hasHints = false;
    Float noseHintT = 0.6f;
    Float chinHintT = 1.5f;
};

// Features of a profile, in eye-to-mouth heights: t is the row (below the eyes), the other
// values are forward positions.
struct ProfileFeatures
{
    Bool valid = false;
    Bool hasBack = false;
    Float browT = -0.3f;
    Float brow = 0.0f;
    Float sellion = 0.0f;  // the dip at the top of the nose
    Float noseT = 0.6f;
    Float noseTip = 0.0f;
    Float subnasaleT = 0.7f;
    Float subnasale = 0.0f; // where the nose meets the upper lip
    Float lipsT = 1.0f;
    Float lips = 0.0f;
    Float chinT = 1.5f;
    Float chin = 0.0f;
    Float length = 0.0f; // brow to the back of the head
};
