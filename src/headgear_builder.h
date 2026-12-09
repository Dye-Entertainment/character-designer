#pragma once
#include "character_config.h"
#include "mesh_builder.h"
#include "skeleton.h"
#include "surface_raycast.h"

#include "compiled/warning_off.h"
#include <vector>
#include "compiled/warning_on.h"

// What hats and glasses are fitted to: the deformed head, the hair mesh on it, and the face
// landmarks.
struct HeadgearFit
{
    std::vector<SurfaceTriangle> head;
    // The head and the hair mesh: what a hat sits on.
    std::vector<SurfaceTriangle> outside;
    FVec3 leftEye{0.0f, 0.0f, 0.0f};
    FVec3 rightEye{0.0f, 0.0f, 0.0f};
    FVec3 bridge{0.0f, 0.0f, 0.0f};
    FVec3 brow{0.0f, 0.0f, 0.0f};
    FVec3 chin{0.0f, 0.0f, 0.0f};
    FVec3 hairline{0.0f, 0.0f, 0.0f};
};

// Adds the configured hat. Its band is fitted to the head (and the hair) where the hat rests:
// rays from inside the head find the outline of the head at the band, and the crown, brim and
// dome follow that outline. config.hatSize scales the hat; it then rests where the scaled band
// meets the head, so bigger hats sit lower and smaller ones higher.
void AddHatMesh(MeshBuilder &mesh, const CharacterConfig &config, const BodyMetrics &metrics,
                const HeadgearFit &fit);

// Adds the configured glasses: lenses in front of the eyes, just clear of the face under them,
// a bridge over the nose, and temples that follow the side of the head back to the ears.
void AddGlassesMesh(MeshBuilder &mesh, const CharacterConfig &config, const BodyMetrics &metrics,
                    const HeadgearFit &fit);
