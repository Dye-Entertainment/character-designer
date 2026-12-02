#pragma once
#include "platform/types.h"

// Face structure in face texture space: u runs left to right and v top to bottom over the
// face region of the atlas, both 0..1. The head mesh puts its brow, eye, nose, mouth and chin
// rows and its eye and nose columns on these landmarks, so a drawn or photographed face lines up
// with the sculpted geometry. Widths are multipliers on the base skull width at that height.
struct FaceShape
{
    Float browV = 0.34f;
    Float eyeV = 0.45f;
    Float eyeHalfSpacing = 0.21f;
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
