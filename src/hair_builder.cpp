#include "hair_builder.h"
#include "mesh_builder_utils.h"
#include "texture_atlas.h"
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
constexpr Int32 CAP_COLUMNS = 20;
constexpr Int32 CAP_ROWS = 6;
constexpr Int32 CURTAIN_COLUMNS = 12;
constexpr Int32 CURTAIN_ROWS = 5;
// Pixels of the hair tile per metre of hair, about the base character's texel density.
constexpr Float STRAND_DENSITY = 700.0f;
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

// Repeatable 0..1 noise.
Float Hash01(const Int32 a, const Int32 b)
{
    UInt32 h = static_cast<UInt32>(a) * 374761393u + static_cast<UInt32>(b) * 668265263u;
    h = (h ^ (h >> 13)) * 1274126177u;
    return static_cast<Float>((h ^ (h >> 16)) & 0xFFFFu) / 65535.0f;
}

// Locks: every other column of hair stands out a little, the others sink in.
Float Lock(const Int32 column)
{
    return column % 2 == 0 ? 1.0f : -0.7f;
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
    // Thickness kept at the hairline, as a fraction: 0 lies flush on the scalp, so the hair
    // runs into the head like the base character's painted hair.
    Float edgeKeep = 0.0f;
    Float roundness = 0.0f;   // 0 follows the skull, 1 is a ball around it (afro)
    Float curtainFrom = 0.0f; // azimuth (radians) from which hair hangs down; 0 for none
    Float locks = 0.0f;       // how much every other column stands out (Lock)
    Float curls = 0.0f;       // random bumps all over (afro)
    Bool curly = false;       // no strands, the grain of the painted hair instead
};

struct CurtainStyle
{
    AngleCurve bottom; // height (y) of the ends
    Float thickness = 0.01f;
    Float flare = 0.1f; // how much wider the ends are than the top
    Float locks = 0.0f;
    Float points = 0.0f; // how much longer every other lock is, for pointed ends
};

// A corner of hair and its place on the strands: u across them, v along them towards the
// tips, in metres.
struct HairCorner
{
    FVec3 position{0.0f, 0.0f, 0.0f};
    Float u = 0.0f;
    Float v = 0.0f;
};

class HairBuilder final
{
  public:
    HairBuilder(MeshBuilder &mesh, const BodyMetrics &metrics, const HairFit &fit)
        : mesh(mesh), metrics(metrics), fit(fit)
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

    SkinWeights Skin(const FVec3 &position, const Bool hanging) const
    {
        if (!hanging)
        {
            return RigidSkin(JointId::HEAD);
        }
        // Hair below the head follows the chest, with a blend over the neck.
        const Float neck = metrics.neckBaseHeight;
        const Float t = SmoothStep(neck + 0.5f * unit, neck - 0.1f * unit, position.y);
        return BlendSkin(JointId::HEAD, JointId::CHEST, t);
    }

    // A triangle or quad of hair, its strands from the corners' u and v. The face is put in
    // the hair tile where its coordinates fall (wrapped as a whole, so it stays continuous
    // with its neighbours unless it crosses the tile's edge).
    void Face(const std::vector<HairCorner> &corners, const FVec3 &facing,
              const Bool hanging = false)
    {
        constexpr Float MARGIN = 1.0f;
        // Curly hair has no strands: it takes the grain of the base character's painted hair,
        // in the hair's palette cell.
        const Int32 slot = static_cast<Int32>(ColorSlot::HAIR);
        const Float tile_x = curly ? static_cast<Float>(PALETTE_ORIGIN_X +
                                                        (slot % PALETTE_COLUMNS) * PALETTE_CELL_SIZE)
                                   : static_cast<Float>(HAIR_TILE_X);
        const Float tile_y = curly ? static_cast<Float>((slot / PALETTE_COLUMNS) * PALETTE_CELL_SIZE)
                                   : static_cast<Float>(HAIR_TILE_Y);
        const Float room =
            static_cast<Float>(curly ? PALETTE_CELL_SIZE : HAIR_TILE_SIZE) - 2.0f * MARGIN;
        Float min_u = 1e9f;
        Float min_v = 1e9f;
        Float max_u = -1e9f;
        Float max_v = -1e9f;
        for (const HairCorner &corner : corners)
        {
            min_u = std::min(min_u, corner.u * STRAND_DENSITY);
            min_v = std::min(min_v, corner.v * STRAND_DENSITY);
            max_u = std::max(max_u, corner.u * STRAND_DENSITY);
            max_v = std::max(max_v, corner.v * STRAND_DENSITY);
        }
        const Float scale = std::min(1.0f, room / std::max({max_u - min_u, max_v - min_v, 1e-6f}));
        auto wrap = [room, scale](const Float low, const Float high)
        {
            const Float base = std::floor(low / room) * room;
            return (high - base) * scale > room ? low : base;
        };
        const Float base_u = wrap(min_u, max_u);
        const Float base_v = wrap(min_v, max_v);
        std::vector<SurfacePoint> points;
        for (const HairCorner &corner : corners)
        {
            SurfacePoint point;
            point.position = corner.position;
            const Float x = tile_x + MARGIN + (corner.u * STRAND_DENSITY - base_u) * scale;
            const Float y = tile_y + MARGIN + (corner.v * STRAND_DENSITY - base_v) * scale;
            point.uv = FVec2{x / ATLAS_WIDTH, y / ATLAS_HEIGHT};
            point.skin = Skin(corner.position, hanging);
            points.push_back(point);
        }
        for (size_t i = 1; i + 1 < points.size(); ++i)
        {
            AddTriangleFacing(mesh, points[0], points[i], points[i + 1], facing);
        }
    }

    // Arc length around the head for an azimuth, the u of the strands.
    Float AroundHead(const Float azimuth) const
    {
        return azimuth * unit * 0.9f;
    }

    // The hair over the skull, from the crown to the hairline, closed against the scalp along
    // the hairline. Returns the strands' v at the hairline.
    Float AddCap(const CapStyle &style)
    {
        curly = style.curly;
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

        auto position = [&](const Int32 j, const Int32 row)
        {
            const Column &column = columns[static_cast<size_t>(j % CAP_COLUMNS)];
            const Float f = static_cast<Float>(row) / CAP_ROWS;
            const Float surface = column.distance[static_cast<size_t>(row)];
            Float rounded = std::max(surface, Mix(surface, mean, style.roundness));
            if (row > 0 && row < CAP_ROWS)
            {
                rounded *= 1.0f + style.curls * (2.0f * Hash01(j % CAP_COLUMNS, row) - 1.0f);
            }
            // Where hair hangs down from the cap, the cap keeps its full thickness so it meets
            // the hanging hair; elsewhere it thins down onto the scalp at the hairline.
            const Float hanging =
                style.curtainFrom > 0.0f
                    ? SmoothStep(style.curtainFrom - 0.3f, style.curtainFrom,
                                 std::fabs(column.azimuth))
                    : 0.0f;
            const Float keep = Mix(1.0f, Mix(style.edgeKeep, 1.0f, hanging),
                                   SmoothStep(0.45f, 1.0f, f));
            const Float locks =
                std::max(0.2f, 1.0f + style.locks * Lock(j) * SmoothStep(0.1f, 0.8f, f));
            // A little clearance keeps the tips of the base character's own hair inside.
            const Float clearance = unit * Mix(0.015f, 0.004f, SmoothStep(0.6f, 1.0f, f) *
                                                                   (1.0f - hanging));
            const Float thickness =
                style.thickness * (1.0f + style.crownBoost * (1.0f - f)) * keep * locks +
                clearance;
            const FVec3 direction = Direction(column.azimuth, column.edge * f);
            return origin + direction * (rounded + thickness);
        };
        auto corner = [&](const Int32 j, const Int32 row)
        {
            const Column &column = columns[static_cast<size_t>(j % CAP_COLUMNS)];
            const Float f = static_cast<Float>(row) / CAP_ROWS;
            const Float u = AroundHead(-PI + 2.0f * PI * (static_cast<Float>(j) + 0.5f) /
                                                   CAP_COLUMNS);
            return HairCorner{position(j, row), u, column.edge * f * mean};
        };

        const FVec3 apex = origin + FVec3(0.0f, 1.0f, 0.0f) *
                                        (crown + style.thickness * (1.0f + style.crownBoost));
        for (Int32 j = 0; j < CAP_COLUMNS; ++j)
        {
            // j + 1 is not wrapped for u, so the strands run on across the seam at the back.
            const HairCorner a1 = corner(j, 1);
            const HairCorner b1 = corner(j + 1, 1);
            Face({HairCorner{apex, (a1.u + b1.u) * 0.5f, 0.0f}, a1, b1},
                 (apex + a1.position + b1.position) / 3.0f - origin);
            for (Int32 i = 1; i < CAP_ROWS; ++i)
            {
                const HairCorner p0 = corner(j, i);
                const HairCorner p1 = corner(j, i + 1);
                const HairCorner p2 = corner(j + 1, i + 1);
                const HairCorner p3 = corner(j + 1, i);
                Face({p0, p1, p2, p3},
                     (p0.position + p1.position + p2.position + p3.position) / 4.0f - origin);
            }
            // Closed against the scalp along the hairline.
            const HairCorner e0 = corner(j, CAP_ROWS);
            const HairCorner e3 = corner(j + 1, CAP_ROWS);
            auto lip = [&](const HairCorner &edge, const Int32 column)
            {
                const Column &c = columns[static_cast<size_t>(column % CAP_COLUMNS)];
                return HairCorner{origin + Direction(c.azimuth, c.edge) *
                                               (c.distance[CAP_ROWS] - 0.03f * unit),
                                  edge.u, edge.v + 0.01f};
            };
            const HairCorner e1 = lip(e0, j);
            const HairCorner e2 = lip(e3, j + 1);
            // Both sides: thick hair (afro) is seen from below at the temples.
            const FVec3 lip_facing =
                (e0.position + e1.position + e2.position + e3.position) / 4.0f - origin;
            Face({e0, e1, e2, e3}, lip_facing);
            Face({e0, e3, e2, e1}, -lip_facing);
        }
        Float edge_v = 0.0f;
        for (const Column &column : columns)
        {
            edge_v = std::max(edge_v, column.edge * mean);
        }
        return edge_v;
    }

    // A point just off the head (or the hair cap) at (azimuth, polar).
    FVec3 OnHead(const Float azimuth, const Float polar, const Float lift) const
    {
        const FVec3 direction = Direction(azimuth, polar);
        return origin + direction * (SurfaceDistance(direction, unit) + lift);
    }

    // Pointed locks hanging from the hairline over the forehead (bangs), between two azimuths
    // (radians), `length` below the hairline.
    void AddFringe(const CapStyle &cap, const Float from, const Float to, const Int32 count,
                   const Float length)
    {
        const Float width = (to - from) / static_cast<Float>(count);
        for (Int32 k = 0; k < count; ++k)
        {
            const Float center = from + width * (static_cast<Float>(k) + 0.5f);
            // Each lock a little different.
            const Float reach = length * (0.75f + 0.5f * Hash01(k, 31));
            const Float half = width * 0.62f;
            auto edge = [&](const Float azimuth)
            { return EdgeAngle(azimuth, Evaluate(cap.hairline, azimuth)); };
            const Float edge_left = edge(center - half);
            const Float edge_right = edge(center + half);
            const Float edge_center = edge(center);
            const Float lift = cap.thickness * Mix(cap.edgeKeep, 1.0f, 0.5f) + 0.006f * unit;
            const FVec3 left = OnHead(center - half, edge_left * 0.8f, lift);
            const FVec3 right = OnHead(center + half, edge_right * 0.8f, lift);
            const FVec3 middle = OnHead(center, edge_center * 0.9f, lift * 1.5f);
            // The tip lies on the forehead, `reach` below the hairline.
            const FVec3 hairline = OnHead(center, edge_center, 0.0f);
            Float tip_polar = edge_center;
            while (tip_polar < MAX_POLAR &&
                   OnHead(center, tip_polar, 0.0f).y > hairline.y - reach)
            {
                tip_polar += 1.0f * DEGREES;
            }
            const FVec3 tip = OnHead(center, tip_polar, 0.007f * unit);
            const Float u0 = AroundHead(center - half);
            const Float u1 = AroundHead(center + half);
            const HairCorner l{left, u0, 0.0f};
            const HairCorner r{right, u1, 0.0f};
            const HairCorner m{middle, (u0 + u1) * 0.5f, 0.3f * reach};
            const HairCorner t{tip, (u0 + u1) * 0.5f, reach + 0.3f * reach};
            const FVec3 out = Direction(center, edge_center);
            Face({l, m, t}, out);
            Face({m, r, t}, out);
            Face({l, t, r}, -out);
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
        std::array<std::array<Float, CURTAIN_ROWS + 1>, CURTAIN_COLUMNS + 1> drop{};
        std::array<FVec3, CURTAIN_COLUMNS + 1> outward{};
        std::array<Float, CURTAIN_COLUMNS + 1> around{};
        for (Int32 c = 0; c <= CURTAIN_COLUMNS; ++c)
        {
            Float azimuth = from + span * static_cast<Float>(c) / CURTAIN_COLUMNS;
            around[static_cast<size_t>(c)] = AroundHead(azimuth);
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
            // Every other lock longer, for pointed ends (not at the front edges).
            const Bool front = c == 0 || c == CURTAIN_COLUMNS;
            const Float point = front ? 0.0f : (c % 2 == 1 ? style.points : 0.0f);
            const Float bottom =
                std::min(Evaluate(style.bottom, azimuth), top - 0.3f * unit) - point;
            const FVec3 horizontal(std::sin(azimuth), 0.0f, std::cos(azimuth));
            outward[static_cast<size_t>(c)] = horizontal;
            const Float locks = front ? 1.0f : std::max(0.3f, 1.0f + style.locks * Lock(c));
            Float radius = 0.0f;
            for (Int32 k = 0; k <= CURTAIN_ROWS; ++k)
            {
                const Float t = static_cast<Float>(k) / CURTAIN_ROWS;
                const Float y = Mix(top, bottom, t);
                drop[static_cast<size_t>(c)][static_cast<size_t>(k)] = top - y;
                // The axis runs down the middle of the head, then of the neck and chest.
                const Float chest_blend =
                    SmoothStep(metrics.neckBaseHeight, metrics.neckBaseHeight - 0.08f, y);
                const FVec3 axis(0.0f, y, Mix(origin.z, metrics.chestCenterZ, chest_blend));
                const Float body = std::max(FarthestHit(fit.head, axis, horizontal),
                                            FarthestHit(fit.body, axis, horizontal));
                // Hanging hair falls straight (flaring a little) and lies on what it meets,
                // but does not jump out over the shoulders.
                const Float flare = k == 0 ? 0.0f : style.flare * unit / CURTAIN_ROWS;
                // Thinner towards the ends; the ends of pointed locks come to a point.
                const Float thickness =
                    style.thickness * locks * (1.0f - (point > 0.0f ? 0.75f : 0.45f) * t);
                const Float rest = k == 0 ? std::max(body + 0.04f * unit, edge_radius - thickness)
                                          : std::min(body + 0.04f * unit, radius + 0.25f * unit);
                radius = std::max(rest, radius + flare);
                inner[static_cast<size_t>(c)][static_cast<size_t>(k)] = axis + horizontal * radius;
                outer[static_cast<size_t>(c)][static_cast<size_t>(k)] =
                    axis + horizontal * (radius + thickness);
            }
        }

        const FVec3 up(0.0f, 1.0f, 0.0f);
        auto at = [&](const auto &grid, const Int32 c, const Int32 k)
        {
            return HairCorner{grid[static_cast<size_t>(c)][static_cast<size_t>(k)],
                              around[static_cast<size_t>(c)],
                              drop[static_cast<size_t>(c)][static_cast<size_t>(k)]};
        };
        for (Int32 c = 0; c < CURTAIN_COLUMNS; ++c)
        {
            const FVec3 facing =
                outward[static_cast<size_t>(c)] + outward[static_cast<size_t>(c + 1)];
            for (Int32 k = 0; k < CURTAIN_ROWS; ++k)
            {
                Face({at(outer, c, k), at(outer, c, k + 1), at(outer, c + 1, k + 1),
                      at(outer, c + 1, k)},
                     facing, true);
                Face({at(inner, c, k), at(inner, c + 1, k), at(inner, c + 1, k + 1),
                      at(inner, c, k + 1)},
                     -facing, true);
            }
            // The ends (the top starts inside the cap and is never seen).
            HairCorner o0 = at(outer, c, CURTAIN_ROWS);
            HairCorner i0 = at(inner, c, CURTAIN_ROWS);
            HairCorner i1 = at(inner, c + 1, CURTAIN_ROWS);
            HairCorner o1 = at(outer, c + 1, CURTAIN_ROWS);
            i0.v += 0.01f;
            i1.v += 0.01f;
            Face({o0, i0, i1, o1}, -up, true);
        }
        // The two front edges, facing the face.
        for (const Int32 c : {0, CURTAIN_COLUMNS})
        {
            const FVec3 &h = outward[static_cast<size_t>(c)];
            const FVec3 tangent(h.z, 0.0f, -h.x); // towards larger azimuth
            // Column 0 starts at the front (`from`), the last ends at -`from`: both edges face
            // the face, towards the smaller azimuth.
            const FVec3 facing = c == 0 ? -tangent : tangent;
            for (Int32 k = 0; k < CURTAIN_ROWS; ++k)
            {
                HairCorner i0 = at(inner, c, k);
                HairCorner i1 = at(inner, c, k + 1);
                i0.u += 0.01f;
                i1.u += 0.01f;
                Face({at(outer, c, k), i0, i1, at(outer, c, k + 1)}, facing, true);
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
        const Float side_length = radius * 1.41f;
        for (Int32 i = 0; i < 4; ++i)
        {
            const FVec3 &a = corners[i];
            const FVec3 &b = corners[(i + 1) % 4];
            const Float u = static_cast<Float>(i) * side_length;
            Face({HairCorner{a, u, 0.0f}, HairCorner{b, u + side_length, 0.0f},
                  HairCorner{tip, u + side_length * 0.5f, length}},
                 (a + b) * 0.5f - base);
        }
    }

    // A crest from the forehead over the crown to the nape, in tufts.
    void AddCrest(const Float height, const Float half_width)
    {
        constexpr Int32 SAMPLES = 15;
        constexpr Float FRONT = 55.0f * DEGREES;
        constexpr Float BACK = -125.0f * DEGREES;
        std::array<FVec3, SAMPLES> base_left{};
        std::array<FVec3, SAMPLES> base_right{};
        std::array<FVec3, SAMPLES> top_left{};
        std::array<FVec3, SAMPLES> top_right{};
        std::array<FVec3, SAMPLES> normal{};
        std::array<Float, SAMPLES> along{};
        std::array<Float, SAMPLES> tall{};
        Float previous = unit;
        for (Int32 i = 0; i < SAMPLES; ++i)
        {
            const Float t = static_cast<Float>(i) / (SAMPLES - 1);
            const Float angle = Mix(FRONT, BACK, t);
            const FVec3 direction(0.0f, std::cos(angle), std::sin(angle));
            previous = SurfaceDistance(direction, previous);
            // Tall over the crown, low at the forehead and the nape, swept back a little, in
            // tufts (every other point lower).
            const Float tuft = i % 2 == 0 ? 1.0f : 0.6f;
            const Float h =
                height * tuft * (0.35f + 0.65f * std::sin(std::min(t * 1.25f, 1.0f) * PI));
            const FVec3 base = origin + direction * (previous - 0.03f * unit);
            const FVec3 back(0.0f, -direction.z, direction.y);
            const FVec3 top =
                origin + direction * previous + (direction * 0.85f - back * 0.35f) * h;
            const FVec3 side(half_width, 0.0f, 0.0f);
            const size_t k = static_cast<size_t>(i);
            base_left[k] = base - side;
            base_right[k] = base + side;
            // Narrow at the tips of the tufts.
            top_left[k] = top - side * (i % 2 == 0 ? 0.25f : 0.6f);
            top_right[k] = top + side * (i % 2 == 0 ? 0.25f : 0.6f);
            normal[k] = direction;
            tall[k] = h + 0.03f * unit;
            along[k] = i == 0 ? 0.0f
                              : along[k - 1] + math::GetLength(base - (base_left[k - 1] + side));
        }
        const FVec3 x(1.0f, 0.0f, 0.0f);
        for (size_t i = 0; i + 1 < SAMPLES; ++i)
        {
            Face({HairCorner{base_left[i], along[i], tall[i]},
                  HairCorner{top_left[i], along[i], 0.0f},
                  HairCorner{top_left[i + 1], along[i + 1], 0.0f},
                  HairCorner{base_left[i + 1], along[i + 1], tall[i + 1]}},
                 -x);
            Face({HairCorner{base_right[i], along[i], tall[i]},
                  HairCorner{base_right[i + 1], along[i + 1], tall[i + 1]},
                  HairCorner{top_right[i + 1], along[i + 1], 0.0f},
                  HairCorner{top_right[i], along[i], 0.0f}},
                 x);
            Face({HairCorner{top_left[i], along[i], 0.0f},
                  HairCorner{top_right[i], along[i], half_width},
                  HairCorner{top_right[i + 1], along[i + 1], half_width},
                  HairCorner{top_left[i + 1], along[i + 1], 0.0f}},
                 normal[i] + normal[i + 1]);
        }
        const size_t last = SAMPLES - 1;
        const FVec3 front_facing = top_left[0] - top_left[1];
        Face({HairCorner{base_left[0], 0.0f, tall[0]}, HairCorner{base_right[0], half_width, tall[0]},
              HairCorner{top_right[0], half_width, 0.0f}, HairCorner{top_left[0], 0.0f, 0.0f}},
             front_facing);
        const FVec3 back_facing = top_left[last] - top_left[last - 1];
        Face({HairCorner{base_left[last], 0.0f, tall[last]},
              HairCorner{top_left[last], 0.0f, 0.0f},
              HairCorner{top_right[last], half_width, 0.0f},
              HairCorner{base_right[last], half_width, tall[last]}},
             back_facing);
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
        tail.sides = 7;
        tail.rings = {
            ring(root + FVec3(0.0f, 0.0f, 0.15f * u), 0.22f * u, 0.0f),
            ring(root + FVec3(0.0f, 0.0f, -0.12f * u), 0.22f * u, 0.0f),
            ring(root + FVec3(0.0f, 0.0f, -0.2f * u), 0.24f * u, 0.0f),
            ring(root + FVec3(0.0f, -0.2f * u, -0.42f * u), 0.4f * u, 0.4f),
            ring(root + FVec3(0.0f, -0.8f * u, -0.62f * u), 0.46f * u, 0.8f),
            ring(root + FVec3(0.0f, -1.5f * u, -0.66f * u), 0.36f * u, 0.95f),
            ring(root + FVec3(0.0f, -2.1f * u, -0.6f * u), 0.2f * u, 1.0f),
            ring(root + FVec3(0.0f, -2.5f * u, -0.55f * u), 0.03f * u, 1.0f)
        };
        tail.bandSlots = {ColorSlot::HAIR, ColorSlot::DARK, ColorSlot::HAIR, ColorSlot::HAIR,
                          ColorSlot::HAIR, ColorSlot::HAIR, ColorSlot::HAIR};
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
    Float unit = 0.1f;
    FVec3 origin{0.0f, 0.0f, 0.0f};
    Bool curly = false;
};
} // namespace

void AddHairMesh(MeshBuilder &mesh, const CharacterConfig &config, const BodyMetrics &metrics,
                 const HairFit &fit)
{
    if (fit.head.empty() || config.hair == HairStyle::BALD || config.hair == HairStyle::BUZZ ||
        config.hair == HairStyle::SHORT)
    {
        return;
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
    {
        cap.thickness = 0.1f * u;
        cap.crownBoost = 0.4f;
        cap.edgeKeep = 0.15f;
        cap.locks = 0.3f;
        builder.AddCap(cap);
        // Short pointed locks over the forehead.
        builder.AddFringe(cap, -42.0f * DEGREES, 42.0f * DEGREES, 5, 0.3f * forehead + 0.1f * u);
        if (fit.underHat)
        {
            return; // tufts would stick out through the hat
        }
        // Tufts all over the top, pointing up and back: short at the front and sides,
        // longest on the crown.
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
        return;
    }
    case HairStyle::BOB:
    {
        // Bangs down to the brows, the sides and back cut level with the chin.
        cap.hairline = {
            {0.0f, brow + 0.3f * forehead},
            {45.0f, brow + 0.35f * forehead},
            {65.0f, eyes + 0.5f * brow_eye},
            {80.0f, eyes},
            {180.0f, eyes}
        };
        cap.thickness = 0.11f * u;
        cap.crownBoost = 0.6f;
        cap.edgeKeep = 0.55f;
        cap.locks = 0.25f;
        cap.curtainFrom = 72.0f * DEGREES;
        CurtainStyle curtain;
        curtain.bottom = {{72.0f, Mix(mouth, chin, 0.4f)}, {100.0f, chin}, {180.0f, chin}};
        curtain.thickness = cap.thickness;
        curtain.flare = 0.25f;
        curtain.locks = 0.3f;
        curtain.points = 0.12f * u;
        builder.AddCap(cap);
        builder.AddFringe(cap, -62.0f * DEGREES, 62.0f * DEGREES, 7, 0.22f * forehead);
        builder.AddCurtain(cap, curtain);
        return;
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
        cap.edgeKeep = 0.2f;
        cap.locks = 0.3f;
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
        curtain.locks = 0.35f;
        curtain.points = 0.35f * u;
        builder.AddCap(cap);
        builder.AddCurtain(cap, curtain);
        return;
    }
    case HairStyle::PONYTAIL:
        // Pulled back tight: a thin layer combed back in lines, and a tail tied at the back.
        cap.thickness = 0.06f * u;
        cap.edgeKeep = 0.0f;
        cap.locks = 0.4f;
        builder.AddCap(cap);
        builder.AddPonytail(cap);
        return;
    case HairStyle::MOHAWK:
        // The shaved sides are painted (texture_atlas.cpp); the crest is a mesh, left out
        // under a hat.
        if (!fit.underHat)
        {
            builder.AddCrest(0.7f * u, 0.14f * u);
        }
        return;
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
        cap.edgeKeep = 0.45f;
        cap.roundness = 0.6f;
        cap.curls = 0.06f;
        cap.curly = true;
        builder.AddCap(cap);
        return;
    default:
        return;
    }
}
