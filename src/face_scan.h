#pragma once
#include "face_shape.h"
#include "texture_atlas.h"

#include "compiled/warning_off.h"
#include <array>
#include <vector>
#include "compiled/warning_on.h"

// Measures the face structure in an aligned face photo (the output of the web face capture:
// eyes near v = 0.45, mouth near v = 0.7, face inside the guide ellipse). Features that cannot
// be found keep their FaceShape defaults, so a poor photo gives the default head. With dots
// placed by hand, the eyes, nose, mouth, chin and ears are taken from them instead, wherever
// they are on the photo.
FaceShape ScanFacePhoto(const FacePhoto &photo, const FrontDots &dots = FrontDots{});

// Fades out everything in the photo that is not the face itself (background, hair, neck) so
// only the face is put on the head and the skin colour shows around it. The middle of the face
// (brows to chin) is always kept; without a face outline the face oval is kept.
void ClipPhotoToFace(FacePhoto &photo, const FaceShape &shape);

// Side view guide of the web face capture: the face looks to the right of the photo (the capture
// mirrors left side views), with the eyes on PROFILE_EYE_V and the mouth on PROFILE_MOUTH_V.
constexpr Float PROFILE_EYE_V = 0.45f;
constexpr Float PROFILE_MOUTH_V = 0.7f;

// Traces the outline of the face (and, on a plain background, the back of the head) in an
// aligned side view. With dots, their eye and mouth set the scale instead of the guide lines.
// Returns false when no face outline can be found.
Bool ScanFaceProfile(const FacePhoto &photo, FaceProfile &profile,
                     const SideDots &dots = SideDots{});

// Head pictures: the aligned views of the web face capture zoomed out by HEAD_VIEW_SCALE around
// (0.5, the view's anchor), not cut to the face, so the whole head and its hair are on them.
constexpr Float HEAD_VIEW_SCALE = 0.5f;
constexpr Float FRONT_HEAD_ANCHOR_V = 0.52f;
constexpr Float SIDE_HEAD_ANCHOR_V = 0.5f;

// Finds the head on a head picture: the background (taken from the top of the picture, which
// has to be plain) is flood filled from the borders, and the head is what is left joined to the
// face, down to `bottom` eye-to-mouth heights below the eyes (so shoulders and anything they
// touch are left out). Pixels much darker than the skin at `skin` (points in the view's plane,
// see HeadSilhouette) are hair. origin_u/origin_v/unit_v give the eyes and the eye-to-mouth
// height on the picture (0..1). Returns false without a usable outline (busy background, head
// cut off at the top).
Bool ScanHeadPicture(const FacePhoto &picture, const Float origin_u, const Float origin_v,
                     const Float unit_v, const std::vector<std::array<Float, 2>> &skin,
                     const Float bottom, HeadSilhouette &silhouette);

// Finds the brow, the top of the nose, the nose tip, the lips and the chin on a profile.
ProfileFeatures ExtractProfileFeatures(const FaceProfile &profile);

// Sets the depths of the face shape from the side views, against the base character's own
// profile (`base`). Views without a usable outline are skipped; with none the depths stay at the
// base character's.
void ApplySideViews(FaceShape &shape, const std::vector<ProfileFeatures> &views,
                    const ProfileFeatures &base);
