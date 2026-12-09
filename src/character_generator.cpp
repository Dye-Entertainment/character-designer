#include "character_generator.h"
#include "base_model.h"
#include "character_config.h"
#include "hair_builder.h"
#include "headgear_builder.h"
#include "mesh_builder_utils.h"
#include "skeleton_utils.h"
#include "math/evogine_math.h"

#include "compiled/warning_off.h"
#include <algorithm>
#include <array>
#include <cmath>
#include "compiled/warning_on.h"

namespace
{
constexpr Float PI = 3.14159265358979f;

struct DeformedPart
{
    BasePart part = BasePart::TORSO;
    std::vector<FVec3> positions;
};

struct BuildContext
{
    const CharacterConfig &config;
    const Skeleton &skeleton;
    BodyMetrics &metrics;
    MeshBuilder &mesh;
    const FaceShape &face;
    const BaseModel &model;
    std::vector<DeformedPart> parts;
    HeadgearFit headgear;
};

FVec3 JointPosition(const BuildContext &context, const JointId id)
{
    return GetJointPosition(context.skeleton, id);
}

FVec3 Deform(const BuildContext &context, const BasePart part, const FVec3 &position)
{
    return DeformBasePoint(context.model, part, position, context.config, context.face);
}

// The base mesh, deformed to the character's shape and skinned to the skeleton. It keeps the
// artist's faceting: one flat shaded triangle per base triangle.
void AddBaseBody(BuildContext &context)
{
    for (const BaseMeshPart &part : context.model.parts)
    {
        DeformedPart deformed;
        deformed.part = part.part;
        deformed.positions.reserve(part.vertices.size());
        std::vector<SurfacePoint> points;
        points.reserve(part.vertices.size());
        for (const BaseVertex &vertex : part.vertices)
        {
            SurfacePoint point;
            point.position = Deform(context, part.part, vertex.position);
            point.uv = GetBaseUV(vertex.uv);
            point.skin = GetBaseSkinWeights(context.model, part.part, vertex.position);
            deformed.positions.push_back(point.position);
            points.push_back(point);
        }
        for (size_t i = 0; i + 2 < part.triangles.size(); i += 3)
        {
            const SurfacePoint &a = points[part.triangles[i]];
            const SurfacePoint &b = points[part.triangles[i + 1]];
            const SurfacePoint &c = points[part.triangles[i + 2]];
            const FVec3 facing = math::GetCrossProduct(b.position - a.position, c.position - a.position);
            AddTriangleFacing(context.mesh, a, b, c, facing);
        }
        context.parts.push_back(std::move(deformed));
    }
}

struct Slice
{
    Float halfWidth = 0.0f;
    Float minZ = 0.0f;
    Float maxZ = 0.0f;
    Bool found = false;
};

Slice MeasureSlice(const BuildContext &context, const BasePart part, const Float y0, const Float y1,
                   const Float max_x = 1e9f)
{
    Slice slice;
    slice.minZ = 1e9f;
    slice.maxZ = -1e9f;
    for (const DeformedPart &deformed : context.parts)
    {
        if (deformed.part != part)
        {
            continue;
        }
        for (const FVec3 &p : deformed.positions)
        {
            if (p.y < y0 || p.y > y1 || std::fabs(p.x) > max_x)
            {
                continue;
            }
            slice.found = true;
            slice.halfWidth = std::max(slice.halfWidth, std::fabs(p.x));
            slice.minZ = std::min(slice.minZ, p.z);
            slice.maxZ = std::max(slice.maxZ, p.z);
        }
    }
    if (!slice.found)
    {
        slice.minZ = slice.maxZ = 0.0f;
    }
    return slice;
}

// Measures the deformed body for the hair, hats and accessories.
void MeasureBody(BuildContext &context)
{
    BodyMetrics &m = context.metrics;
    const Float s = m.scale;
    const FVec3 hips = JointPosition(context, JointId::HIPS);
    const FVec3 spine = JointPosition(context, JointId::SPINE);
    const FVec3 chest = JointPosition(context, JointId::CHEST);
    const FVec3 neck = JointPosition(context, JointId::NECK);
    const Float band = 0.025f * s;

    const Slice chest_slice = MeasureSlice(context, BasePart::TORSO, chest.y + 0.03f * s, chest.y + 0.03f * s + 2.0f * band);
    m.chestHalfWidth = chest_slice.halfWidth;
    m.chestHalfDepth = (chest_slice.maxZ - chest_slice.minZ) * 0.5f;
    m.chestCenterZ = (chest_slice.maxZ + chest_slice.minZ) * 0.5f;
    m.waistHalfWidth = MeasureSlice(context, BasePart::TORSO, spine.y - band, spine.y + band).halfWidth;
    const Slice hip_slice = MeasureSlice(context, BasePart::TORSO, hips.y - 2.0f * band, hips.y);
    m.hipHalfWidth = hip_slice.halfWidth;
    m.hipHalfDepth = (hip_slice.maxZ - hip_slice.minZ) * 0.5f;
    m.hipCenterZ = (hip_slice.maxZ + hip_slice.minZ) * 0.5f;
    m.crotchHeight = hips.y - 0.08f * s;
    m.waistHeight = spine.y - 0.015f * s;
    m.neckBaseHeight = neck.y;

    m.shoulderTopHeight = chest.y;
    for (const DeformedPart &deformed : context.parts)
    {
        if (deformed.part != BasePart::TORSO)
        {
            continue;
        }
        for (const FVec3 &p : deformed.positions)
        {
            const Float x = std::fabs(p.x);
            if (x > m.chestHalfWidth * 0.55f && x < m.chestHalfWidth * 0.95f)
            {
                m.shoulderTopHeight = std::max(m.shoulderTopHeight, p.y);
            }
        }
    }

    const BaseFaceLandmarks &lm = context.model.face;
    const FVec3 chin = Deform(context, BasePart::HEAD, lm.chin);
    Float top = chin.y;
    for (const DeformedPart &deformed : context.parts)
    {
        if (deformed.part == BasePart::HEAD)
        {
            for (const FVec3 &p : deformed.positions)
            {
                top = std::max(top, p.y);
            }
        }
    }
    const Slice skull = MeasureSlice(context, BasePart::HEAD, chin.y, top);
    m.headCenter = FVec3(0.0f, (chin.y + top) * 0.5f, (skull.minZ + skull.maxZ) * 0.5f);
    m.headHalfExtents = FVec3(skull.halfWidth, (top - chin.y) * 0.5f, (skull.maxZ - skull.minZ) * 0.5f);
    m.neckRadius = std::max(MeasureSlice(context, BasePart::HEAD, neck.y - band, neck.y + band).halfWidth,
                            0.04f * s);

    const FVec3 wrist = JointPosition(context, JointId::LEFT_HAND);
    m.wristRadius = 0.03f * s;
    for (const DeformedPart &deformed : context.parts)
    {
        if (deformed.part != BasePart::LEFT_ARM)
        {
            continue;
        }
        for (const FVec3 &p : deformed.positions)
        {
            if (std::fabs(p.x - (wrist.x - 0.04f * s)) < 0.015f * s)
            {
                const Float dy = p.y - wrist.y;
                const Float dz = p.z - wrist.z;
                m.wristRadius = std::max(m.wristRadius, std::sqrt(dy * dy + dz * dz));
            }
        }
    }
}

// Clothing that needs its own geometry; everything else is painted on the base texture.
void AddClothing(BuildContext &context)
{
    const auto &config = context.config;
    const auto &m = context.metrics;
    const Float s = m.scale;

    if (config.top == TopStyle::HOODIE)
    {
        CubeSphereDescription hood;
        hood.center = FVec3(0.0f, m.neckBaseHeight, m.chestCenterZ - m.chestHalfDepth * 0.75f);
        hood.axisX = FVec3(m.neckRadius * 2.1f, 0.0f, 0.0f);
        hood.axisY = FVec3(0.0f, 0.055f * s, 0.0f);
        hood.axisZ = FVec3(0.0f, 0.0f, 0.065f * s);
        hood.subdivisions = 2;
        hood.roundness = 0.7f;
        hood.slot = ColorSlot::TOP;
        hood.skin = BlendSkin(JointId::CHEST, JointId::NECK, 0.3f);
        AddCubeSphere(context.mesh, hood);
    }

    if (config.bottom == BottomStyle::SKIRT)
    {
        TubeDescription skirt;
        skirt.sides = 12;
        skirt.angleOffset = PI / 12.0f;
        skirt.doubleSided = true;
        const Float z = m.hipCenterZ;
        skirt.rings = {
            MakeRingY(FVec3(0.0f, m.waistHeight + 0.01f * s, z), m.waistHalfWidth * 1.08f,
                      m.hipHalfDepth * 0.98f, RigidSkin(JointId::HIPS)),
            MakeRingY(FVec3(0.0f, m.crotchHeight + 0.02f * s, z), m.hipHalfWidth * 1.12f,
                      m.hipHalfDepth * 1.12f, RigidSkin(JointId::HIPS)),
            MakeRingY(FVec3(0.0f, 0.6f * s, z + 0.01f * s), m.hipHalfWidth * 1.45f,
                      m.hipHalfDepth * 1.5f, RigidSkin(JointId::HIPS))
        };
        skirt.bandSlots = {ColorSlot::BOTTOM, ColorSlot::BOTTOM};
        AddTube(context.mesh, skirt);
    }
}

// The hair is fitted to the deformed head and body (hair_builder.cpp).
void AddHair(BuildContext &context)
{
    HairFit fit;
    const size_t part_count = std::min(context.parts.size(), context.model.parts.size());
    for (size_t index = 0; index < part_count; ++index)
    {
        const DeformedPart &deformed = context.parts[index];
        std::vector<SurfaceTriangle> *target = deformed.part == BasePart::HEAD    ? &fit.head
                                               : deformed.part == BasePart::TORSO ? &fit.body
                                                                                  : nullptr;
        if (target == nullptr)
        {
            continue;
        }
        const BaseMeshPart &part = context.model.parts[index];
        const std::vector<UInt32> &triangles = part.triangles;
        for (size_t i = 0; i + 2 < triangles.size(); i += 3)
        {
            const UInt32 a = triangles[i];
            const UInt32 b = triangles[i + 1];
            const UInt32 c = triangles[i + 2];
            target->push_back({deformed.positions[a], deformed.positions[b], deformed.positions[c]});
            if (target == &fit.head)
            {
                fit.headUV.push_back({part.vertices[a].uv, part.vertices[b].uv, part.vertices[c].uv});
            }
        }
    }
    const BaseModel &model = context.model;
    fit.isHair = [&model](const FVec2 &uv)
    {
        const Int32 x = static_cast<Int32>(uv.x * static_cast<Float>(model.textureWidth));
        const Int32 y = static_cast<Int32>(uv.y * static_cast<Float>(model.textureHeight));
        return model.GetTexel(x, y).region == TextureRegion::HAIR;
    };
    const BaseFaceLandmarks &lm = context.model.face;
    fit.brow = Deform(context, BasePart::HEAD, lm.brow);
    fit.eyes = Deform(context, BasePart::HEAD, lm.bridge);
    fit.mouth = Deform(context, BasePart::HEAD, lm.mouth);
    fit.chin = Deform(context, BasePart::HEAD, lm.chin);
    fit.hairline = Deform(context, BasePart::HEAD, lm.hairline);
    fit.underHat = context.config.hat != HatStyle::NONE && context.config.hat != HatStyle::CROWN;
    const size_t hair_start = context.mesh.indices.size();
    AddHairMesh(context.mesh, context.config, context.metrics, fit);

    // Hats sit on the head and the hair; glasses are fitted to the face.
    HeadgearFit &headgear = context.headgear;
    headgear.head = fit.head;
    headgear.outside = fit.head;
    const MeshBuilder &mesh = context.mesh;
    for (size_t i = hair_start; i + 2 < mesh.indices.size(); i += 3)
    {
        headgear.outside.push_back({mesh.vertices[mesh.indices[i]].position,
                                    mesh.vertices[mesh.indices[i + 1]].position,
                                    mesh.vertices[mesh.indices[i + 2]].position});
    }
    headgear.leftEye = Deform(context, BasePart::HEAD, lm.leftEye);
    headgear.rightEye = Deform(context, BasePart::HEAD, lm.rightEye);
    headgear.bridge = fit.eyes;
    headgear.brow = fit.brow;
    headgear.chin = fit.chin;
    headgear.hairline = fit.hairline;
}

void AddAccessories(BuildContext &context)
{
    const auto &config = context.config;
    const auto &m = context.metrics;
    const Float s = m.scale;

    // The belt is painted on the trousers (texture_atlas.cpp).
    if (config.accessories.watch)
    {
        const FVec3 hand = JointPosition(context, JointId::LEFT_HAND);
        const FVec3 wrist = hand - FVec3(0.04f * s, 0.0f, 0.0f);
        const Float radius = m.wristRadius * 1.05f;
        const SkinWeights lower = RigidSkin(JointId::LEFT_LOWER_ARM);
        TubeDescription watch;
        watch.sides = 6;
        watch.angleOffset = PI / 6.0f;
        watch.rings = {
            MakeRingX(wrist - FVec3(0.01f * s, 0.0f, 0.0f), radius, radius, lower),
            MakeRingX(wrist + FVec3(0.01f * s, 0.0f, 0.0f), radius, radius, lower)
        };
        watch.bandSlots = {ColorSlot::LEATHER};
        AddTube(context.mesh, watch);
        AddBox(
            context.mesh, wrist + FVec3(0.0f, radius + 0.003f * s, 0.0f),
            FVec3(0.011f * s, 0.004f * s, 0.011f * s), ColorSlot::GOLD, lower
        );
    }

    if (config.accessories.scarf)
    {
        TubeDescription scarf;
        scarf.sides = 8;
        scarf.rings = {
            MakeRingY(FVec3(0.0f, m.neckBaseHeight - 0.03f * s, 0.005f * s), m.neckRadius * 2.0f,
                      m.neckRadius * 2.0f, BlendSkin(JointId::CHEST, JointId::NECK, 0.3f)),
            MakeRingY(FVec3(0.0f, m.neckBaseHeight + 0.02f * s, 0.005f * s), m.neckRadius * 1.9f,
                      m.neckRadius * 1.85f, BlendSkin(JointId::CHEST, JointId::NECK, 0.6f)),
            MakeRingY(FVec3(0.0f, m.neckBaseHeight + 0.05f * s, 0.005f * s), m.neckRadius * 1.5f,
                      m.neckRadius * 1.45f, RigidSkin(JointId::NECK))
        };
        scarf.bandSlots = {ColorSlot::ACCESSORY, ColorSlot::ACCESSORY};
        scarf.capEnd = false;
        AddTube(context.mesh, scarf);
        AddOrientedBox(
            context.mesh,
            FVec3(0.05f * s, m.shoulderTopHeight - 0.1f * s, m.chestHalfDepth * 0.85f + 0.025f * s),
            FVec3(0.03f * s, 0.0f, 0.0f), FVec3(0.0f, 0.1f * s, 0.01f * s),
            FVec3(0.0f, 0.0f, 0.012f * s), ColorSlot::ACCESSORY, RigidSkin(JointId::CHEST)
        );
    }

    if (config.accessories.backpack)
    {
        const Float center_y = (m.waistHeight + m.shoulderTopHeight) * 0.5f;
        CubeSphereDescription pack;
        pack.center = FVec3(0.0f, center_y, -(m.chestHalfDepth + 0.065f * s));
        pack.axisX = FVec3(0.12f * s * m.build, 0.0f, 0.0f);
        pack.axisY = FVec3(0.0f, 0.15f * s, 0.0f);
        pack.axisZ = FVec3(0.0f, 0.0f, 0.065f * s);
        pack.subdivisions = 2;
        pack.roundness = 0.3f;
        pack.slot = ColorSlot::ACCESSORY;
        pack.skin = RigidSkin(JointId::CHEST);
        AddCubeSphere(context.mesh, pack);
        AddBox(
            context.mesh, FVec3(0.0f, center_y - 0.06f * s, -(m.chestHalfDepth + 0.135f * s)),
            FVec3(0.08f * s * m.build, 0.06f * s, 0.015f * s), ColorSlot::DARK,
            RigidSkin(JointId::CHEST)
        );
        for (const Float side : {1.0f, -1.0f})
        {
            const Float x = side * 0.085f * s * m.build;
            AddBox(
                context.mesh,
                FVec3(x, m.shoulderTopHeight - 0.12f * s, m.chestHalfDepth + 0.01f * s),
                FVec3(0.018f * s, 0.12f * s, 0.006f * s), ColorSlot::DARK, RigidSkin(JointId::CHEST)
            );
            AddBox(
                context.mesh, FVec3(x, m.shoulderTopHeight + 0.006f * s, 0.0f),
                FVec3(0.018f * s, 0.008f * s, m.chestHalfDepth * 0.95f), ColorSlot::DARK,
                RigidSkin(JointId::CHEST)
            );
        }
    }

    if (config.accessories.cape)
    {
        TubeDescription cape;
        cape.sides = 4;
        cape.angleOffset = PI / 4.0f;
        cape.capStart = true;
        cape.capEnd = true;
        cape.startCapSlot = ColorSlot::ACCESSORY;
        cape.endCapSlot = ColorSlot::ACCESSORY;
        const Float back = context.config.accessories.backpack ? 0.14f * s : 0.0f;
        const Float thickness = 0.008f * s;
        cape.rings = {
            MakeRingY(FVec3(0.0f, m.shoulderTopHeight + 0.01f * s, -(m.chestHalfDepth * 0.85f + 0.02f * s + back)),
                      m.chestHalfWidth * 1.25f, thickness, RigidSkin(JointId::CHEST)),
            MakeRingY(FVec3(0.0f, m.waistHeight, -(m.chestHalfDepth + 0.06f * s + back)),
                      m.chestHalfWidth * 1.45f, thickness, RigidSkin(JointId::SPINE)),
            MakeRingY(FVec3(0.0f, 0.45f * s, -(m.chestHalfDepth + 0.14f * s + back)),
                      m.chestHalfWidth * 1.7f, thickness, RigidSkin(JointId::HIPS))
        };
        cape.bandSlots = {ColorSlot::ACCESSORY, ColorSlot::ACCESSORY};
        AddTube(context.mesh, cape);
        for (const Float side : {1.0f, -1.0f})
        {
            AddBox(
                context.mesh,
                FVec3(side * m.neckRadius * 1.8f, m.shoulderTopHeight - 0.01f * s, m.chestHalfDepth * 0.6f),
                FVec3(0.016f * s, 0.016f * s, 0.008f * s), ColorSlot::GOLD, RigidSkin(JointId::CHEST)
            );
        }
    }
}
} // namespace

GeneratedCharacter GenerateCharacter(const CharacterConfig &config, const FaceShape &face)
{
    GeneratedCharacter character;
    character.skeleton = CreateSkeleton(config);
    BuildContext context{config, character.skeleton, character.skeleton.metrics, character.mesh,
                         face,   GetBaseModel(),     {},                         {}};
    if (!context.model.loaded)
    {
        return character;
    }

    AddBaseBody(context);
    MeasureBody(context);
    AddClothing(context);
    AddHair(context);
    AddHatMesh(context.mesh, config, context.metrics, context.headgear);
    AddGlassesMesh(context.mesh, config, context.metrics, context.headgear);
    AddAccessories(context);
    SpreadPaletteUVs(context.mesh);
    return character;
}
