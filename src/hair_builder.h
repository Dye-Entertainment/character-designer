#pragma once
#include "character_config.h"
#include "face_shape.h"
#include "mesh_builder.h"

#include "compiled/warning_off.h"
#include <array>
#include <functional>
#include <vector>
#include "compiled/warning_on.h"

using SurfaceTriangle = std::array<FVec3, 3>;

// What the hair is built on: the head fitted to the face scan (FitHeadPoint, still in the base
// character's size) and the frame of the head pictures in it.
struct HairFit
{
    std::vector<SurfaceTriangle> head;
    const HeadScan *scan = nullptr;
    // The frame of HeadScan: eye height, eye-to-mouth height and the z of the sellion.
    Float eyeY = 0.0f;
    Float unit = 0.06f;
    Float sellionZ = 0.0f;
    // A point inside the skull, above the eyes, the rays of the hair start from.
    FVec3 origin{0.0f, 0.0f, 0.0f};
    // To the character's size (ScaleHeadPoint), and the skin weights of a point.
    std::function<FVec3(const FVec3 &)> toCharacter;
    std::function<SkinWeights(const FVec3 &)> skinAt;
};

// Hair from the pictures (hair style SCAN): a shell over the skull out to the head outline of
// the head pictures (the visual hull of the front and side outlines, so spikes and volume are
// the ones on the pictures), wherever the pictures show hair, ending on the skull at the
// hairline. Nothing for the other styles (bald, buzz and short are painted on the texture) or
// without hair on the pictures. Returns how much the hair adds to the head size (1 = nothing),
// for the hats.
Float AddHairMesh(MeshBuilder &mesh, const CharacterConfig &config, const HairFit &fit);
