#include "character_generator.h"
#include "base_model.h"
#include "character_config.h"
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
constexpr Float HEAD_ROUNDNESS = 0.6f;
constexpr UInt32 HEAD_SUBDIVISIONS = 4;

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
    Float hairScale = 1.0f;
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

CubeSphereDescription HeadShell(const BodyMetrics &metrics, const FVec3 &scale, const ColorSlot slot)
{
    CubeSphereDescription shell;
    shell.center = metrics.headCenter;
    shell.axisX = FVec3(metrics.headHalfExtents.x * scale.x, 0.0f, 0.0f);
    shell.axisY = FVec3(0.0f, metrics.headHalfExtents.y * scale.y, 0.0f);
    shell.axisZ = FVec3(0.0f, 0.0f, metrics.headHalfExtents.z * scale.z);
    shell.subdivisions = HEAD_SUBDIVISIONS;
    shell.roundness = HEAD_ROUNDNESS;
    shell.slot = slot;
    shell.skin = RigidSkin(JointId::HEAD);
    return shell;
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

void AddSpikes(BuildContext &context, const Float shell_scale)
{
    const auto &m = context.metrics;
    const Float s = m.scale;
    const FVec3 directions[] = {
        FVec3(0.0f, 1.0f, 0.2f),   FVec3(0.5f, 0.9f, 0.1f),   FVec3(-0.5f, 0.9f, 0.1f),
        FVec3(0.0f, 0.8f, -0.6f),  FVec3(0.55f, 0.6f, -0.5f), FVec3(-0.55f, 0.6f, -0.5f),
        FVec3(0.3f, 0.85f, 0.55f), FVec3(-0.3f, 0.85f, 0.55f)
    };
    for (const FVec3 &direction : directions)
    {
        const FVec3 dir = math::GetNormalized(direction);
        const FVec3 base = m.headCenter + dir * m.headHalfExtents * shell_scale * 0.92f;
        const FVec3 tip = base + dir * 0.08f * s;
        const FVec3 helper = std::fabs(dir.y) > 0.9f ? FVec3(1.0f, 0.0f, 0.0f) : FVec3(0.0f, 1.0f, 0.0f);
        const FVec3 u = math::GetNormalized(math::GetCrossProduct(dir, helper)) * 0.035f * s;
        const FVec3 v = math::GetNormalized(math::GetCrossProduct(dir, u)) * 0.035f * s;
        TubeDescription spike;
        spike.sides = 4;
        TubeRing base_ring;
        base_ring.center = base;
        base_ring.axisU = u;
        base_ring.axisV = v;
        base_ring.skin = RigidSkin(JointId::HEAD);
        TubeRing tip_ring = base_ring;
        tip_ring.center = tip;
        tip_ring.axisU = u * 0.02f;
        tip_ring.axisV = v * 0.02f;
        spike.rings = {base_ring, tip_ring};
        spike.bandSlots = {ColorSlot::HAIR};
        AddTube(context.mesh, spike);
    }
}


void AddHair(BuildContext &context)
{
    const auto &config = context.config;
    const auto &m = context.metrics;
    const Float s = m.scale;

    auto add_shell = [&context, &m](const FVec3 &scale, const FVec3 &offset,
                                    std::function<Bool(const FVec3 &)> include)
    {
        CubeSphereDescription shell = HeadShell(m, scale, ColorSlot::HAIR);
        shell.center = shell.center + offset;
        shell.include = std::move(include);
        AddCubeSphere(context.mesh, shell);
    };

    auto short_cut = [](const FVec3 &c)
    {
        if (c.z > 0.99f)
        {
            return c.y > 0.5f;
        }
        return c.y > -0.35f + 0.55f * std::max(c.z, 0.0f);
    };

    switch (config.hair)
    {
    // Bald, buzz and short hair are painted on the head's texture (texture_atlas.cpp).
    case HairStyle::BALD:
        context.hairScale = 1.0f;
        break;
    case HairStyle::BUZZ:
        context.hairScale = 1.02f;
        break;
    case HairStyle::SHORT:
        context.hairScale = 1.05f;
        break;
    case HairStyle::SPIKY:
        context.hairScale = 1.25f;
        add_shell(FVec3(1.07f, 1.08f, 1.07f), FVec3::Zero(), short_cut);
        AddSpikes(context, 1.08f);
        break;
    case HairStyle::BOB:
    case HairStyle::LONG:
    {
        context.hairScale = 1.13f;
        add_shell(FVec3(1.13f, 1.12f, 1.12f), FVec3(0.0f, 0.005f * s, -0.005f * s),
                  [](const FVec3 &c)
                  {
                      if (c.z > 0.99f)
                      {
                          return c.y > 0.45f;
                      }
                      if (c.z > 0.5f)
                      {
                          return c.y > -0.55f;
                      }
                      return c.y > -0.99f;
                  });
        if (config.hair == HairStyle::LONG)
        {
            const Float neck_height = m.neckBaseHeight + 0.03f * s;
            CubeSphereDescription back;
            back.center = FVec3(0.0f, m.headCenter.y - 0.17f * s, -m.headHalfExtents.z * 0.85f);
            back.axisX = FVec3(m.headHalfExtents.x * 1.08f, 0.0f, 0.0f);
            back.axisY = FVec3(0.0f, 0.17f * s, 0.0f);
            back.axisZ = FVec3(0.0f, 0.0f, 0.045f * s);
            back.subdivisions = 2;
            back.roundness = 0.3f;
            back.slot = ColorSlot::HAIR;
            back.skinAt = [neck_height](const FVec3 &position)
            {
                return position.y > neck_height ? RigidSkin(JointId::HEAD)
                                                : RigidSkin(JointId::CHEST);
            };
            AddCubeSphere(context.mesh, back);
        }
        break;
    }
    case HairStyle::PONYTAIL:
    {
        context.hairScale = 1.09f;
        add_shell(FVec3(1.08f, 1.09f, 1.08f), FVec3(0.0f, 0.005f * s, 0.0f), short_cut);
        const FVec3 root =
            m.headCenter + FVec3(0.0f, 0.03f * s, -m.headHalfExtents.z * 1.05f);
        TubeDescription tail;
        tail.sides = 6;
        const SkinWeights head_skin = RigidSkin(JointId::HEAD);
        auto ring = [&](const FVec3 &center, const Float radius)
        {
            TubeRing r;
            r.center = center;
            r.axisU = FVec3(radius, 0.0f, 0.0f);
            r.axisV = FVec3(0.0f, radius * 0.6f, radius * 0.8f);
            r.skin = head_skin;
            return r;
        };
        tail.rings = {
            ring(root + FVec3(0.0f, 0.0f, 0.02f * s), 0.03f * s),
            ring(root + FVec3(0.0f, 0.0f, -0.01f * s), 0.03f * s),
            ring(root + FVec3(0.0f, -0.005f * s, -0.012f * s), 0.04f * s),
            ring(root + FVec3(0.0f, -0.08f * s, -0.06f * s), 0.045f * s),
            ring(root + FVec3(0.0f, -0.2f * s, -0.07f * s), 0.012f * s)
        };
        tail.bandSlots = {ColorSlot::DARK, ColorSlot::HAIR, ColorSlot::HAIR, ColorSlot::HAIR};
        tail.capEnd = true;
        tail.endCapSlot = ColorSlot::HAIR;
        AddTube(context.mesh, tail);
        break;
    }
    case HairStyle::MOHAWK:
        context.hairScale = 1.0f;
        add_shell(FVec3(0.3f, 1.35f, 1.12f), FVec3(0.0f, 0.0f, 0.0f),
                  [](const FVec3 &c) { return c.y > -0.2f && !(c.z > 0.99f && c.y < 0.7f); });
        break;
    case HairStyle::AFRO:
        context.hairScale = 1.45f;
        {
            CubeSphereDescription afro = HeadShell(m, FVec3(1.45f, 1.4f, 1.4f), ColorSlot::HAIR);
            afro.center = afro.center + FVec3(0.0f, 0.04f * s, -0.02f * s);
            afro.roundness = 0.85f;
            afro.include = [](const FVec3 &c)
            { return c.y > -0.45f && !(c.z > 0.3f && c.y < 0.15f); };
            AddCubeSphere(context.mesh, afro);
        }
        break;
    }
}

void AddHat(BuildContext &context)
{
    const auto &config = context.config;
    const auto &m = context.metrics;
    const Float s = m.scale;
    const SkinWeights head = RigidSkin(JointId::HEAD);
    const Float hat_scale = std::max(1.0f, context.hairScale) * 1.06f;
    const Float radius_x = m.headHalfExtents.x * hat_scale;
    const Float radius_z = m.headHalfExtents.z * hat_scale;
    const Float base_y = m.headCenter.y + m.headHalfExtents.y * 0.35f * hat_scale;
    const Float top_y = m.headCenter.y + m.headHalfExtents.y * hat_scale;

    auto ring = [&head](const Float y, const Float rx, const Float rz, const Float z = 0.0f)
    { return MakeRingY(FVec3(0.0f, y, z), rx, rz, head); };

    auto add_brim = [&](const Float y, const Float inner, const Float outer_x, const Float outer_z,
                        const ColorSlot slot, const Float lip = 0.0f)
    {
        TubeDescription brim;
        brim.sides = 12;
        brim.doubleSided = true;
        brim.rings = {
            ring(y + lip, outer_x, outer_z), ring(y, (outer_x + inner) * 0.5f, (outer_z + inner) * 0.5f),
            ring(y, inner * 0.9f, inner * 0.9f)
        };
        brim.bandSlots = {slot, slot};
        AddTube(context.mesh, brim);
    };

    switch (config.hat)
    {
    case HatStyle::NONE:
        break;
    case HatStyle::CAP:
    {
        CubeSphereDescription dome = HeadShell(m, FVec3(hat_scale, hat_scale, hat_scale), ColorSlot::HAT);
        dome.include = [](const FVec3 &c) { return c.y > 0.3f; };
        AddCubeSphere(context.mesh, dome);
        const Float brim_y = m.headCenter.y + m.headHalfExtents.y * 0.42f * hat_scale;
        AddOrientedBox(
            context.mesh, FVec3(0.0f, brim_y, radius_z * 0.95f + 0.06f * s),
            FVec3(radius_x * 0.85f, 0.0f, 0.0f), FVec3(0.0f, 0.006f * s, 0.0f),
            FVec3(0.0f, -0.012f * s, 0.07f * s), ColorSlot::HAT_SECONDARY, head
        );
        AddBox(
            context.mesh, FVec3(0.0f, top_y + 0.004f * s, 0.0f),
            FVec3(0.014f * s, 0.008f * s, 0.014f * s), ColorSlot::HAT_SECONDARY, head
        );
        break;
    }
    case HatStyle::BEANIE:
    {
        CubeSphereDescription dome =
            HeadShell(m, FVec3(hat_scale * 1.02f, hat_scale * 1.04f, hat_scale * 1.02f), ColorSlot::HAT);
        dome.include = [](const FVec3 &c) { return c.y > 0.2f; };
        AddCubeSphere(context.mesh, dome);
        TubeDescription fold;
        fold.sides = 10;
        fold.rings = {
            ring(base_y - 0.012f * s, radius_x * 1.2f, radius_z * 1.18f),
            ring(base_y + 0.035f * s, radius_x * 1.18f, radius_z * 1.16f)
        };
        fold.bandSlots = {ColorSlot::HAT_SECONDARY};
        fold.capStart = false;
        AddTube(context.mesh, fold);
        CubeSphereDescription pompom;
        pompom.center = FVec3(0.0f, top_y + 0.05f * s, 0.0f);
        pompom.axisX = FVec3(0.04f * s, 0.0f, 0.0f);
        pompom.axisY = FVec3(0.0f, 0.04f * s, 0.0f);
        pompom.axisZ = FVec3(0.0f, 0.0f, 0.04f * s);
        pompom.subdivisions = 2;
        pompom.roundness = 1.0f;
        pompom.slot = ColorSlot::HAT_SECONDARY;
        pompom.skin = head;
        AddCubeSphere(context.mesh, pompom);
        break;
    }
    case HatStyle::TOPHAT:
    {
        const Float y0 = m.headCenter.y + m.headHalfExtents.y * 0.55f * hat_scale;
        add_brim(y0, radius_x, radius_x * 1.55f, radius_z * 1.5f, ColorSlot::HAT);
        TubeDescription crown;
        crown.sides = 12;
        crown.rings = {
            ring(y0, radius_x * 0.95f, radius_z * 0.9f),
            ring(y0 + 0.05f * s, radius_x * 0.95f, radius_z * 0.9f),
            ring(y0 + 0.05f * s, radius_x * 0.95f, radius_z * 0.9f),
            ring(y0 + 0.26f * s, radius_x * 1.02f, radius_z * 0.97f)
        };
        crown.bandSlots = {ColorSlot::HAT_SECONDARY, ColorSlot::HAT, ColorSlot::HAT};
        crown.capEnd = true;
        crown.endCapSlot = ColorSlot::HAT;
        AddTube(context.mesh, crown);
        break;
    }
    case HatStyle::COWBOY:
    {
        const Float y0 = m.headCenter.y + m.headHalfExtents.y * 0.5f * hat_scale;
        add_brim(y0, radius_x, radius_x * 2.2f, radius_z * 1.8f, ColorSlot::HAT, 0.04f * s);
        TubeDescription crown;
        crown.sides = 10;
        crown.rings = {
            ring(y0, radius_x * 0.98f, radius_z * 0.92f),
            ring(y0 + 0.035f * s, radius_x * 0.97f, radius_z * 0.9f),
            ring(y0 + 0.035f * s, radius_x * 0.97f, radius_z * 0.9f),
            ring(y0 + 0.15f * s, radius_x * 0.82f, radius_z * 0.75f),
            ring(y0 + 0.13f * s, radius_x * 0.2f, radius_z * 0.6f)
        };
        crown.bandSlots = {
            ColorSlot::HAT_SECONDARY, ColorSlot::HAT, ColorSlot::HAT, ColorSlot::HAT
        };
        crown.capEnd = true;
        crown.endCapSlot = ColorSlot::HAT;
        AddTube(context.mesh, crown);
        break;
    }
    case HatStyle::WIZARD:
    {
        const Float y0 = m.headCenter.y + m.headHalfExtents.y * 0.45f * hat_scale;
        add_brim(y0, radius_x, radius_x * 1.7f, radius_z * 1.65f, ColorSlot::HAT);
        TubeDescription cone;
        cone.sides = 8;
        cone.rings = {
            ring(y0, radius_x, radius_z),
            ring(y0 + 0.04f * s, radius_x * 0.94f, radius_z * 0.94f),
            ring(y0 + 0.04f * s, radius_x * 0.94f, radius_z * 0.94f),
            ring(y0 + 0.22f * s, radius_x * 0.5f, radius_z * 0.5f, -0.03f * s),
            ring(y0 + 0.36f * s, radius_x * 0.18f, radius_z * 0.18f, -0.1f * s),
            ring(y0 + 0.4f * s, radius_x * 0.01f, radius_z * 0.01f, -0.18f * s)
        };
        cone.bandSlots = {
            ColorSlot::HAT_SECONDARY, ColorSlot::HAT, ColorSlot::HAT, ColorSlot::HAT,
            ColorSlot::HAT
        };
        AddTube(context.mesh, cone);
        break;
    }
    case HatStyle::CROWN:
    {
        const Float y0 = m.headCenter.y + m.headHalfExtents.y * 0.55f * hat_scale;
        const Float crown_height = 0.05f * s;
        TubeDescription band;
        band.sides = 10;
        band.doubleSided = true;
        band.rings = {
            ring(y0, radius_x * 0.98f, radius_z * 0.98f),
            ring(y0 + crown_height, radius_x * 1.04f, radius_z * 1.04f)
        };
        band.bandSlots = {ColorSlot::HAT};
        AddTube(context.mesh, band);
        for (UInt32 i = 0; i < 10; ++i)
        {
            const Float angle = 2.0f * PI * (static_cast<Float>(i) + 0.5f) / 10.0f;
            const FVec3 base(
                std::cos(angle) * radius_x * 1.0f, y0 + crown_height, std::sin(angle) * radius_z * 1.0f
            );
            const FVec3 outward = math::GetNormalized(FVec3(base.x, 0.0f, base.z));
            const FVec3 tangent(-outward.z, 0.0f, outward.x);
            TubeDescription spike;
            spike.sides = 4;
            TubeRing a;
            a.center = base;
            a.axisU = tangent * 0.022f * s;
            a.axisV = outward * 0.008f * s;
            a.skin = head;
            TubeRing b = a;
            b.center = base + FVec3(0.0f, 0.045f * s, 0.0f);
            b.axisU = tangent * 0.001f * s;
            b.axisV = outward * 0.001f * s;
            spike.rings = {a, b};
            spike.bandSlots = {ColorSlot::HAT};
            AddTube(context.mesh, spike);
        }
        AddBox(
            context.mesh, FVec3(0.0f, y0 + crown_height * 0.5f, radius_z * 1.03f),
            FVec3(0.014f * s, 0.014f * s, 0.008f * s), ColorSlot::HAT_SECONDARY, head
        );
        break;
    }
    case HatStyle::VIKING:
    {
        CubeSphereDescription dome =
            HeadShell(m, FVec3(hat_scale, hat_scale, hat_scale), ColorSlot::HAT);
        dome.include = [](const FVec3 &c) { return c.y > 0.15f; };
        AddCubeSphere(context.mesh, dome);
        TubeDescription band;
        band.sides = 10;
        band.rings = {
            ring(base_y - 0.02f * s, radius_x * 1.18f, radius_z * 1.16f),
            ring(base_y + 0.015f * s, radius_x * 1.17f, radius_z * 1.15f)
        };
        band.bandSlots = {ColorSlot::HAT_SECONDARY};
        AddTube(context.mesh, band);
        for (const Float side : {1.0f, -1.0f})
        {
            TubeDescription horn;
            horn.sides = 6;
            auto horn_ring = [&](const Float x, const Float y, const Float r)
            {
                return MakeRingX(
                    FVec3(side * x, y, 0.0f), r, r, head
                );
            };
            horn.rings = {
                horn_ring(radius_x * 0.8f, base_y + 0.05f * s, 0.035f * s),
                horn_ring(radius_x * 1.3f, base_y + 0.075f * s, 0.028f * s),
                horn_ring(radius_x * 1.6f, base_y + 0.16f * s, 0.016f * s),
                horn_ring(radius_x * 1.68f, base_y + 0.26f * s, 0.002f * s)
            };
            horn.bandSlots = {ColorSlot::WHITE, ColorSlot::WHITE, ColorSlot::WHITE};
            AddTube(context.mesh, horn);
        }
        break;
    }
    case HatStyle::PARTY:
    {
        const Float y0 = top_y - 0.03f * s;
        TubeDescription cone;
        cone.sides = 8;
        cone.capStart = true;
        cone.startCapSlot = ColorSlot::HAT;
        const Float height = 0.24f * s;
        const Float base_radius = radius_x * 0.55f;
        for (UInt32 i = 0; i <= 4; ++i)
        {
            const Float t = static_cast<Float>(i) / 4.0f;
            const Float r = base_radius * (1.0f - t) + 0.003f * s;
            cone.rings.push_back(ring(y0 + height * t, r, r));
            if (i < 4)
            {
                cone.bandSlots.push_back(i % 2 == 0 ? ColorSlot::HAT : ColorSlot::HAT_SECONDARY);
            }
        }
        AddTube(context.mesh, cone);
        AddBox(
            context.mesh, FVec3(0.0f, y0 + height + 0.012f * s, 0.0f),
            FVec3(0.02f * s, 0.02f * s, 0.02f * s), ColorSlot::HAT_SECONDARY, head
        );
        break;
    }
    }
}

void AddGlasses(BuildContext &context, const Bool sun)
{
    const auto &m = context.metrics;
    const Float s = m.scale * m.headScale;
    const SkinWeights head = RigidSkin(JointId::HEAD);
    const BaseFaceLandmarks &lm = context.model.face;
    const FVec3 eyes[2] = {Deform(context, BasePart::HEAD, lm.leftEye),
                           Deform(context, BasePart::HEAD, lm.rightEye)};
    const FVec3 bridge_point = Deform(context, BasePart::HEAD, lm.bridge);
    const FVec3 brow = Deform(context, BasePart::HEAD, lm.brow);
    const Float spacing = std::fabs(eyes[0].x - eyes[1].x);
    const Float half_width = spacing * 0.4f;
    const Float half_height = 0.016f * s;
    const Float bar = 0.003f * s;
    const ColorSlot frame = ColorSlot::ACCESSORY;
    // The lenses rest in front of the brow ridge and the bridge of the nose.
    const Float front_z = std::max({eyes[0].z, eyes[1].z, bridge_point.z, brow.z}) + 0.008f * s;

    FVec3 centers[2];
    for (UInt32 i = 0; i < 2; ++i)
    {
        const Float side = i == 0 ? 1.0f : -1.0f;
        const FVec3 center(eyes[i].x, eyes[i].y, front_z);
        centers[i] = center;
        AddBox(context.mesh, center + FVec3(0.0f, half_height, 0.0f), FVec3(half_width + bar, bar, bar), frame, head);
        AddBox(context.mesh, center - FVec3(0.0f, half_height, 0.0f), FVec3(half_width + bar, bar, bar), frame, head);
        AddBox(context.mesh, center + FVec3(half_width, 0.0f, 0.0f), FVec3(bar, half_height, bar), frame, head);
        AddBox(context.mesh, center - FVec3(half_width, 0.0f, 0.0f), FVec3(bar, half_height, bar), frame, head);
        if (sun)
        {
            AddBox(context.mesh, center, FVec3(half_width, half_height, bar * 0.5f), ColorSlot::LENS, head);
        }
        const Float temple_x = side * (m.headHalfExtents.x + 0.004f * m.scale);
        const Float back_z = m.headCenter.z - m.headHalfExtents.z * 0.15f;
        const Float temple_y = center.y + half_height * 0.6f;
        AddBox(
            context.mesh, FVec3(temple_x, temple_y, (front_z + back_z) * 0.5f),
            FVec3(bar * 0.8f, bar * 0.8f, (front_z - back_z) * 0.5f), frame, head
        );
        AddBox(
            context.mesh,
            FVec3((center.x + side * half_width + temple_x) * 0.5f, temple_y, front_z - 0.002f * s),
            FVec3(std::fabs(temple_x - center.x - side * half_width) * 0.5f + bar, bar * 0.8f, bar * 0.8f),
            frame, head
        );
    }
    const FVec3 bridge = (centers[0] + centers[1]) * 0.5f + FVec3(0.0f, half_height * 0.4f, 0.0f);
    AddBox(context.mesh, bridge, FVec3(std::fabs(centers[0].x - bridge.x) - half_width, bar * 0.8f, bar), frame, head);
}

void AddAccessories(BuildContext &context)
{
    const auto &config = context.config;
    const auto &m = context.metrics;
    const Float s = m.scale;

    if (config.accessories.sunglasses)
    {
        AddGlasses(context, true);
    }
    else if (config.accessories.glasses)
    {
        AddGlasses(context, false);
    }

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
                         face,   GetBaseModel(),     {},                         1.0f};
    if (!context.model.loaded)
    {
        return character;
    }

    AddBaseBody(context);
    MeasureBody(context);
    AddClothing(context);
    AddHair(context);
    AddHat(context);
    AddAccessories(context);
    return character;
}
