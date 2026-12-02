#include "hair_builder.h"
#include "mesh_builder_utils.h"
#include "math/evogine_math.h"

#include "compiled/warning_off.h"
#include <algorithm>
#include <cmath>
#include "compiled/warning_on.h"

namespace
{
constexpr Float PI = 3.14159265358979f;
constexpr Float DEGREES = PI / 180.0f;
// The cap is a grid of columns around the head (azimuth) and rows from the crown down to the
// hairline (polar angle).
constexpr Int32 CAP_COLUMNS = 18;
constexpr Int32 CAP_ROWS = 5;
constexpr Int32 CURTAIN_COLUMNS = 10;
constexpr Int32 CURTAIN_ROWS = 4;
// The hairline is searched down to this polar angle (from straight up).
constexpr Float MAX_POLAR = 155.0f * DEGREES;
constexpr Float POLAR_STEP = 3.0f * DEGREES;

Float SmoothStep(const Float edge0, const Float edge1, const Float x)
{
    const Float t = std::clamp((x - edge0) / (edge1 - edge0), 0.0f, 1.0f);
    return t * t * (3.0f - 2.0f * t);
}

Float Mix(const Float a, const Float b, const Float t)
{
    return a + (b - a) * t;
}

struct RayHit
{
    Float distance = -1.0f;
    size_t triangle = 0;
    Float u = 0.0f; // barycentric coordinates of the hit
    Float v = 0.0f;
};

// The farthest triangle a ray crosses (the outer surface, seen from inside); a negative
// distance when it crosses none.
RayHit FarthestRayHit(const std::vector<SurfaceTriangle> &triangles, const FVec3 &origin,
                      const FVec3 &direction)
{
    RayHit best;
    for (size_t index = 0; index < triangles.size(); ++index)
    {
        const SurfaceTriangle &triangle = triangles[index];
        const FVec3 edge1 = triangle[1] - triangle[0];
        const FVec3 edge2 = triangle[2] - triangle[0];
        const FVec3 p = math::GetCrossProduct(direction, edge2);
        const Float determinant = math::GetDotProduct(edge1, p);
        if (std::fabs(determinant) < 1e-12f)
        {
            continue;
        }
        const Float inverse = 1.0f / determinant;
        const FVec3 s = origin - triangle[0];
        const Float u = math::GetDotProduct(s, p) * inverse;
        if (u < 0.0f || u > 1.0f)
        {
            continue;
        }
        const FVec3 q = math::GetCrossProduct(s, edge1);
        const Float v = math::GetDotProduct(direction, q) * inverse;
        if (v < 0.0f || u + v > 1.0f)
        {
            continue;
        }
        const Float distance = math::GetDotProduct(edge2, q) * inverse;
        if (distance > best.distance)
        {
            best = RayHit{distance, index, u, v};
        }
    }
    return best;
}

Float FarthestHit(const std::vector<SurfaceTriangle> &triangles, const FVec3 &origin,
                  const FVec3 &direction)
{
    return FarthestRayHit(triangles, origin, direction).distance;
}

// A value that changes around the head: keys of (azimuth in degrees from the front, 0..180,
// the same on both sides; value), linear in between.
struct AngleKey
{
    Float angle;
    Float value;
};
using AngleCurve = std::vector<AngleKey>;

Float Evaluate(const AngleCurve &curve, const Float azimuth)
{
    const Float angle = std::fabs(azimuth) / DEGREES;
    if (angle <= curve.front().angle)
    {
        return curve.front().value;
    }
    for (size_t i = 1; i < curve.size(); ++i)
    {
        if (angle <= curve[i].angle)
        {
            const Float t = (angle - curve[i - 1].angle) / (curve[i].angle - curve[i - 1].angle);
            return Mix(curve[i - 1].value, curve[i].value, t);
        }
    }
    return curve.back().value;
}

struct CapStyle
{
    AngleCurve hairline; // height (y) of the hairline around the head
    Float thickness = 0.01f;
    Float crownBoost = 0.0f; // extra thickness at the crown, as a fraction of `thickness`
    Float edgeTaper = 0.6f;  // how much thinner the hair gets towards the hairline
    Float roundness = 0.0f;  // 0 follows the skull, 1 is a ball around it (afro)
    Float curtainFrom = 0.0f; // azimuth (radians) from which hair hangs down; 0 for none
};

struct CurtainStyle
{
    AngleCurve bottom; // height (y) of the ends
    Float thickness = 0.01f;
    Float flare = 0.1f; // how much wider the ends are than the top
};

class HairBuilder final
{
  public:
    HairBuilder(MeshBuilder &mesh, const BodyMetrics &metrics, const HairFit &fit)
        : mesh(mesh), metrics(metrics), fit(fit), slotUV(GetSlotUV(ColorSlot::HAIR))
    {
        unit = std::max(fit.eyes.y - fit.chin.y, 0.03f);
        origin = FVec3(0.0f, fit.eyes.y + 0.3f * unit, metrics.headCenter.z);
    }

    // Eye-to-chin height of the head, the size unit of the hair.
    Float Unit() const
    {
        return unit;
    }

    FVec3 Origin() const
    {
        return origin;
    }

    static FVec3 Direction(const Float azimuth, const Float polar)
    {
        return FVec3(std::sin(polar) * std::sin(azimuth), std::cos(polar),
                     std::sin(polar) * std::cos(azimuth));
    }

    // Distance from the origin (inside the skull) to the head surface; `fallback` when the ray
    // leaves through an opening.
    Float SurfaceDistance(const FVec3 &direction, const Float fallback) const
    {
        const Float distance = FarthestHit(fit.head, origin, direction);
        return distance > 0.0f ? distance : fallback;
    }

    // Distance to the head surface at (azimuth, polar), the largest of a few rays around it, so
    // the hair stays outside bumps of the head (the base character's own hair) between the
    // rays of the hair grid.
    Float EnvelopeDistance(const Float azimuth, const Float polar, const Float spread_azimuth,
                           const Float spread_polar, const Float fallback) const
    {
        Float distance = SurfaceDistance(Direction(azimuth, polar), fallback);
        const Float offsets[4][2] = {{1.0f, 0.0f}, {-1.0f, 0.0f}, {0.0f, 1.0f}, {0.0f, -1.0f}};
        for (const auto &offset : offsets)
        {
            const Float p = std::max(polar + offset[1] * spread_polar, 0.0f);
            const Float d = FarthestHit(
                fit.head, origin, Direction(azimuth + offset[0] * spread_azimuth, p)
            );
            distance = std::max(distance, d);
        }
        return distance;
    }

    // Whether a ray from the origin meets the head in the base character's painted hair.
    Bool IsHairAt(const RayHit &hit) const
    {
        if (hit.distance <= 0.0f || !fit.isHair || hit.triangle >= fit.headUV.size())
        {
            return false;
        }
        const auto &uv = fit.headUV[hit.triangle];
        const Float w = 1.0f - hit.u - hit.v;
        return fit.isHair(FVec2{uv[0].x * w + uv[1].x * hit.u + uv[2].x * hit.v,
                                uv[0].y * w + uv[1].y * hit.u + uv[2].y * hit.v});
    }

    // Polar angle of the hairline at `azimuth`: where the head surface drops below the height
    // y, or, if that is higher, below the base character's own painted hair (so that is
    // always covered).
    Float EdgeAngle(const Float azimuth, const Float y) const
    {
        Float previous_polar = 0.0f;
        Float previous_distance = SurfaceDistance(FVec3(0.0f, 1.0f, 0.0f), unit);
        Float previous_y = origin.y + previous_distance;
        Float height_edge = -1.0f;
        Float hair_edge = 0.0f;
        Int32 misses = 0;
        Bool in_hair = true;
        for (Float polar = POLAR_STEP; polar <= MAX_POLAR; polar += POLAR_STEP)
        {
            const FVec3 direction = Direction(azimuth, polar);
            const RayHit hit = FarthestRayHit(fit.head, origin, direction);
            const Float distance = hit.distance > 0.0f ? hit.distance : previous_distance;
            const Float point_y = origin.y + direction.y * distance;
            if (height_edge < 0.0f && point_y < y)
            {
                const Float t = (previous_y - y) / std::max(previous_y - point_y, 1e-6f);
                height_edge = Mix(previous_polar, polar, std::clamp(t, 0.0f, 1.0f));
            }
            // The painted hair ends at the first two samples in a row that are not hair.
            if (in_hair)
            {
                if (IsHairAt(hit))
                {
                    hair_edge = polar + POLAR_STEP * 0.5f;
                    misses = 0;
                }
                else if (++misses >= 2)
                {
                    in_hair = false;
                }
            }
            if (height_edge >= 0.0f && !in_hair)
            {
                break;
            }
            previous_polar = polar;
            previous_distance = distance;
            previous_y = point_y;
        }
        return std::min(std::max(height_edge < 0.0f ? MAX_POLAR : height_edge, hair_edge),
                        MAX_POLAR);
    }

    SurfacePoint Point(const FVec3 &position, const SkinWeights &skin) const
    {
        SurfacePoint point;
        point.position = position;
        point.uv = slotUV;
        point.skin = skin;
        return point;
    }

    SurfacePoint HeadPoint(const FVec3 &position) const
    {
        return Point(position, RigidSkin(JointId::HEAD));
    }

    // Hair below the head follows the chest, with a blend over the neck.
    SurfacePoint HangingPoint(const FVec3 &position) const
    {
        const Float neck = metrics.neckBaseHeight;
        const Float t = SmoothStep(neck + 0.5f * unit, neck - 0.1f * unit, position.y);
        return Point(position, BlendSkin(JointId::HEAD, JointId::CHEST, t));
    }

    void Quad(const SurfacePoint &a, const SurfacePoint &b, const SurfacePoint &c,
              const SurfacePoint &d, const FVec3 &facing)
    {
        AddTriangleFacing(mesh, a, b, c, facing);
        AddTriangleFacing(mesh, a, c, d, facing);
    }

    // The hair over the skull, from the crown to the hairline, closed against the scalp along
    // the hairline.
    void AddCap(const CapStyle &style)
    {
        struct Column
        {
            Float azimuth = 0.0f;
            Float edge = 0.0f;
            std::array<Float, CAP_ROWS + 1> distance{};
        };
        std::array<Column, CAP_COLUMNS> columns;
        constexpr Float SPREAD_AZIMUTH = PI / CAP_COLUMNS;
        Float crown = SurfaceDistance(FVec3(0.0f, 1.0f, 0.0f), unit);
        for (Int32 j = 0; j < 4; ++j)
        {
            const FVec3 near_crown = Direction(static_cast<Float>(j) * PI * 0.5f, 0.12f);
            crown = std::max(crown, FarthestHit(fit.head, origin, near_crown));
        }
        Float mean = crown;
        Int32 count = 1;
        for (Int32 j = 0; j < CAP_COLUMNS; ++j)
        {
            Column &column = columns[static_cast<size_t>(j)];
            column.azimuth = -PI + 2.0f * PI * (static_cast<Float>(j) + 0.5f) / CAP_COLUMNS;
            column.edge = EdgeAngle(column.azimuth, Evaluate(style.hairline, column.azimuth));
            column.distance[0] = crown;
            const Float spread_polar = column.edge / CAP_ROWS * 0.5f;
            for (Int32 i = 1; i <= CAP_ROWS; ++i)
            {
                const Float polar = column.edge * static_cast<Float>(i) / CAP_ROWS;
                // The last row is at the hairline: nothing below it needs covering.
                const Float spread = i == CAP_ROWS ? 0.0f : spread_polar;
                column.distance[static_cast<size_t>(i)] = EnvelopeDistance(
                    column.azimuth, polar, SPREAD_AZIMUTH, spread,
                    column.distance[static_cast<size_t>(i - 1)]
                );
                mean += column.distance[static_cast<size_t>(i)];
                ++count;
            }
        }
        mean /= static_cast<Float>(count);

        auto position = [&](const Column &column, const Int32 row)
        {
            const Float f = static_cast<Float>(row) / CAP_ROWS;
            const Float surface = column.distance[static_cast<size_t>(row)];
            const Float rounded = std::max(surface, Mix(surface, mean, style.roundness));
            // Where hair hangs down from the cap, the cap keeps its full thickness so it meets
            // the hanging hair.
            const Float hanging =
                style.curtainFrom > 0.0f
                    ? SmoothStep(style.curtainFrom - 0.3f, style.curtainFrom,
                                 std::fabs(column.azimuth))
                    : 0.0f;
            const Float taper = style.edgeTaper * (1.0f - hanging) * SmoothStep(0.5f, 1.0f, f);
            // A little clearance keeps the tips of the base character's own hair inside.
            const Float thickness =
                style.thickness * (1.0f + style.crownBoost * (1.0f - f)) * (1.0f - taper) +
                0.015f * unit;
            const FVec3 direction = Direction(column.azimuth, column.edge * f);
            return origin + direction * (rounded + thickness);
        };
        auto lip = [&](const Column &column)
        {
            return origin + Direction(column.azimuth, column.edge) *
                                (column.distance[CAP_ROWS] - 0.03f * unit);
        };

        const FVec3 apex = origin + FVec3(0.0f, 1.0f, 0.0f) *
                                        (crown + style.thickness * (1.0f + style.crownBoost));
        for (Int32 j = 0; j < CAP_COLUMNS; ++j)
        {
            const Column &a = columns[static_cast<size_t>(j)];
            const Column &b = columns[static_cast<size_t>((j + 1) % CAP_COLUMNS)];
            const FVec3 a1 = position(a, 1);
            const FVec3 b1 = position(b, 1);
            AddTriangleFacing(mesh, HeadPoint(apex), HeadPoint(a1), HeadPoint(b1),
                              (apex + a1 + b1) / 3.0f - origin);
            for (Int32 i = 1; i < CAP_ROWS; ++i)
            {
                const FVec3 p0 = position(a, i);
                const FVec3 p1 = position(a, i + 1);
                const FVec3 p2 = position(b, i + 1);
                const FVec3 p3 = position(b, i);
                Quad(HeadPoint(p0), HeadPoint(p1), HeadPoint(p2), HeadPoint(p3),
                     (p0 + p1 + p2 + p3) / 4.0f - origin);
            }
            const FVec3 e0 = position(a, CAP_ROWS);
            const FVec3 e1 = lip(a);
            const FVec3 e2 = lip(b);
            const FVec3 e3 = position(b, CAP_ROWS);
            Quad(HeadPoint(e0), HeadPoint(e1), HeadPoint(e2), HeadPoint(e3),
                 (e0 + e1 + e2 + e3) / 4.0f - origin);
        }
    }

    // Hair hanging straight down from the hairline of the cap (at azimuths from `from` around
    // the back to -`from`), lying on the neck, shoulders and back where it meets them.
    void AddCurtain(const CapStyle &cap, const CurtainStyle &style)
    {
        const Float from = cap.curtainFrom;
        const Float span = 2.0f * (PI - from);
        std::array<std::array<FVec3, CURTAIN_ROWS + 1>, CURTAIN_COLUMNS + 1> outer{};
        std::array<std::array<FVec3, CURTAIN_ROWS + 1>, CURTAIN_COLUMNS + 1> inner{};
        std::array<FVec3, CURTAIN_COLUMNS + 1> outward{};
        for (Int32 c = 0; c <= CURTAIN_COLUMNS; ++c)
        {
            Float azimuth = from + span * static_cast<Float>(c) / CURTAIN_COLUMNS;
            if (azimuth > PI)
            {
                azimuth -= 2.0f * PI;
            }
            const Float edge = EdgeAngle(azimuth, Evaluate(cap.hairline, azimuth));
            const FVec3 edge_direction = Direction(azimuth, edge);
            // The outside of the cap at its hairline, where the hanging hair starts flush.
            const FVec3 edge_point =
                origin + edge_direction * (EnvelopeDistance(azimuth, edge, PI / CAP_COLUMNS, 0.0f,
                                                            unit) +
                                           cap.thickness);
            const Float edge_depth = edge_point.z - origin.z;
            const Float edge_radius =
                std::sqrt(edge_point.x * edge_point.x + edge_depth * edge_depth);
            const Float top = edge_point.y + 0.1f * unit;
            const Float bottom = std::min(Evaluate(style.bottom, azimuth), top - 0.3f * unit);
            const FVec3 horizontal(std::sin(azimuth), 0.0f, std::cos(azimuth));
            outward[static_cast<size_t>(c)] = horizontal;
            Float radius = 0.0f;
            for (Int32 k = 0; k <= CURTAIN_ROWS; ++k)
            {
                const Float t = static_cast<Float>(k) / CURTAIN_ROWS;
                const Float y = Mix(top, bottom, t);
                // The axis runs down the middle of the head, then of the neck and chest.
                const Float chest_blend =
                    SmoothStep(metrics.neckBaseHeight, metrics.neckBaseHeight - 0.08f, y);
                const FVec3 axis(0.0f, y, Mix(origin.z, metrics.chestCenterZ, chest_blend));
                const Float body = std::max(FarthestHit(fit.head, axis, horizontal),
                                            FarthestHit(fit.body, axis, horizontal));
                // Hanging hair falls straight (flaring a little) and lies on what it meets,
                // but does not jump out over the shoulders.
                const Float flare = k == 0 ? 0.0f : style.flare * unit / CURTAIN_ROWS;
                const Float thickness = style.thickness * (1.0f - 0.45f * t);
                const Float rest = k == 0 ? std::max(body + 0.04f * unit, edge_radius - thickness)
                                          : std::min(body + 0.04f * unit, radius + 0.25f * unit);
                radius = std::max(rest, radius + flare);
                inner[static_cast<size_t>(c)][static_cast<size_t>(k)] = axis + horizontal * radius;
                outer[static_cast<size_t>(c)][static_cast<size_t>(k)] =
                    axis + horizontal * (radius + thickness);
            }
        }

        const FVec3 up(0.0f, 1.0f, 0.0f);
        for (Int32 c = 0; c < CURTAIN_COLUMNS; ++c)
        {
            const auto &o0 = outer[static_cast<size_t>(c)];
            const auto &o1 = outer[static_cast<size_t>(c + 1)];
            const auto &i0 = inner[static_cast<size_t>(c)];
            const auto &i1 = inner[static_cast<size_t>(c + 1)];
            const FVec3 facing =
                outward[static_cast<size_t>(c)] + outward[static_cast<size_t>(c + 1)];
            for (Int32 k = 0; k < CURTAIN_ROWS; ++k)
            {
                const size_t a = static_cast<size_t>(k);
                const size_t b = static_cast<size_t>(k + 1);
                Quad(HangingPoint(o0[a]), HangingPoint(o0[b]), HangingPoint(o1[b]),
                     HangingPoint(o1[a]), facing);
                Quad(HangingPoint(i0[a]), HangingPoint(i1[a]), HangingPoint(i1[b]),
                     HangingPoint(i0[b]), -facing);
            }
            // The ends (the top starts inside the cap and is never seen).
            const size_t end = CURTAIN_ROWS;
            Quad(HangingPoint(o0[end]), HangingPoint(i0[end]), HangingPoint(i1[end]),
                 HangingPoint(o1[end]), -up);
        }
        // The two front edges, facing the face.
        for (const Int32 c : {0, CURTAIN_COLUMNS})
        {
            const FVec3 &h = outward[static_cast<size_t>(c)];
            const FVec3 tangent(h.z, 0.0f, -h.x); // towards smaller azimuth
            const FVec3 facing = c == 0 ? tangent : -tangent;
            const auto &o = outer[static_cast<size_t>(c)];
            const auto &i = inner[static_cast<size_t>(c)];
            for (Int32 k = 0; k < CURTAIN_ROWS; ++k)
            {
                const size_t a = static_cast<size_t>(k);
                const size_t b = static_cast<size_t>(k + 1);
                Quad(HangingPoint(o[a]), HangingPoint(i[a]), HangingPoint(i[b]),
                     HangingPoint(o[b]), facing);
            }
        }
    }

    // A pointed tuft standing out of the cap.
    void AddSpike(const CapStyle &cap, const Float azimuth, const Float polar_fraction,
                  const Float length, const Float lift)
    {
        const Float edge = EdgeAngle(azimuth, Evaluate(cap.hairline, azimuth));
        const FVec3 direction = Direction(azimuth, edge * polar_fraction);
        const FVec3 base =
            origin + direction * (SurfaceDistance(direction, unit) + cap.thickness * 0.3f);
        const FVec3 axis =
            math::GetNormalized(direction + FVec3(0.0f, lift, -0.45f * lift));
        const FVec3 tip = base + axis * length;
        const FVec3 helper =
            std::fabs(axis.y) > 0.9f ? FVec3(1.0f, 0.0f, 0.0f) : FVec3(0.0f, 1.0f, 0.0f);
        const Float radius = 0.17f * unit + 0.1f * length;
        const FVec3 side_u = math::GetNormalized(math::GetCrossProduct(axis, helper)) * radius;
        const FVec3 side_v = math::GetNormalized(math::GetCrossProduct(axis, side_u)) * radius;
        const FVec3 corners[4] = {base + side_u, base + side_v, base - side_u, base - side_v};
        for (Int32 i = 0; i < 4; ++i)
        {
            const FVec3 &a = corners[i];
            const FVec3 &b = corners[(i + 1) % 4];
            AddTriangleFacing(mesh, HeadPoint(a), HeadPoint(b), HeadPoint(tip),
                              (a + b) * 0.5f - base);
        }
    }

    // A crest from the forehead over the crown to the nape.
    void AddCrest(const Float height, const Float half_width)
    {
        constexpr Int32 SAMPLES = 12;
        constexpr Float FRONT = 55.0f * DEGREES;
        constexpr Float BACK = -125.0f * DEGREES;
        std::array<FVec3, SAMPLES> base_left{};
        std::array<FVec3, SAMPLES> base_right{};
        std::array<FVec3, SAMPLES> top_left{};
        std::array<FVec3, SAMPLES> top_right{};
        std::array<FVec3, SAMPLES> normal{};
        Float previous = unit;
        for (Int32 i = 0; i < SAMPLES; ++i)
        {
            const Float t = static_cast<Float>(i) / (SAMPLES - 1);
            const Float angle = Mix(FRONT, BACK, t);
            const FVec3 direction(0.0f, std::cos(angle), std::sin(angle));
            previous = SurfaceDistance(direction, previous);
            // Tall over the crown, low at the forehead and the nape, swept back a little.
            const Float h = height * (0.35f + 0.65f * std::sin(std::min(t * 1.25f, 1.0f) * PI));
            const FVec3 base = origin + direction * (previous - 0.03f * unit);
            const FVec3 back(0.0f, -direction.z, direction.y);
            const FVec3 top =
                origin + direction * previous + (direction * 0.85f - back * 0.35f) * h;
            const FVec3 side(half_width, 0.0f, 0.0f);
            base_left[static_cast<size_t>(i)] = base - side;
            base_right[static_cast<size_t>(i)] = base + side;
            top_left[static_cast<size_t>(i)] = top - side * 0.45f;
            top_right[static_cast<size_t>(i)] = top + side * 0.45f;
            normal[static_cast<size_t>(i)] = direction;
        }
        const FVec3 x(1.0f, 0.0f, 0.0f);
        for (size_t i = 0; i + 1 < SAMPLES; ++i)
        {
            Quad(HeadPoint(base_left[i]), HeadPoint(top_left[i]), HeadPoint(top_left[i + 1]),
                 HeadPoint(base_left[i + 1]), -x);
            Quad(HeadPoint(base_right[i]), HeadPoint(base_right[i + 1]),
                 HeadPoint(top_right[i + 1]), HeadPoint(top_right[i]), x);
            Quad(HeadPoint(top_left[i]), HeadPoint(top_right[i]), HeadPoint(top_right[i + 1]),
                 HeadPoint(top_left[i + 1]), normal[i] + normal[i + 1]);
        }
        const size_t last = SAMPLES - 1;
        const FVec3 front_facing = top_left[0] - top_left[1];
        Quad(HeadPoint(base_left[0]), HeadPoint(base_right[0]), HeadPoint(top_right[0]),
             HeadPoint(top_left[0]), front_facing);
        const FVec3 back_facing = top_left[last] - top_left[last - 1];
        Quad(HeadPoint(base_left[last]), HeadPoint(top_left[last]), HeadPoint(top_right[last]),
             HeadPoint(base_right[last]), back_facing);
    }

    // A ponytail tied at the back of the head.
    void AddPonytail(const CapStyle &cap)
    {
        const Float azimuth = PI;
        const Float edge = EdgeAngle(azimuth, Evaluate(cap.hairline, azimuth));
        const FVec3 direction = Direction(azimuth, edge * 0.62f);
        const FVec3 root =
            origin + direction * (SurfaceDistance(direction, unit) + cap.thickness * 0.5f);
        const Float u = unit;
        const SkinWeights head = RigidSkin(JointId::HEAD);
        // `down` turns a ring from facing back (where the tail leaves the head) to facing down
        // (where it hangs).
        auto ring = [&](const FVec3 &center, const Float radius, const Float down)
        {
            TubeRing r;
            r.center = center;
            r.axisU = FVec3(radius, 0.0f, 0.0f);
            const Float angle = down * PI * 0.45f;
            r.axisV = FVec3(0.0f, std::cos(angle), std::sin(angle)) * radius;
            r.skin = head;
            return r;
        };
        TubeDescription tail;
        tail.sides = 6;
        tail.rings = {
            ring(root + FVec3(0.0f, 0.0f, 0.15f * u), 0.2f * u, 0.0f),
            ring(root + FVec3(0.0f, 0.0f, -0.06f * u), 0.2f * u, 0.0f),
            ring(root + FVec3(0.0f, -0.12f * u, -0.2f * u), 0.27f * u, 0.45f),
            ring(root + FVec3(0.0f, -0.6f * u, -0.32f * u), 0.3f * u, 0.85f),
            ring(root + FVec3(0.0f, -1.3f * u, -0.36f * u), 0.08f * u, 1.0f)
        };
        tail.bandSlots = {ColorSlot::DARK, ColorSlot::HAIR, ColorSlot::HAIR, ColorSlot::HAIR};
        tail.capStart = true;
        tail.startCapSlot = ColorSlot::HAIR;
        tail.capEnd = true;
        tail.endCapSlot = ColorSlot::HAIR;
        AddTube(mesh, tail);
    }

  private:
    MeshBuilder &mesh;
    const BodyMetrics &metrics;
    const HairFit &fit;
    FVec2 slotUV;
    Float unit = 0.1f;
    FVec3 origin{0.0f, 0.0f, 0.0f};
};
} // namespace

Float AddHairMesh(MeshBuilder &mesh, const CharacterConfig &config, const BodyMetrics &metrics,
                  const HairFit &fit)
{
    if (fit.head.empty() || config.hair == HairStyle::BALD || config.hair == HairStyle::BUZZ ||
        config.hair == HairStyle::SHORT)
    {
        return config.hair == HairStyle::SHORT ? 1.05f : 1.0f;
    }
    HairBuilder builder(mesh, metrics, fit);
    const Float u = builder.Unit();
    // Heights around the face: the hairline above the forehead, the brows, the eyes, the mouth.
    const Float hairline = fit.hairline.y;
    const Float brow = fit.brow.y;
    const Float eyes = fit.eyes.y;
    const Float mouth = fit.mouth.y;
    const Float chin = fit.chin.y;
    const Float forehead = std::max(hairline - brow, 0.1f * u);
    const Float brow_eye = std::max(brow - eyes, 0.05f * u);
    const Float shoulders = metrics.shoulderTopHeight;

    // A natural hairline: across the forehead, down to the temples and the sideburns in front
    // of the ears, over the ears and down to the nape.
    const AngleCurve natural = {
        {0.0f, hairline},
        {40.0f, hairline - 0.15f * forehead},
        {62.0f, brow + 0.35f * forehead},
        {78.0f, eyes + 0.3f * brow_eye},
        {92.0f, brow + 0.2f * forehead},
        {112.0f, brow},
        {135.0f, Mix(eyes, mouth, 0.55f)},
        {180.0f, mouth}
    };

    CapStyle cap;
    cap.hairline = natural;
    switch (config.hair)
    {
    case HairStyle::SPIKY:
        cap.thickness = 0.1f * u;
        cap.crownBoost = 0.4f;
        builder.AddCap(cap);
        // Tufts all over the top, pointing up and back: short at the front and sides,
        // longest on the crown.
        {
            struct Tuft
            {
                Float azimuth; // degrees
                Float polar;   // fraction of the way to the hairline
                Float length;  // eye-to-chin heights
            };
            const Tuft tufts[] = {
                {0.0f, 0.78f, 0.38f},   {25.0f, 0.75f, 0.36f},  {-25.0f, 0.75f, 0.36f},
                {0.0f, 0.45f, 0.5f},    {40.0f, 0.42f, 0.48f},  {-40.0f, 0.42f, 0.48f},
                {0.0f, 0.12f, 0.55f},   {90.0f, 0.3f, 0.5f},    {-90.0f, 0.3f, 0.5f},
                {75.0f, 0.62f, 0.36f},  {-75.0f, 0.62f, 0.36f}, {130.0f, 0.35f, 0.5f},
                {-130.0f, 0.35f, 0.5f}, {180.0f, 0.3f, 0.5f},   {155.0f, 0.62f, 0.4f},
                {-155.0f, 0.62f, 0.4f}, {110.0f, 0.65f, 0.36f}, {-110.0f, 0.65f, 0.36f}
            };
            for (const Tuft &tuft : tufts)
            {
                builder.AddSpike(cap, tuft.azimuth * DEGREES, tuft.polar, tuft.length * u, 0.9f);
            }
        }
        return 1.2f;
    case HairStyle::BOB:
    {
        // Bangs down to the brows, the sides and back cut level with the chin.
        cap.hairline = {
            {0.0f, brow + 0.22f * forehead},
            {45.0f, brow + 0.3f * forehead},
            {65.0f, eyes + 0.5f * brow_eye},
            {80.0f, eyes},
            {180.0f, eyes}
        };
        cap.thickness = 0.11f * u;
        cap.crownBoost = 0.6f;
        cap.edgeTaper = 0.5f;
        cap.curtainFrom = 72.0f * DEGREES;
        CurtainStyle curtain;
        curtain.bottom = {{72.0f, Mix(mouth, chin, 0.4f)}, {100.0f, chin}, {180.0f, chin}};
        curtain.thickness = cap.thickness;
        curtain.flare = 0.25f;
        builder.AddCap(cap);
        builder.AddCurtain(cap, curtain);
        return 1.12f;
    }
    case HairStyle::LONG:
    {
        // Parted over the forehead, over the ears and down to the shoulder blades.
        cap.hairline = {
            {0.0f, hairline},
            {35.0f, hairline - 0.3f * forehead},
            {62.0f, brow + 0.25f * forehead},
            {80.0f, eyes},
            {180.0f, eyes}
        };
        cap.thickness = 0.12f * u;
        cap.crownBoost = 0.3f;
        cap.curtainFrom = 76.0f * DEGREES;
        CurtainStyle curtain;
        curtain.bottom = {
            {76.0f, chin - 0.4f * u},
            {100.0f, shoulders - 0.2f * u},
            {135.0f, shoulders - 1.6f * u},
            {180.0f, shoulders - 1.8f * u}
        };
        curtain.thickness = cap.thickness;
        curtain.flare = 0.3f;
        builder.AddCap(cap);
        builder.AddCurtain(cap, curtain);
        return 1.1f;
    }
    case HairStyle::PONYTAIL:
        // Pulled back tight: a thin layer and a tail tied at the back.
        cap.thickness = 0.06f * u;
        cap.edgeTaper = 0.4f;
        builder.AddCap(cap);
        builder.AddPonytail(cap);
        return 1.06f;
    case HairStyle::MOHAWK:
        // The shaved sides are painted (texture_atlas.cpp); the crest is a mesh.
        builder.AddCrest(0.7f * u, 0.14f * u);
        return 1.0f;
    case HairStyle::AFRO:
        cap.hairline = {
            {0.0f, hairline},
            {45.0f, hairline - 0.2f * forehead},
            {68.0f, brow + 0.2f * forehead},
            {90.0f, brow},
            {120.0f, eyes},
            {180.0f, Mix(eyes, mouth, 0.7f)}
        };
        cap.thickness = 0.5f * u;
        cap.crownBoost = 0.3f;
        cap.edgeTaper = 0.45f;
        cap.roundness = 0.6f;
        builder.AddCap(cap);
        return 1.4f;
    default:
        return 1.0f;
    }
}
