#pragma once
#include "character_config.h"
#include "mesh_builder.h"
#include "skeleton.h"
#include "surface_raycast.h"

#include "compiled/warning_off.h"
#include <array>
#include <functional>
#include <vector>
#include "compiled/warning_on.h"

// What the hair is fitted to: the deformed base mesh (triangles of the head, and of the body for
// hair that hangs over the neck and back) and the face landmarks on it.
struct HairFit
{
    std::vector<SurfaceTriangle> head;
    // Texture coordinates of the head triangles, and whether a texture coordinate is in the
    // base character's own (painted) hair, which the hair has to cover.
    std::vector<std::array<FVec2, 3>> headUV;
    std::function<Bool(const FVec2 &uv)> isHair;
    std::vector<SurfaceTriangle> body;
    FVec3 brow{0.0f, 0.0f, 0.0f};
    FVec3 eyes{0.0f, 0.0f, 0.0f}; // between the eyes
    FVec3 mouth{0.0f, 0.0f, 0.0f};
    FVec3 chin{0.0f, 0.0f, 0.0f};
    FVec3 hairline{0.0f, 0.0f, 0.0f}; // the base character's hairline above the forehead
    // Whether a hat covers the top of the head (tufts and crests are left out).
    Bool underHat = false;
};

// Adds the hair mesh of the configured style, shaped on the character's own head: a layer of
// hair that follows the skull (rays from inside the head find its surface), with a hairline
// around the face and ears, and for the longer styles hair that hangs down over the neck,
// shoulders and back. Bald, buzz and short hair are painted on the texture and add nothing.
void AddHairMesh(MeshBuilder &mesh, const CharacterConfig &config, const BodyMetrics &metrics,
                  const HairFit &fit);
