#pragma once
#include "face_shape.h"
#include "texture_atlas.h"

#include "compiled/warning_off.h"
#include <memory>
#include <vector>
#include "compiled/warning_on.h"

struct BaseModel;

// A side view as the head scan uses it: its head picture and what the face scan found on the
// aligned side view.
struct HeadSideView
{
    const FacePhoto *headPicture = nullptr;
    FaceProfile profile;
    ProfileFeatures features;
};

// Builds the head from the pictures: traces the head outline (with the hair) on the head
// pictures of the front view and the side views and compares it with the base character, row by
// row: the width of the head from the front outline, the face profile from the side views, and
// the hair (where the outline is dark) for the hair mesh (hair_builder.cpp). `front` holds the
// front landmarks of the face scan (ScanFacePhoto). Returns null when no head picture gives
// anything.
std::shared_ptr<const HeadScan> BuildHeadScan(const BaseModel &model, const FaceShape &front,
                                              const FacePhoto *front_head_picture,
                                              const std::vector<HeadSideView> &sides);
