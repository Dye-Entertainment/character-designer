#pragma once
#include "platform/types.h"

#include "compiled/warning_off.h"
#include <memory>
#include <vector>
#include "compiled/warning_on.h"

struct HeadScan;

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

    // The head built from the pictures (see HeadScan): its outline, face widths and profile,
    // and the hair. Null without head pictures.
    std::shared_ptr<const HeadScan> head;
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
    Float sellionT = 0.1f;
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

// The head as the pictures show it, measured on "head pictures": the views of the face scan
// zoomed out (HEAD_VIEW_SCALE, face_scan.h) so the whole head with its hair is on them, and not
// cut to the face. Lengths are in eye-to-mouth heights (E), so the pictures and the base
// character can be compared: X to the character's left, Y up from the eyes, Z forward from the
// base character's sellion (the top of the nose).
struct HeadSilhouette
{
    Bool valid = false;
    Int32 width = 0;
    Int32 height = 0;
    // Per pixel: 1 where the head is (the part of the picture joined to the face that is not
    // background), 2 where that is hair.
    std::vector<UInt8> mask;
    // Per pixel of the hair: 0 darker, 1 as dark as, 2 lighter than most of the hair (1
    // elsewhere).
    std::vector<UInt8> shade;
    // The head without anything thinner than about a tenth of E (the spikes and strands of the
    // hair): 1 inside, 0 outside.
    std::vector<UInt8> solid;
    // Picture position of the origin (front: between the eyes; side: the eye row and the
    // column of the base character's sellion, see BuildHeadScan) and the size of E in pixels.
    // Side views look to +u (forward).
    Float originX = 0.0f;
    Float originY = 0.0f;
    Float pixelsPerUnit = 1.0f;

    // Mask value at a point of the view's plane: (X, Y) for the front, (Z, Y) for a side.
    UInt8 At(const Float across, const Float up) const
    {
        const Int32 x = static_cast<Int32>(originX + across * pixelsPerUnit);
        const Int32 y = static_cast<Int32>(originY - up * pixelsPerUnit);
        if (!valid || x < 0 || y < 0 || x >= width || y >= height)
        {
            return 0;
        }
        return mask[static_cast<size_t>(y) * width + x];
    }

    UInt8 ShadeAt(const Float across, const Float up) const
    {
        const Int32 x = static_cast<Int32>(originX + across * pixelsPerUnit);
        const Int32 y = static_cast<Int32>(originY - up * pixelsPerUnit);
        if (!valid || x < 0 || y < 0 || x >= width || y >= height)
        {
            return 1;
        }
        return shade[static_cast<size_t>(y) * width + x];
    }

    Bool IsSolid(const Float across, const Float up) const
    {
        const Int32 x = static_cast<Int32>(originX + across * pixelsPerUnit);
        const Int32 y = static_cast<Int32>(originY - up * pixelsPerUnit);
        return valid && x >= 0 && y >= 0 && x < width && y < height &&
               solid[static_cast<size_t>(y) * width + x] != 0;
    }
};

constexpr Float CRANIUM_BASE = 0.5f;
constexpr Float CRANIUM_ABOVE_HAIRLINE = 0.6f;

struct HeadScan
{
    HeadSilhouette front;
    std::vector<HeadSilhouette> sides; // the side views with a usable head outline

    // Rows t (eye-to-mouth heights below the eyes, PROFILE_T0 + i * PROFILE_DT): how much
    // wider than the base character the head is (front outline), and how far the face is in
    // front of the base character's (side outlines, E, with their face planes lined up).
    Bool hasWidths = false;
    Float widthScale[PROFILE_ROWS] = {};
    Bool hasProfile = false;
    Float profileShift[PROFILE_ROWS] = {};
    // How much further back than the base character's the back of the head reaches (side
    // outlines, less a layer of hair where the outline is hair), as a stretch of the head
    // behind the head joint.
    Bool hasBack = false;
    Float backStretch[PROFILE_ROWS] = {};

    // The skull under the hair cannot be seen: its top is taken to be CRANIUM_ABOVE_HAIRLINE
    // above the hairline in the middle of the forehead, and the base character's head above
    // CRANIUM_BASE is scaled up or down by craniumScale to reach it.
    Float craniumScale = 1.0f;

    // Hair seen on the pictures, and its median colour.
    Bool hasHair = false;
    UInt8 hairColor[3] = {38, 28, 23};
    // How far above the base character's skull the outline reaches (E), for the scan summary.
    Float hairHeight = 0.0f;
};
