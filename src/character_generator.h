#pragma once
#include "face_shape.h"
#include "mesh_builder.h"
#include "skeleton.h"

struct CharacterConfig;

struct GeneratedCharacter
{
    Skeleton skeleton;
    MeshBuilder mesh;
};

GeneratedCharacter GenerateCharacter(const CharacterConfig &config, const FaceShape &face);
