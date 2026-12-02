#pragma once
#include "platform/types.h"

// Face structure of a face photo, in photo space: u runs left to right and v top to bottom,
// both 0..1 (see ScanFacePhoto). The photo is put on the base character's face texture by its
// eye, mouth and chin landmarks and its eye spacing, and the head mesh is widened or narrowed
// by the forehead, cheek, jaw and chin widths (relative to these defaults). The defaults are a
// typical face filling the capture guide; they are used when a feature cannot be found.
struct FaceShape
{
    Float browV = 0.34f;
    Float eyeV = 0.45f;
    Float eyeHalfSpacing = 0.18f;
    Float noseV = 0.57f;
    Float noseHalfWidth = 0.065f;
    Float noseDepth = 1.0f;
    Float mouthV = 0.68f;
    Float mouthHalfWidth = 0.1f;
    Float chinV = 0.9f;
    Float foreheadWidth = 0.97f;
    Float cheekWidth = 1.0f;
    Float jawWidth = 0.9f;
    Float chinWidth = 0.68f;
    Float browDepth = 1.0f;
    Float chinDepth = 1.0f;
};
