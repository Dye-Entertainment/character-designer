#pragma once
#include "mesh_builder.h"
#include "skeleton.h"

SkinWeights RigidSkin(const JointId joint);
SkinWeights BlendSkin(const JointId from, const JointId to, const Float to_weight);

FVec2 GetSlotUV(const ColorSlot slot);
// Atlas coordinates of a base texture coordinate (0..1, v down).
FVec2 GetBaseUV(const FVec2 &uv);

void AddTriangleFacing(
    MeshBuilder &builder, SurfacePoint a, SurfacePoint b, SurfacePoint c, const FVec3 &facing
);
void AddTriangleOutward(
    MeshBuilder &builder, const SurfacePoint &a, const SurfacePoint &b, const SurfacePoint &c,
    const FVec3 &interior_point
);

void AddTube(MeshBuilder &builder, const TubeDescription &description);
void AddCubeSphere(MeshBuilder &builder, const CubeSphereDescription &description);
void AddBox(
    MeshBuilder &builder, const FVec3 &center, const FVec3 &half_extents, const ColorSlot slot,
    const SkinWeights &skin
);
void AddOrientedBox(
    MeshBuilder &builder, const FVec3 &center, const FVec3 &axis_x, const FVec3 &axis_y,
    const FVec3 &axis_z, const ColorSlot slot, const SkinWeights &skin
);

TubeRing MakeRingY(const FVec3 &center, const Float radius_x, const Float radius_z, const SkinWeights &skin);
TubeRing MakeRingX(const FVec3 &center, const Float radius_y, const Float radius_z, const SkinWeights &skin);
TubeRing MakeRingZ(const FVec3 &center, const Float radius_x, const Float radius_y, const SkinWeights &skin);

// Gives each triangle that uses a palette colour (all three corners at a slot's centre) texture
// coordinates across the slot's cell, projected on the triangle at the base texture's texel
// density, so it shows the cell's grain instead of one texel.
void SpreadPaletteUVs(MeshBuilder &builder);

UInt32 GetTriangleCount(const MeshBuilder &builder);
std::vector<Float> GetInterleavedRenderVertices(const MeshBuilder &builder);
