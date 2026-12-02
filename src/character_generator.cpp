#include "character_generator.h"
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
constexpr UInt32 TORSO_SIDES = 12;

enum class LimbAxis : UInt8
{
    X,
    Y
};

struct LimbStation
{
    FVec3 center{0.0f, 0.0f, 0.0f};
    Float radiusA = 0.0f;
    Float radiusB = 0.0f;
    SkinWeights skin;
    std::vector<Float> sideScale;
};

struct LimbDescription
{
    std::vector<LimbStation> stations;
    std::vector<ColorSlot> bandSlots;
    std::vector<Float> bandInflate;
    LimbAxis axis = LimbAxis::Y;
    UInt32 sides = 6;
    Float angleOffset = 0.0f;
    Bool capStart = false;
    Bool capEnd = false;
    std::function<ColorSlot(size_t band, UInt32 side, ColorSlot slot)> slotOverride;
};

// The head is a ring mesh laid over the same rounded cube as the hair and hat shells. Rows sit on
// the face landmarks (FaceShape) and the front face is sculpted per row and column, so the
// skull, brow, eye sockets, nose, cheekbones, lips and chin follow the drawn or scanned face.
constexpr size_t HEAD_ROWS = 10;
constexpr size_t HEAD_COLUMNS = 5;

struct HeadSculpt
{
    // Rows top to bottom in cube face coordinates (1 = crown edge, -1 = under the chin).
    std::array<Float, HEAD_ROWS> rowCy{};
    std::array<Float, HEAD_ROWS> rowWidth{};
    // Columns from the centre line outward: centre, nose, eye, cheek, face edge.
    std::array<Float, HEAD_COLUMNS> columnCx{};
    // Forward offset of the front face, in head half depths.
    std::array<std::array<Float, HEAD_COLUMNS>, HEAD_ROWS> depth{};
};

struct HeadPoint
{
    FVec3 cube{0.0f, 0.0f, 0.0f};
    FVec3 base{0.0f, 0.0f, 0.0f};
    FVec3 position{0.0f, 0.0f, 0.0f};
    FVec2 faceUv{0.0f, 0.0f};
    Bool front = false;
};

struct BuildContext
{
    const CharacterConfig &config;
    const Skeleton &skeleton;
    const BodyMetrics &metrics;
    MeshBuilder &mesh;
    const FaceShape &face;
    HeadSculpt sculpt;
    Float hairScale = 1.0f;
};

FVec3 JointPosition(const BuildContext &context, const JointId id)
{
    return GetJointPosition(context.skeleton, id);
}

FVec3 Lerp(const FVec3 &a, const FVec3 &b, const Float t)
{
    return a + (b - a) * t;
}

TubeRing MakeLimbRing(const LimbDescription &limb, const LimbStation &station, const Float inflate)
{
    TubeRing ring =
        limb.axis == LimbAxis::X
            ? MakeRingX(station.center, station.radiusA * inflate, station.radiusB * inflate,
                        station.skin)
            : MakeRingY(station.center, station.radiusA * inflate, station.radiusB * inflate,
                        station.skin);
    ring.sideScale = station.sideScale;
    return ring;
}

// Per side radius multipliers for a ring of `sides` sides: `shape` maps the side's angle (0 =
// +x / up, PI / 2 = +z, the front) to its scale.
template <typename TShape>
std::vector<Float> ShapeSides(const UInt32 sides, const Float angle_offset, TShape shape)
{
    std::vector<Float> scales(sides);
    for (UInt32 k = 0; k < sides; ++k)
    {
        scales[k] = shape(angle_offset + 2.0f * PI * static_cast<Float>(k) / sides);
    }
    return scales;
}

// Bump of height `amount` centred on `center` (radians) with half width `width`.
Float AngleBump(const Float angle, const Float center, const Float width, const Float amount)
{
    const Float delta = std::fabs(std::remainder(angle - center, 2.0f * PI));
    return delta >= width ? 0.0f : amount * (1.0f - delta / width);
}

void AddLimb(MeshBuilder &mesh, const LimbDescription &limb)
{
    TubeDescription tube;
    tube.sides = limb.sides;
    tube.angleOffset = limb.angleOffset;
    tube.capStart = limb.capStart;
    tube.capEnd = limb.capEnd;
    tube.startCapSlot = limb.bandSlots.front();
    tube.endCapSlot = limb.bandSlots.back();

    std::vector<size_t> ring_band;
    const size_t band_count = limb.stations.size() - 1;
    for (size_t band = 0; band < band_count; ++band)
    {
        const Float inflate = limb.bandInflate[band];
        if (band == 0)
        {
            tube.rings.push_back(MakeLimbRing(limb, limb.stations[0], inflate));
        }
        else if (inflate != limb.bandInflate[band - 1])
        {
            tube.rings.push_back(MakeLimbRing(limb, limb.stations[band], inflate));
            const Bool grows = inflate > limb.bandInflate[band - 1];
            tube.bandSlots.push_back(grows ? limb.bandSlots[band] : limb.bandSlots[band - 1]);
            ring_band.push_back(grows ? band : band - 1);
        }
        tube.rings.push_back(MakeLimbRing(limb, limb.stations[band + 1], inflate));
        tube.bandSlots.push_back(limb.bandSlots[band]);
        ring_band.push_back(band);
    }

    if (limb.slotOverride)
    {
        tube.slotOverride = [&limb, ring_band](size_t tube_band, UInt32 side, ColorSlot slot)
        { return limb.slotOverride(ring_band[tube_band], side, slot); };
    }
    AddTube(mesh, tube);
}

HeadSculpt CreateHeadSculpt(const FaceShape &face)
{
    HeadSculpt sculpt;
    const Float nose_tip_v = face.eyeV + (face.noseV - face.eyeV) * 0.7f;
    const Float lip_chin_v = (face.mouthV + face.chinV) * 0.5f;
    const std::array<Float, HEAD_ROWS> row_v = {
        0.0f, face.browV * 0.5f, face.browV, face.eyeV, nose_tip_v,
        face.noseV, face.mouthV, lip_chin_v, face.chinV, 1.0f
    };
    for (size_t row = 0; row < HEAD_ROWS; ++row)
    {
        sculpt.rowCy[row] = 1.0f - 2.0f * row_v[row];
    }

    const Float jaw_top = face.cheekWidth + (face.jawWidth - face.cheekWidth) * 0.45f;
    const Float chin = face.jawWidth + (face.chinWidth - face.jawWidth) * 0.55f;
    sculpt.rowWidth = {
        1.0f, face.foreheadWidth, (face.foreheadWidth + 1.0f) * 0.5f, 1.0f, face.cheekWidth,
        face.cheekWidth, jaw_top, face.jawWidth, chin, face.chinWidth
    };

    const Float eye_cx = 2.0f * face.eyeHalfSpacing;
    const Float nose_cx = std::min(2.0f * face.noseHalfWidth, eye_cx * 0.6f);
    const Float cheek_cx = std::min(0.92f, (eye_cx + 1.0f) * 0.5f + 0.04f);
    sculpt.columnCx = {0.0f, nose_cx, eye_cx, cheek_cx, 1.0f};

    const Float nose = face.noseDepth;
    const Float brow = face.browDepth;
    const Float chin_depth = face.chinDepth;
    sculpt.depth = {{
        {0.0f, 0.0f, 0.0f, 0.0f, 0.0f},                                 // crown edge
        {0.02f, 0.02f, 0.01f, 0.0f, 0.0f},                              // forehead
        {0.03f * brow, 0.05f * brow, 0.06f * brow, 0.02f * brow, 0.0f}, // brow ridge
        {0.06f * nose, -0.01f, -0.05f, -0.01f, 0.0f},                   // bridge, eye sockets
        {0.22f * nose, 0.05f * nose, 0.01f, 0.0f, 0.0f},                // nose tip
        {0.09f * nose, 0.07f, 0.04f, 0.02f, 0.0f},                      // nostrils, cheekbones
        {0.05f, 0.03f, 0.0f, -0.01f, 0.0f},                             // lips
        {-0.01f, -0.01f, -0.02f, -0.02f, 0.0f},                         // under the lip
        {0.05f * chin_depth, 0.03f * chin_depth, -0.01f, -0.02f, 0.0f}, // chin
        {-0.02f, -0.02f, 0.0f, 0.0f, 0.0f}                              // under the chin
    }};
    return sculpt;
}

// Index of the segment [i, i + 1] of a monotonic table that holds value, and the blend in it.
template <size_t TSize>
size_t FindSegment(const std::array<Float, TSize> &table, const Float value, Float &t)
{
    const Bool descending = table.front() > table.back();
    for (size_t i = 0; i + 1 < TSize; ++i)
    {
        const Float a = table[i];
        const Float b = table[i + 1];
        const Bool inside = descending ? value <= a && value >= b : value >= a && value <= b;
        if (inside || i + 2 == TSize)
        {
            t = std::fabs(b - a) > 1e-6f ? std::clamp((value - a) / (b - a), 0.0f, 1.0f) : 0.0f;
            return i;
        }
    }
    t = 0.0f;
    return 0;
}

Float RowWidth(const HeadSculpt &sculpt, const Float cy)
{
    Float t = 0.0f;
    const size_t row = FindSegment(sculpt.rowCy, std::clamp(cy, -1.0f, 1.0f), t);
    return sculpt.rowWidth[row] + (sculpt.rowWidth[row + 1] - sculpt.rowWidth[row]) * t;
}

Float FrontDepth(const HeadSculpt &sculpt, const Float cx, const Float cy)
{
    Float row_t = 0.0f;
    Float column_t = 0.0f;
    const size_t row = FindSegment(sculpt.rowCy, std::clamp(cy, -1.0f, 1.0f), row_t);
    const size_t column = FindSegment(sculpt.columnCx, std::min(std::fabs(cx), 1.0f), column_t);
    auto at = [&sculpt, column, column_t](const size_t r)
    {
        return sculpt.depth[r][column] +
               (sculpt.depth[r][column + 1] - sculpt.depth[r][column]) * column_t;
    };
    return at(row) + (at(row + 1) - at(row)) * row_t;
}

// Maps a point on the [-1, 1] cube around the head to the sculpted head surface.
HeadPoint MakeHeadPoint(const BodyMetrics &metrics, const HeadSculpt &sculpt, const FVec3 &cube)
{
    HeadPoint point;
    point.cube = cube;
    const FVec3 rounded = Lerp(cube, math::GetNormalized(cube), HEAD_ROUNDNESS);
    point.base = metrics.headCenter + rounded * metrics.headHalfExtents;

    // The face side takes the full jaw and cheek width, the back of the skull only half of it.
    const Float frontness = 0.5f + 0.25f * (std::clamp(cube.z, -1.0f, 1.0f) + 1.0f);
    const Float width = 1.0f + (RowWidth(sculpt, cube.y) - 1.0f) * frontness;
    FVec3 local = rounded;
    local.x *= width;
    point.front = cube.z > 0.999f;
    if (point.front)
    {
        local.z += FrontDepth(sculpt, cube.x, cube.y);
        point.faceUv = GetFaceUV(0.5f + 0.5f * cube.x * width, 0.5f - 0.5f * cube.y);
    }
    point.position = metrics.headCenter + local * metrics.headHalfExtents;
    return point;
}

// A point on the sculpted face (cx, cy in cube face coordinates), pushed forward by push metres.
FVec3 FaceSurface(const BuildContext &context, const Float cx, const Float cy, const Float push)
{
    return MakeHeadPoint(context.metrics, context.sculpt, FVec3(cx, cy, 1.0f)).position +
           FVec3(0.0f, 0.0f, push);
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

void AddTorso(BuildContext &context)
{
    const auto &config = context.config;
    const auto &m = context.metrics;
    const Float s = m.scale;

    LimbDescription torso;
    torso.axis = LimbAxis::Y;
    torso.sides = TORSO_SIDES;
    torso.angleOffset = PI / TORSO_SIDES;
    torso.capStart = true;
    const Float front = PI * 0.5f;
    const Float back = PI * 1.5f;
    auto shape = [&torso](auto function)
    { return ShapeSides(torso.sides, torso.angleOffset, function); };
    // Buttocks, a slight belly, pectorals and shoulder blades, traps on the shoulder line.
    const auto hips_shape = [&](const Float a) { return 1.0f + AngleBump(a, back, 0.9f, 0.12f); };
    const auto waist_shape = [&](const Float a)
    { return 0.97f + AngleBump(a, front, 0.7f, 0.05f) + AngleBump(a, back, 0.6f, 0.02f); };
    const auto chest_shape = [&](const Float a)
    {
        return 1.0f + AngleBump(a, front - 0.55f, 0.6f, 0.07f) +
               AngleBump(a, front + 0.55f, 0.6f, 0.07f) + AngleBump(a, back - 0.7f, 0.6f, 0.05f) +
               AngleBump(a, back + 0.7f, 0.6f, 0.05f);
    };
    const auto shoulder_shape = [&](const Float a)
    {
        return 0.97f + AngleBump(a, 0.0f, 0.8f, 0.08f) + AngleBump(a, PI, 0.8f, 0.08f) +
               AngleBump(a, back, 0.7f, 0.04f);
    };
    torso.stations = {
        {FVec3(0.0f, m.crotchHeight, 0.0f), m.hipHalfWidth * 0.72f, m.chestHalfDepth * 0.75f,
         RigidSkin(JointId::HIPS)},
        {FVec3(0.0f, 0.92f * s, 0.0f), m.hipHalfWidth, m.chestHalfDepth * 0.95f,
         RigidSkin(JointId::HIPS), shape(hips_shape)},
        {FVec3(0.0f, m.waistHeight, 0.0f), m.waistHalfWidth, m.chestHalfDepth * 0.9f,
         BlendSkin(JointId::HIPS, JointId::SPINE, 0.5f), shape(waist_shape)},
        {FVec3(0.0f, 1.12f * s, 0.01f * s), m.waistHalfWidth * 1.05f, m.chestHalfDepth * 0.95f,
         RigidSkin(JointId::SPINE)},
        {FVec3(0.0f, 1.24f * s, 0.01f * s), m.chestHalfWidth, m.chestHalfDepth,
         RigidSkin(JointId::CHEST), shape(chest_shape)},
        {FVec3(0.0f, m.shoulderTopHeight, 0.0f), m.chestHalfWidth * 0.9f, m.chestHalfDepth * 0.8f,
         RigidSkin(JointId::CHEST), shape(shoulder_shape)},
        {FVec3(0.0f, m.neckBaseHeight, 0.0f), m.neckRadius * 1.5f, m.neckRadius * 1.4f,
         BlendSkin(JointId::CHEST, JointId::NECK, 0.5f)},
    };

    const Bool has_top = config.top != TopStyle::NONE;
    const ColorSlot lower_slot =
        config.bottom == BottomStyle::UNDERWEAR ? ColorSlot::SKIN : ColorSlot::BOTTOM;
    const ColorSlot hips_slot = config.bottom == BottomStyle::SKIRT ? ColorSlot::BOTTOM : lower_slot;
    const ColorSlot top_slot = has_top ? ColorSlot::TOP : ColorSlot::SKIN;
    const ColorSlot neck_slot = (has_top && config.top != TopStyle::TANKTOP) ? ColorSlot::TOP
                                                                             : ColorSlot::SKIN;
    torso.bandSlots = {
        ColorSlot::BOTTOM, has_top ? ColorSlot::TOP : hips_slot, top_slot, top_slot, top_slot,
        neck_slot
    };
    if (config.top == TopStyle::LONGSLEEVE)
    {
        torso.bandSlots[3] = ColorSlot::TOP_SECONDARY;
    }
    torso.bandInflate = std::vector<Float>(torso.bandSlots.size(), 1.0f);

    if (config.top == TopStyle::JACKET)
    {
        torso.slotOverride = [](size_t band, UInt32 side, ColorSlot slot)
        {
            if (band >= 1 && band <= 4 && side == TORSO_SIDES / 4 - 1)
            {
                return ColorSlot::TOP_SECONDARY;
            }
            return slot;
        };
    }
    AddLimb(context.mesh, torso);

    if (config.top == TopStyle::TSHIRT || config.top == TopStyle::LONGSLEEVE ||
        config.top == TopStyle::JACKET)
    {
        TubeDescription collar;
        collar.sides = 8;
        collar.angleOffset = PI / 8.0f;
        collar.rings = {
            MakeRingY(FVec3(0.0f, m.neckBaseHeight - 0.02f * s, 0.0f), m.neckRadius * 1.75f,
                      m.neckRadius * 1.6f, BlendSkin(JointId::CHEST, JointId::NECK, 0.3f)),
            MakeRingY(FVec3(0.0f, m.neckBaseHeight + 0.01f * s, 0.0f), m.neckRadius * 1.4f,
                      m.neckRadius * 1.3f, BlendSkin(JointId::CHEST, JointId::NECK, 0.6f))
        };
        collar.bandSlots = {
            config.top == TopStyle::JACKET ? ColorSlot::TOP : ColorSlot::TOP_SECONDARY
        };
        collar.capEnd = false;
        AddTube(context.mesh, collar);
    }

    if (config.top == TopStyle::HOODIE)
    {
        CubeSphereDescription hood;
        hood.center = FVec3(0.0f, m.neckBaseHeight + 0.02f * s, -m.chestHalfDepth * 0.75f);
        hood.axisX = FVec3(0.12f * s * m.build, 0.0f, 0.0f);
        hood.axisY = FVec3(0.0f, 0.06f * s, 0.0f);
        hood.axisZ = FVec3(0.0f, 0.0f, 0.07f * s);
        hood.subdivisions = 2;
        hood.roundness = 0.7f;
        hood.slot = ColorSlot::TOP;
        hood.skin = BlendSkin(JointId::CHEST, JointId::NECK, 0.3f);
        AddCubeSphere(context.mesh, hood);

        AddBox(
            context.mesh,
            FVec3(0.0f, m.waistHeight + 0.03f * s, m.chestHalfDepth * 0.93f + 0.008f * s),
            FVec3(0.09f * s * m.build, 0.045f * s, 0.01f * s), ColorSlot::TOP_SECONDARY,
            BlendSkin(JointId::HIPS, JointId::SPINE, 0.5f)
        );
        for (const Float side : {1.0f, -1.0f})
        {
            AddBox(
                context.mesh,
                FVec3(side * 0.03f * s, m.shoulderTopHeight - 0.08f * s,
                      m.chestHalfDepth * 0.95f + 0.006f * s),
                FVec3(0.005f * s, 0.06f * s, 0.005f * s), ColorSlot::TOP_SECONDARY,
                RigidSkin(JointId::CHEST)
            );
        }
    }

    if (config.bottom == BottomStyle::SKIRT)
    {
        TubeDescription skirt;
        skirt.sides = 10;
        skirt.doubleSided = true;
        skirt.rings = {
            MakeRingY(FVec3(0.0f, m.waistHeight, 0.0f), m.waistHalfWidth * 1.06f,
                      m.chestHalfDepth * 0.97f, RigidSkin(JointId::HIPS)),
            MakeRingY(FVec3(0.0f, 0.9f * s, 0.0f), m.hipHalfWidth * 1.15f,
                      m.chestHalfDepth * 1.15f, RigidSkin(JointId::HIPS)),
            MakeRingY(FVec3(0.0f, 0.62f * s, 0.0f), m.hipHalfWidth * 1.55f,
                      m.chestHalfDepth * 1.6f, RigidSkin(JointId::HIPS))
        };
        skirt.bandSlots = {ColorSlot::BOTTOM, ColorSlot::BOTTOM};
        AddTube(context.mesh, skirt);
    }
}

void AddArms(BuildContext &context)
{
    const auto &config = context.config;
    const auto &m = context.metrics;
    const Float s = m.scale;

    const Bool short_sleeves = config.top == TopStyle::TSHIRT;
    const Bool long_sleeves = config.top == TopStyle::LONGSLEEVE ||
                              config.top == TopStyle::HOODIE || config.top == TopStyle::JACKET;

    for (const Float side : {1.0f, -1.0f})
    {
        const Bool left = side > 0.0f;
        const JointId shoulder = left ? JointId::LEFT_SHOULDER : JointId::RIGHT_SHOULDER;
        const JointId upper = left ? JointId::LEFT_UPPER_ARM : JointId::RIGHT_UPPER_ARM;
        const JointId lower = left ? JointId::LEFT_LOWER_ARM : JointId::RIGHT_LOWER_ARM;
        const JointId hand = left ? JointId::LEFT_HAND : JointId::RIGHT_HAND;
        const FVec3 upper_position = JointPosition(context, upper);
        const FVec3 lower_position = JointPosition(context, lower);
        const FVec3 hand_position = JointPosition(context, hand);

        LimbDescription arm;
        arm.axis = LimbAxis::X;
        arm.sides = 6;
        arm.angleOffset = PI / 6.0f;
        // Ring angle 0 points up, PI / 2 to the front: deltoid on top, biceps and triceps.
        auto arm_shape = [&arm](auto function)
        { return ShapeSides(arm.sides, arm.angleOffset, function); };
        const auto deltoid = [](const Float a) { return 1.0f + AngleBump(a, 0.0f, 1.2f, 0.1f); };
        const auto biceps = [](const Float a)
        {
            return 1.0f + AngleBump(a, PI * 0.5f, 1.1f, 0.1f) +
                   AngleBump(a, PI * 1.5f, 1.1f, 0.06f);
        };
        const auto forearm = [](const Float a) { return 1.0f + AngleBump(a, 0.0f, 1.2f, 0.08f); };
        arm.stations = {
            {FVec3(side * (m.chestHalfWidth - 0.05f * s), upper_position.y, 0.0f),
             m.upperArmRadius * 1.2f, m.upperArmRadius * 1.2f, BlendSkin(shoulder, upper, 0.3f)},
            {upper_position, m.upperArmRadius * 1.1f, m.upperArmRadius * 1.1f, RigidSkin(upper),
             arm_shape(deltoid)},
            {Lerp(upper_position, lower_position, 0.45f), m.upperArmRadius, m.upperArmRadius,
             RigidSkin(upper), arm_shape(biceps)},
            {lower_position, m.lowerArmRadius * 1.05f, m.lowerArmRadius * 1.05f,
             BlendSkin(upper, lower, 0.5f), arm_shape(forearm)},
            {Lerp(lower_position, hand_position, 0.85f), m.lowerArmRadius * 0.85f,
             m.lowerArmRadius * 0.85f, RigidSkin(lower)},
            {hand_position, m.lowerArmRadius * 0.78f, m.lowerArmRadius * 0.78f,
             BlendSkin(lower, hand, 0.3f)},
        };
        arm.bandSlots = std::vector<ColorSlot>(5, ColorSlot::SKIN);
        arm.bandInflate = std::vector<Float>(5, 1.0f);
        if (short_sleeves)
        {
            arm.bandSlots[0] = arm.bandSlots[1] = ColorSlot::TOP;
            arm.bandInflate[0] = arm.bandInflate[1] = 1.15f;
        }
        if (long_sleeves)
        {
            for (size_t band = 0; band < 5; ++band)
            {
                arm.bandSlots[band] = ColorSlot::TOP;
                arm.bandInflate[band] = 1.12f;
            }
            if (config.top == TopStyle::HOODIE)
            {
                arm.bandSlots[4] = ColorSlot::TOP_SECONDARY;
                arm.bandInflate[4] = 1.2f;
            }
        }
        if (config.top == TopStyle::TANKTOP)
        {
            arm.bandSlots[0] = ColorSlot::TOP;
        }
        AddLimb(context.mesh, arm);

        const FVec3 palm_center = hand_position + FVec3(side * 0.065f * s, 0.0f, 0.0f);
        CubeSphereDescription palm;
        palm.center = palm_center;
        palm.axisX = FVec3(0.065f * s, 0.0f, 0.0f);
        palm.axisY = FVec3(0.0f, 0.03f * s * std::sqrt(m.build), 0.0f);
        palm.axisZ = FVec3(0.0f, 0.0f, 0.045f * s * std::sqrt(m.build));
        palm.subdivisions = 2;
        palm.roundness = 0.35f;
        palm.slot = ColorSlot::SKIN;
        palm.skin = RigidSkin(hand);
        AddCubeSphere(context.mesh, palm);
        AddBox(
            context.mesh, hand_position + FVec3(side * 0.03f * s, 0.0f, 0.05f * s),
            FVec3(0.022f * s, 0.014f * s, 0.016f * s), ColorSlot::SKIN, RigidSkin(hand)
        );

        if (left && config.accessories.watch)
        {
            TubeDescription watch;
            watch.sides = 6;
            watch.angleOffset = PI / 6.0f;
            const FVec3 wrist = Lerp(lower_position, hand_position, 0.88f);
            const Float radius = m.lowerArmRadius * (long_sleeves ? 1.15f : 0.98f);
            watch.rings = {
                MakeRingX(wrist - FVec3(0.012f * s, 0.0f, 0.0f), radius, radius, RigidSkin(lower)),
                MakeRingX(wrist + FVec3(0.012f * s, 0.0f, 0.0f), radius, radius, RigidSkin(lower))
            };
            watch.bandSlots = {ColorSlot::LEATHER};
            AddTube(context.mesh, watch);
            AddBox(
                context.mesh, wrist + FVec3(0.0f, radius + 0.004f * s, 0.0f),
                FVec3(0.014f * s, 0.006f * s, 0.014f * s), ColorSlot::GOLD, RigidSkin(lower)
            );
        }
    }
}

void AddLegs(BuildContext &context)
{
    const auto &config = context.config;
    const auto &m = context.metrics;
    const Float s = m.scale;

    for (const Float side : {1.0f, -1.0f})
    {
        const Bool left = side > 0.0f;
        const JointId upper = left ? JointId::LEFT_UPPER_LEG : JointId::RIGHT_UPPER_LEG;
        const JointId lower = left ? JointId::LEFT_LOWER_LEG : JointId::RIGHT_LOWER_LEG;
        const JointId foot = left ? JointId::LEFT_FOOT : JointId::RIGHT_FOOT;
        const JointId toes = left ? JointId::LEFT_TOES : JointId::RIGHT_TOES;
        const FVec3 upper_position = JointPosition(context, upper);
        const FVec3 lower_position = JointPosition(context, lower);
        const FVec3 foot_position = JointPosition(context, foot);

        LimbDescription leg;
        leg.axis = LimbAxis::Y;
        leg.sides = 6;
        leg.angleOffset = PI / 6.0f;
        // Ring angle PI / 2 is the front: thigh muscle, kneecap and calf.
        auto leg_shape = [&leg](auto function)
        { return ShapeSides(leg.sides, leg.angleOffset, function); };
        const auto thigh = [](const Float a)
        { return 1.0f + AngleBump(a, PI * 0.5f, 1.2f, 0.07f); };
        const auto knee = [](const Float a)
        { return 1.0f + AngleBump(a, PI * 0.5f, 0.9f, 0.08f); };
        const auto calf = [](const Float a)
        { return 1.0f + AngleBump(a, PI * 1.5f, 1.3f, 0.16f); };
        leg.stations = {
            {upper_position + FVec3(0.0f, 0.03f * s, 0.0f), m.upperLegRadius * 1.08f,
             m.upperLegRadius * 1.08f, BlendSkin(JointId::HIPS, upper, 0.5f)},
            {upper_position, m.upperLegRadius * 1.05f, m.upperLegRadius * 1.05f, RigidSkin(upper)},
            {Lerp(upper_position, lower_position, 0.4f), m.upperLegRadius, m.upperLegRadius,
             RigidSkin(upper), leg_shape(thigh)},
            {lower_position, m.lowerLegRadius * 1.05f, m.lowerLegRadius * 1.05f,
             BlendSkin(upper, lower, 0.5f), leg_shape(knee)},
            {Lerp(lower_position, foot_position, 0.4f), m.lowerLegRadius, m.lowerLegRadius,
             RigidSkin(lower), leg_shape(calf)},
            {foot_position, m.lowerLegRadius * 0.72f, m.lowerLegRadius * 0.72f,
             BlendSkin(lower, foot, 0.3f)},
        };
        leg.bandSlots = std::vector<ColorSlot>(5, ColorSlot::SKIN);
        leg.bandInflate = std::vector<Float>(5, 1.0f);
        switch (config.bottom)
        {
        case BottomStyle::PANTS:
            for (size_t band = 0; band < 5; ++band)
            {
                leg.bandSlots[band] = ColorSlot::BOTTOM;
                leg.bandInflate[band] = 1.06f;
            }
            leg.bandInflate[4] = 1.12f;
            break;
        case BottomStyle::SHORTS:
            leg.bandSlots[0] = leg.bandSlots[1] = ColorSlot::BOTTOM;
            leg.bandInflate[0] = leg.bandInflate[1] = 1.1f;
            break;
        case BottomStyle::UNDERWEAR:
            leg.bandSlots[0] = ColorSlot::BOTTOM;
            leg.bandInflate[0] = 1.03f;
            break;
        default:
            break;
        }
        if (config.shoes == ShoeStyle::BOOTS)
        {
            leg.bandSlots[4] = ColorSlot::SHOE;
            leg.bandInflate[4] = 1.22f;
        }
        AddLimb(context.mesh, leg);

        const Bool shod = config.shoes != ShoeStyle::BAREFOOT;
        const Float foot_scale = shod ? 1.1f : 1.0f;
        CubeSphereDescription foot_shape;
        foot_shape.center = FVec3(foot_position.x, 0.05f * s, 0.035f * s);
        foot_shape.axisX = FVec3(0.048f * s * foot_scale * std::sqrt(m.build), 0.0f, 0.0f);
        foot_shape.axisY = FVec3(0.0f, 0.045f * s * foot_scale, 0.0f);
        foot_shape.axisZ = FVec3(0.0f, 0.0f, 0.1f * s * foot_scale);
        foot_shape.subdivisions = 2;
        foot_shape.roundness = 0.25f;
        foot_shape.slot = shod ? ColorSlot::SHOE : ColorSlot::SKIN;
        const Float toes_threshold = 0.06f * s;
        foot_shape.skinAt = [foot, toes, toes_threshold](const FVec3 &position)
        { return position.z > toes_threshold ? RigidSkin(toes) : RigidSkin(foot); };
        AddCubeSphere(context.mesh, foot_shape);

        if (shod)
        {
            CubeSphereDescription sole;
            sole.center = FVec3(foot_position.x, 0.012f * s, 0.035f * s);
            sole.axisX = FVec3(0.054f * s * std::sqrt(m.build), 0.0f, 0.0f);
            sole.axisY = FVec3(0.0f, 0.012f * s, 0.0f);
            sole.axisZ = FVec3(0.0f, 0.0f, 0.114f * s);
            sole.subdivisions = 2;
            sole.slot = config.shoes == ShoeStyle::BOOTS ? ColorSlot::DARK : ColorSlot::SOLE;
            sole.skinAt = foot_shape.skinAt;
            AddCubeSphere(context.mesh, sole);
        }
    }
}

void AddSculptedHead(BuildContext &context)
{
    const auto &m = context.metrics;
    const auto &sculpt = context.sculpt;
    const SkinWeights skin = RigidSkin(JointId::HEAD);
    const FVec2 skin_uv = GetSlotUV(ColorSlot::SKIN);

    // One ring around the head per row: across the face on the cube's front, then down the
    // right side, across the back and up the left side.
    std::vector<FVec2> ring_xz;
    for (Int32 i = static_cast<Int32>(HEAD_COLUMNS) - 1; i > 0; --i)
    {
        ring_xz.push_back(FVec2{-sculpt.columnCx[static_cast<size_t>(i)], 1.0f});
    }
    for (size_t i = 0; i < HEAD_COLUMNS; ++i)
    {
        ring_xz.push_back(FVec2{sculpt.columnCx[i], 1.0f});
    }
    const FVec2 around[] = {
        {1.0f, 0.45f},  {1.0f, -0.35f},  {1.0f, -1.0f},  {0.5f, -1.0f}, {0.0f, -1.0f},
        {-0.5f, -1.0f}, {-1.0f, -1.0f}, {-1.0f, -0.35f}, {-1.0f, 0.45f}
    };
    ring_xz.insert(ring_xz.end(), std::begin(around), std::end(around));
    const size_t ring_size = ring_xz.size();

    auto add_triangle = [&](const HeadPoint &a, const HeadPoint &b, const HeadPoint &c)
    {
        // Winding comes from the smooth base surface, so deep sculpting never flips a face.
        FVec3 facing = math::GetCrossProduct(b.base - a.base, c.base - a.base);
        const FVec3 centroid = (a.base + b.base + c.base) / 3.0f;
        if (math::GetDotProduct(facing, centroid - m.headCenter) < 0.0f)
        {
            facing = -facing;
        }
        const Bool face_mapped = a.front && b.front && c.front;
        SurfacePoint points[3];
        const HeadPoint *sources[3] = {&a, &b, &c};
        for (size_t i = 0; i < 3; ++i)
        {
            points[i].position = sources[i]->position;
            points[i].uv = face_mapped ? sources[i]->faceUv : skin_uv;
            points[i].skin = skin;
        }
        AddTriangleFacing(context.mesh, points[0], points[1], points[2], facing);
    };
    auto add_quad = [&](const HeadPoint &a, const HeadPoint &b, const HeadPoint &c,
                        const HeadPoint &d)
    {
        // Mirror the diagonal on the left half so the faceted face is symmetric.
        if (a.cube.x + b.cube.x + c.cube.x + d.cube.x < 0.0f)
        {
            add_triangle(a, b, d);
            add_triangle(b, c, d);
            return;
        }
        add_triangle(a, b, c);
        add_triangle(a, c, d);
    };

    std::vector<std::vector<HeadPoint>> rings(HEAD_ROWS);
    for (size_t row = 0; row < HEAD_ROWS; ++row)
    {
        for (const FVec2 &xz : ring_xz)
        {
            rings[row].push_back(MakeHeadPoint(m, sculpt, FVec3(xz.x, sculpt.rowCy[row], xz.y)));
        }
    }
    for (size_t row = 0; row + 1 < HEAD_ROWS; ++row)
    {
        for (size_t k = 0; k < ring_size; ++k)
        {
            const size_t next = (k + 1) % ring_size;
            add_quad(rings[row][k], rings[row][next], rings[row + 1][next], rings[row + 1][k]);
        }
    }

    // Crown and underside: an inner ring and a fan on the cube's top and bottom faces.
    for (const Float cap_y : {1.0f, -1.0f})
    {
        const auto &edge = cap_y > 0.0f ? rings.front() : rings.back();
        std::vector<HeadPoint> inner;
        for (const FVec2 &xz : ring_xz)
        {
            inner.push_back(MakeHeadPoint(m, sculpt, FVec3(xz.x * 0.5f, cap_y, xz.y * 0.5f)));
        }
        const HeadPoint center = MakeHeadPoint(m, sculpt, FVec3(0.0f, cap_y, 0.0f));
        for (size_t k = 0; k < ring_size; ++k)
        {
            const size_t next = (k + 1) % ring_size;
            add_quad(edge[k], edge[next], inner[next], inner[k]);
            add_triangle(inner[k], inner[next], center);
        }
    }
}

void AddHead(BuildContext &context)
{
    const auto &m = context.metrics;
    const Float s = m.scale;

    TubeDescription neck;
    neck.sides = 6;
    neck.rings = {
        MakeRingY(FVec3(0.0f, m.neckBaseHeight - 0.03f * s, 0.0f), m.neckRadius, m.neckRadius * 0.95f,
                  BlendSkin(JointId::CHEST, JointId::NECK, 0.5f)),
        MakeRingY(m.headCenter - FVec3(0.0f, m.headHalfExtents.y * 0.4f, 0.0f), m.neckRadius * 0.95f,
                  m.neckRadius * 0.9f, BlendSkin(JointId::NECK, JointId::HEAD, 0.5f))
    };
    neck.bandSlots = {ColorSlot::SKIN};
    AddTube(context.mesh, neck);

    AddSculptedHead(context);

    for (const Float side : {1.0f, -1.0f})
    {
        AddBox(
            context.mesh,
            m.headCenter + FVec3(side * m.headHalfExtents.x * 0.98f, -0.01f * s, -0.005f * s),
            FVec3(0.016f * s * m.headScale, 0.032f * s * m.headScale, 0.024f * s * m.headScale),
            ColorSlot::SKIN, RigidSkin(JointId::HEAD)
        );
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
    case HairStyle::BALD:
        context.hairScale = 1.0f;
        break;
    case HairStyle::BUZZ:
        context.hairScale = 1.04f;
        add_shell(FVec3(1.04f, 1.04f, 1.04f), FVec3::Zero(),
                  [](const FVec3 &c)
                  {
                      if (c.z > 0.99f)
                      {
                          return c.y > 0.6f;
                      }
                      return c.y > -0.1f + 0.4f * std::max(c.z, 0.0f);
                  });
        break;
    case HairStyle::SHORT:
        context.hairScale = 1.09f;
        add_shell(FVec3(1.08f, 1.09f, 1.08f), FVec3(0.0f, 0.005f * s, 0.0f), short_cut);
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

void AddFacialHair(BuildContext &context)
{
    const auto &config = context.config;
    const auto &m = context.metrics;
    const Float s = m.scale * m.headScale;
    const SkinWeights head = RigidSkin(JointId::HEAD);

    const auto &rows = context.sculpt.rowCy;
    const auto add_mustache = [&]()
    {
        const Float y = rows[5] + (rows[6] - rows[5]) * 0.4f;
        const FVec3 center = FaceSurface(context, 0.0f, y, 0.004f * s);
        const FVec3 side = FaceSurface(context, 0.32f, y, 0.006f * s);
        AddOrientedBox(
            context.mesh, FVec3(center.x, center.y, (center.z + side.z) * 0.5f),
            FVec3(0.04f * s, 0.0f, 0.0f), FVec3(0.0f, 0.01f * s, 0.0f),
            FVec3(0.0f, 0.0f, (center.z - side.z) * 0.5f + 0.008f * s), ColorSlot::HAIR, head
        );
    };

    switch (config.facialHair)
    {
    case FacialHairStyle::NONE:
        break;
    case FacialHairStyle::MUSTACHE:
        add_mustache();
        break;
    case FacialHairStyle::GOATEE:
        add_mustache();
        AddBox(
            context.mesh, FaceSurface(context, 0.0f, rows[8], 0.006f * s),
            FVec3(0.025f * s, 0.03f * s, 0.014f * s), ColorSlot::HAIR, head
        );
        break;
    case FacialHairStyle::BEARD:
    {
        add_mustache();
        CubeSphereDescription beard = HeadShell(m, FVec3(1.06f, 1.06f, 1.07f), ColorSlot::HAIR);
        beard.include = [](const FVec3 &c)
        {
            if (c.z > 0.99f)
            {
                return c.y < -0.5f || (c.y < 0.0f && std::fabs(c.x) > 0.5f);
            }
            if (c.y < -0.99f)
            {
                return c.z > -0.5f;
            }
            return c.y < 0.0f && c.z > -0.5f;
        };
        AddCubeSphere(context.mesh, beard);
        break;
    }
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
            ring(base_y - 0.012f * s, radius_x * 1.1f, radius_z * 1.1f),
            ring(base_y + 0.035f * s, radius_x * 1.08f, radius_z * 1.08f)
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
            ring(base_y - 0.02f * s, radius_x * 1.06f, radius_z * 1.06f),
            ring(base_y + 0.015f * s, radius_x * 1.05f, radius_z * 1.05f)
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
    const Float half_width = 0.034f * s;
    const Float half_height = 0.024f * s;
    const Float bar = 0.004f * s;
    const ColorSlot frame = ColorSlot::ACCESSORY;

    FVec3 centers[2];
    for (UInt32 i = 0; i < 2; ++i)
    {
        const Float side = i == 0 ? 1.0f : -1.0f;
        const auto &sculpt = context.sculpt;
        const Float eye_cx = side * sculpt.columnCx[2];
        FVec3 center = FaceSurface(context, eye_cx, sculpt.rowCy[3], 0.0f);
        // Rest the lenses in front of the brow ridge and the bridge of the nose.
        const Float front = std::max(
            {center.z, FaceSurface(context, eye_cx, sculpt.rowCy[2], 0.0f).z,
             FaceSurface(context, 0.0f, sculpt.rowCy[3], 0.0f).z,
             FaceSurface(context, side * sculpt.columnCx[1], sculpt.rowCy[3], 0.0f).z}
        );
        center.z = front + 0.01f * s;
        centers[i] = center;
        AddBox(context.mesh, center + FVec3(0.0f, half_height, 0.0f), FVec3(half_width + bar, bar, bar), frame, head);
        AddBox(context.mesh, center - FVec3(0.0f, half_height, 0.0f), FVec3(half_width + bar, bar, bar), frame, head);
        AddBox(context.mesh, center + FVec3(half_width, 0.0f, 0.0f), FVec3(bar, half_height, bar), frame, head);
        AddBox(context.mesh, center - FVec3(half_width, 0.0f, 0.0f), FVec3(bar, half_height, bar), frame, head);
        if (sun)
        {
            AddBox(context.mesh, center, FVec3(half_width, half_height, bar * 0.5f), ColorSlot::LENS, head);
        }
        const Float temple_x = side * (m.headHalfExtents.x + 0.006f * m.scale);
        const Float front_z = center.z;
        const Float back_z = m.headCenter.z - m.headHalfExtents.z * 0.1f;
        AddBox(
            context.mesh,
            FVec3(temple_x, center.y + half_height * 0.6f, (front_z + back_z) * 0.5f),
            FVec3(bar * 0.8f, bar * 0.8f, (front_z - back_z) * 0.5f), frame, head
        );
        AddBox(
            context.mesh,
            FVec3((center.x + side * half_width + temple_x) * 0.5f, center.y + half_height * 0.6f,
                  front_z - 0.002f * s),
            FVec3(std::fabs(temple_x - center.x - side * half_width) * 0.5f + bar, bar * 0.8f, bar * 0.8f),
            frame, head
        );
    }
    const FVec3 bridge = (centers[0] + centers[1]) * 0.5f + FVec3(0.0f, half_height * 0.4f, 0.006f * s);
    AddBox(context.mesh, bridge, FVec3(std::fabs(centers[0].x) - half_width, bar * 0.8f, bar), frame, head);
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

    if (config.accessories.belt && config.bottom != BottomStyle::SKIRT)
    {
        TubeDescription belt;
        belt.sides = TORSO_SIDES;
        belt.angleOffset = PI / TORSO_SIDES;
        const Float y = m.waistHeight - 0.02f * s;
        belt.rings = {
            MakeRingY(FVec3(0.0f, y - 0.018f * s, 0.0f), m.hipHalfWidth * 1.03f,
                      m.chestHalfDepth * 0.99f, RigidSkin(JointId::HIPS)),
            MakeRingY(FVec3(0.0f, y + 0.018f * s, 0.0f), m.waistHalfWidth * 1.07f,
                      m.chestHalfDepth * 0.98f, RigidSkin(JointId::HIPS))
        };
        belt.bandSlots = {ColorSlot::LEATHER};
        AddTube(context.mesh, belt);
        AddBox(
            context.mesh, FVec3(0.0f, y, m.chestHalfDepth * 1.0f + 0.006f * s),
            FVec3(0.025f * s, 0.02f * s, 0.006f * s), ColorSlot::GOLD, RigidSkin(JointId::HIPS)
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
    BuildContext context{config,         character.skeleton, character.skeleton.metrics,
                         character.mesh, face,               CreateHeadSculpt(face)};

    AddTorso(context);
    AddArms(context);
    AddLegs(context);
    AddHead(context);
    AddHair(context);
    AddFacialHair(context);
    AddHat(context);
    AddAccessories(context);
    return character;
}
