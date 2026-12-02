#pragma once
#include "face_shape.h"
#include "texture_atlas.h"

// Measures the face structure in an aligned face photo (the output of the web face capture:
// eyes near v = 0.45, mouth near v = 0.7, face inside the guide ellipse). Features that cannot
// be found keep their FaceShape defaults, so a poor photo gives the default head.
FaceShape ScanFacePhoto(const FacePhoto &photo);

// Fades out everything in the photo that is not the face itself (background, hair, neck) so
// only the face is put on the head and the skin colour shows around it. Leaves the photo as it
// is when no face outline can be found.
void ClipPhotoToFace(FacePhoto &photo, const FaceShape &shape);
