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
// The shell is a grid of columns around the head (azimuth) and rows from the crown down to the
// hairline (polar angle from straight up).
constexpr Int32 COLUMNS = 40;
constexpr Int32 ROWS = 12;
// The hairline is searched down to this polar angle, in these steps.
constexpr Float MAX_POLAR = 150.0f * DEGREES;
constexpr Float POLAR_STEP = 3.0f * DEGREES;
// Sizes in eye-to-mouth heights: the thinnest hair, how far the hairline edge stays off the
// skull, the step of the search for the outline along a ray, the gaps (between spikes) it
// steps over and how far out it looks.
constexpr Float MIN_THICKNESS = 0.05f;
constexpr Float EDGE_THICKNESS = 0.02f;
constexpr Float HULL_STEP = 0.02f;
constexpr Float HULL_GAP = 0.15f;
constexpr Float HULL_REACH = 3.0f;
// Where the hair is looked up on the pictures, outside the skull.
constexpr Float ROOT_DEPTH = 0.04f;
// Spikes of the hair outlines (FindSpikes), in eye-to-mouth heights: how far they reach out of
// the outline without spikes (looked for in SPIKE_ANGLE_STEP steps around the head), how far
// apart they are, how far inside the outline hair has to be, how wide they are at the base
// (at most, at least, and against their length), how far they start inside the hair and how
// long they have to be.
constexpr Float SPIKE_PROMINENCE = 0.08f;
constexpr Float SPIKE_ANGLE_STEP = 1.0f * DEGREES;
constexpr Float SPIKE_SPACING = 0.15f;
constexpr Float SPIKE_HAIR_DEPTH = 0.3f;
constexpr Float SPIKE_RADIUS = 0.11f;
constexpr Float MIN_SPIKE_RADIUS = 0.05f;
constexpr Float SPIKE_WIDTH = 0.4f;
constexpr Float SPIKE_SINK = 0.08f;
constexpr Float MIN_SPIKE_LENGTH = 0.08f;
// Front facing rays are looked up on the front picture, the others on the side views.
constexpr Float FRONT_FACING = 0.5f;

FVec3 Direction(const Float azimuth, const Float polar)
{
    return FVec3(std::sin(polar) * std::sin(azimuth), std::cos(polar),
                 std::sin(polar) * std::cos(azimuth));
}

// The farthest triangle a ray crosses (the outer surface, seen from inside); negative when it
// crosses none.
Float FarthestHit(const std::vector<SurfaceTriangle> &triangles, const FVec3 &origin,
                  const FVec3 &direction)
{
    Float best = -1.0f;
    for (const SurfaceTriangle &triangle : triangles)
    {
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
        best = std::max(best, math::GetDotProduct(edge2, q) * inverse);
    }
    return best;
}

class PhotoHair final
{
  public:
    explicit PhotoHair(const HairFit &fit) : fit(fit), scan(*fit.scan)
    {
        // Without a side view the depth of the hair is unknown; it is kept to the height the
        // hair has on top of the head on the front picture.
        reach = HULL_REACH * fit.unit;
        if (scan.sides.empty())
        {
            const FVec3 up(0.0f, 1.0f, 0.0f);
            reach = std::clamp(PlaneThickness(up, false), 0.1f * fit.unit, fit.unit);
        }
    }

    // Distance from the origin to the skull along a ray.
    Float Skull(const FVec3 &direction) const
    {
        const Float distance = FarthestHit(fit.head, fit.origin, direction);
        return distance > 0.0f ? distance : fit.unit;
    }

    // How thick the hair is along a ray: each picture gives it in its own plane (the front
    // picture across the head, the side views from the face to the back), as how far the
    // outline is beyond the skull along the ray turned into that plane. They are blended by how
    // much the ray faces the sides, the front and back, or up; on top, which both pictures see,
    // the thinner one is taken (the hair between the spikes; the spikes are added on it).
    // Blending, instead of taking the head that both outlines allow, keeps the hair from
    // growing corners behind the ears, which no picture sees.
    Float Thickness(const FVec3 &direction) const
    {
        const Bool has_front = scan.front.valid;
        const Bool has_side = !scan.sides.empty();
        if (!has_front || !has_side)
        {
            return PlaneThickness(direction, !has_front);
        }
        const Float wx = direction.x * direction.x;
        const Float wy = direction.y * direction.y;
        const Float wz = direction.z * direction.z;
        const Float front = PlaneThickness(direction, false);
        const Float side = PlaneThickness(direction, true);
        const Float top = std::min(front, side);
        return (wx * front + wz * side + wy * top) / std::max(wx + wy + wz, 1e-6f);
    }

    // Whether the pictures show hair at a point of the head.
    Bool IsHair(const FVec3 &direction, const FVec3 &point) const
    {
        const FVec3 e = ToFrame(point);
        if (scan.front.valid && (direction.z > FRONT_FACING || scan.sides.empty()))
        {
            return Majority(scan.front, e.x, e.y);
        }
        if (scan.sides.empty())
        {
            return false;
        }
        // On a side view the point can be on the outline (at the back, the top); it is looked
        // up a little inside, towards the middle of the head.
        const FVec3 center = ToFrame(fit.origin);
        Float dz = center.z - e.z;
        Float dy = center.y - e.y;
        const Float length = std::sqrt(dz * dz + dy * dy);
        const Float inward = 3.0f / scan.sides.front().pixelsPerUnit;
        dz = length > 1e-4f ? dz / length * inward : 0.0f;
        dy = length > 1e-4f ? dy / length * inward : 0.0f;
        for (const HeadSilhouette &side : scan.sides)
        {
            if (Majority(side, e.z + dz, e.y + dy))
            {
                return true;
            }
        }
        return false;
    }

    // The shade of the hair at a point (HAIR_DARK, HAIR or HAIR_LIGHT), from the picture that
    // sees it best, over the 3 x 3 pixels around it.
    ColorSlot Shade(const FVec3 &point) const
    {
        const FVec3 e = ToFrame(point);
        const FVec3 direction = math::GetNormalized(point - fit.origin);
        const Bool use_front = scan.front.valid && (direction.z > FRONT_FACING || scan.sides.empty());
        const HeadSilhouette &view = use_front ? scan.front : scan.sides.front();
        const Float across = use_front ? e.x : e.z;
        const Float pixel = 1.0f / view.pixelsPerUnit;
        Int32 total = 0;
        for (Int32 dy = -1; dy <= 1; ++dy)
        {
            for (Int32 dx = -1; dx <= 1; ++dx)
            {
                total += view.ShadeAt(across + dx * pixel, e.y + dy * pixel);
            }
        }
        return total <= 6 ? ColorSlot::HAIR_DARK : total >= 12 ? ColorSlot::HAIR_LIGHT : ColorSlot::HAIR;
    }

    // Polar angle where the hair ends at `azimuth` (0 when there is none on top).
    Float Hairline(const Float azimuth) const
    {
        Int32 misses = 0;
        Float previous = 0.0f;
        for (Float polar = 0.0f; polar <= MAX_POLAR; polar += POLAR_STEP)
        {
            // Looked up at the roots of the hair, just outside the skull: the ends can be
            // beyond the outline of the other picture (hair swept forward or up).
            const FVec3 direction = Direction(azimuth, polar);
            const Float r = Skull(direction) + ROOT_DEPTH * fit.unit;
            if (IsHair(direction, fit.origin + direction * r))
            {
                misses = 0;
                previous = polar;
            }
            else if (++misses == 2)
            {
                return polar < 2.5f * POLAR_STEP ? 0.0f : previous + POLAR_STEP * 0.5f;
            }
        }
        return MAX_POLAR;
    }

    FVec3 ToFrame(const FVec3 &p) const
    {
        return FVec3(p.x / fit.unit, (p.y - fit.eyeY) / fit.unit, (p.z - fit.sellionZ) / fit.unit);
    }

  private:
    // Outline beyond the skull along the ray turned into the front plane (x, y) or the side
    // plane (z, y); 0 where the skull reaches past the outline. The outline without its spikes
    // (HeadSilhouette::solid): they are added on the hair.
    Float PlaneThickness(const FVec3 &direction, const Bool side_plane) const
    {
        const Float across = side_plane ? direction.z : direction.x;
        const Float length = std::sqrt(across * across + direction.y * direction.y);
        if (length < 1e-3f)
        {
            return 0.0f;
        }
        const FVec3 planar = side_plane ? FVec3(0.0f, direction.y / length, direction.z / length)
                                        : FVec3(direction.x / length, direction.y / length, 0.0f);
        const Float skull = Skull(planar);
        Float last = skull;
        Float gap = 0.0f;
        const Float step = HULL_STEP * fit.unit;
        for (Float r = skull; r <= skull + reach; r += step)
        {
            if (InsideView(fit.origin + planar * r, side_plane))
            {
                last = r;
                gap = 0.0f;
            }
            else if ((gap += step) > HULL_GAP * fit.unit)
            {
                break;
            }
        }
        return last - skull;
    }

    Bool InsideView(const FVec3 &p, const Bool side_plane) const
    {
        const FVec3 e = ToFrame(p);
        if (!side_plane)
        {
            return scan.front.IsSolid(e.x, e.y);
        }
        return std::any_of(scan.sides.begin(), scan.sides.end(),
                           [&e](const HeadSilhouette &side) { return side.IsSolid(e.z, e.y); });
    }

    // Hair in most of the 3 x 3 pixels around a point of a picture.
    static Bool Majority(const HeadSilhouette &view, const Float across, const Float up)
    {
        const Float pixel = 1.0f / view.pixelsPerUnit;
        Int32 hair = 0;
        for (Int32 dy = -1; dy <= 1; ++dy)
        {
            for (Int32 dx = -1; dx <= 1; ++dx)
            {
                hair += view.At(across + dx * pixel, up + dy * pixel) == 2 ? 1 : 0;
            }
        }
        return hair >= 5;
    }

    const HairFit &fit;
    const HeadScan &scan;
    Float reach = 0.1f;
};

// A spike of a picture's outline: its tip and where it leaves the hair (the outline without
// spikes), across the picture (X on the front, Z on a side view) and up (Y), in eye-to-mouth
// heights.
struct OutlinePeak
{
    Float across = 0.0f;
    Float up = 0.0f;
    Float length = 0.0f;
};

// Distance from `center` (across, up) to the farthest pixel of the head along a direction,
// stepping over gaps up to HULL_GAP; with `solid` of the head without spikes. Negative when
// `hair_only` and there is no hair just inside it (the face, the ears).
Float OutlineDistance(const HeadSilhouette &view, const Float center_across, const Float center_up,
                      const Float angle, const Bool solid, const Bool hair_only)
{
    const Float step = 0.5f / view.pixelsPerUnit;
    const Float da = std::sin(angle);
    const Float du = std::cos(angle);
    Float last = -1.0f;
    Float last_hair = -10.0f;
    Float gap = 0.0f;
    for (Float r = 0.0f; r < 4.0f; r += step)
    {
        const Float across = center_across + da * r;
        const Float up = center_up + du * r;
        const UInt8 value = view.At(across, up);
        if (solid ? view.IsSolid(across, up) : value != 0)
        {
            last = r;
            last_hair = value == 2 ? r : last_hair;
            gap = 0.0f;
        }
        else if ((gap += step) > HULL_GAP)
        {
            break;
        }
    }
    // The thin, lit ends of the hair can be lighter than the hair; the outline counts as hair
    // when there is hair just inside it.
    return !hair_only || last - last_hair < SPIKE_HAIR_DEPTH ? last : -1.0f;
}

// Spikes of a picture's hair outline, seen from `center` within `max_angle` of straight up:
// where the outline reaches out of the outline without spikes by at least SPIKE_PROMINENCE,
// the longest of each stretch of SPIKE_SPACING.
std::vector<OutlinePeak> FindSpikes(const HeadSilhouette &view, const Float center_across,
                                    const Float center_up, const Float max_angle)
{
    const Int32 steps = static_cast<Int32>(max_angle / SPIKE_ANGLE_STEP);
    std::vector<OutlinePeak> candidates;
    for (Int32 i = -steps; i <= steps; ++i)
    {
        const Float angle = static_cast<Float>(i) * SPIKE_ANGLE_STEP;
        const Float outline = OutlineDistance(view, center_across, center_up, angle, false, true);
        const Float solid = OutlineDistance(view, center_across, center_up, angle, true, false);
        if (outline > 0.0f && solid > 0.0f && outline - solid >= SPIKE_PROMINENCE)
        {
            candidates.push_back({center_across + std::sin(angle) * outline,
                                  center_up + std::cos(angle) * outline, outline - solid});
        }
    }
    std::sort(candidates.begin(), candidates.end(),
              [](const OutlinePeak &a, const OutlinePeak &b) { return a.length > b.length; });
    std::vector<OutlinePeak> peaks;
    for (const OutlinePeak &peak : candidates)
    {
        if (std::none_of(peaks.begin(), peaks.end(), [&peak](const OutlinePeak &other)
                         { return std::hypot(other.across - peak.across, other.up - peak.up) < SPIKE_SPACING; }))
        {
            peaks.push_back(peak);
        }
    }
    return peaks;
}

// Where across the other picture a spike at height `up` is: the middle of that picture's head
// at that height (0 without one).
Float PlaceAcross(const HeadSilhouette &view, const Float up)
{
    const Int32 y = static_cast<Int32>(view.originY - up * view.pixelsPerUnit);
    if (y < 0 || y >= view.height)
    {
        return 0.0f;
    }
    Int32 first = -1;
    Int32 last = -1;
    for (Int32 x = 0; x < view.width; ++x)
    {
        if (view.mask[static_cast<size_t>(y) * view.width + x] != 0)
        {
            first = first < 0 ? x : first;
            last = x;
        }
    }
    return first < 0 ? 0.0f : ((first + last) * 0.5f + 0.5f - view.originX) / view.pixelsPerUnit;
}

struct ShellVertex
{
    FVec3 position{0.0f, 0.0f, 0.0f};
    Float rise = 1.0f; // distance to the origin against the skull's
};
} // namespace

Float AddHairMesh(MeshBuilder &mesh, const CharacterConfig &config, const HairFit &fit)
{
    if (config.hair != HairStyle::SCAN || fit.scan == nullptr || !fit.scan->hasHair ||
        fit.head.empty() || !fit.toCharacter || !fit.skinAt)
    {
        return config.hair == HairStyle::BALD ? 1.0f : 1.05f;
    }
    const PhotoHair hair(fit);

    // Where the hair ends around the head, smoothed over neighbouring columns.
    std::array<Float, COLUMNS> hairline{};
    for (Int32 j = 0; j < COLUMNS; ++j)
    {
        hairline[static_cast<size_t>(j)] = hair.Hairline(2.0f * PI * static_cast<Float>(j) / COLUMNS);
    }
    Int32 bare = 0;
    for (const Float polar : hairline)
    {
        bare += polar < 20.0f * DEGREES ? 1 : 0;
    }
    if (bare * 2 > COLUMNS)
    {
        return 1.0f;
    }
    std::array<Float, COLUMNS> smoothed{};
    for (Int32 j = 0; j < COLUMNS; ++j)
    {
        std::array<Float, 3> window = {hairline[static_cast<size_t>((j + COLUMNS - 1) % COLUMNS)],
                                       hairline[static_cast<size_t>(j)],
                                       hairline[static_cast<size_t>((j + 1) % COLUMNS)]};
        std::sort(window.begin(), window.end());
        smoothed[static_cast<size_t>(j)] = window[1];
    }

    // The grid: the crown, then ROWS rings per column down to its hairline.
    auto make_vertex = [&](const FVec3 &direction, const Bool edge)
    {
        const Float skull = hair.Skull(direction);
        Float r = skull + std::max(hair.Thickness(direction), MIN_THICKNESS * fit.unit);
        if (edge)
        {
            r = skull + EDGE_THICKNESS * fit.unit;
        }
        return ShellVertex{fit.origin + direction * r, r / skull};
    };
    const ShellVertex crown = make_vertex(FVec3(0.0f, 1.0f, 0.0f), false);
    std::vector<std::array<ShellVertex, ROWS>> grid(COLUMNS);
    for (Int32 j = 0; j < COLUMNS; ++j)
    {
        const Float azimuth = 2.0f * PI * static_cast<Float>(j) / COLUMNS;
        const Float end = smoothed[static_cast<size_t>(j)];
        for (Int32 i = 0; i < ROWS; ++i)
        {
            const Float polar = end * static_cast<Float>(i + 1) / ROWS;
            grid[static_cast<size_t>(j)][static_cast<size_t>(i)] =
                make_vertex(Direction(azimuth, polar), i == ROWS - 1);
        }
    }

    const FVec3 interior = fit.toCharacter(fit.origin);
    FVec2 uv = GetSlotUV(ColorSlot::HAIR);
    auto point = [&](const ShellVertex &vertex)
    {
        SurfacePoint p;
        p.position = fit.toCharacter(vertex.position);
        p.uv = uv;
        p.skin = fit.skinAt(vertex.position);
        return p;
    };
    auto add = [&](const ShellVertex &a, const ShellVertex &b, const ShellVertex &c)
    {
        const FVec3 normal = math::GetCrossProduct(b.position - a.position, c.position - a.position);
        if (math::GetDotProduct(normal, normal) < 1e-14f)
        {
            return;
        }
        uv = GetSlotUV(hair.Shade((a.position + b.position + c.position) * (1.0f / 3.0f)));
        AddTriangleOutward(mesh, point(a), point(b), point(c), interior);
    };
    Float rise = crown.rise;
    for (Int32 j = 0; j < COLUMNS; ++j)
    {
        const auto &column = grid[static_cast<size_t>(j)];
        const auto &next = grid[static_cast<size_t>((j + 1) % COLUMNS)];
        add(crown, column[0], next[0]);
        for (Int32 i = 0; i + 1 < ROWS; ++i)
        {
            const size_t a = static_cast<size_t>(i);
            const size_t b = static_cast<size_t>(i + 1);
            add(column[a], column[b], next[b]);
            add(column[a], next[b], next[a]);
        }
        for (Int32 i = 0; i < ROWS / 2; ++i)
        {
            rise = std::max(rise, column[static_cast<size_t>(i)].rise);
        }
    }
    // Spikes of the outlines that the shell does not reach, from inside the hair to their tips.
    std::vector<FVec3> tips;
    const HeadScan &scan = *fit.scan;
    const FVec3 center = hair.ToFrame(fit.origin);
    if (scan.front.valid)
    {
        for (const OutlinePeak &peak : FindSpikes(scan.front, 0.0f, center.y, 110.0f * DEGREES))
        {
            const Float z = scan.sides.empty() ? center.z : PlaceAcross(scan.sides.front(), peak.up);
            tips.push_back(FVec3(peak.across, peak.up, z));
        }
    }
    if (!scan.sides.empty())
    {
        for (const OutlinePeak &peak : FindSpikes(scan.sides.front(), center.z, center.y, 130.0f * DEGREES))
        {
            const FVec3 tip(scan.front.valid ? PlaceAcross(scan.front, peak.up) : 0.0f, peak.up, peak.across);
            // A spike on both pictures is one spike.
            if (std::none_of(tips.begin(), tips.end(), [&tip](const FVec3 &other)
                             { return std::fabs(other.y - tip.y) < SPIKE_SPACING &&
                                      (std::fabs(other.x - tip.x) < SPIKE_SPACING ||
                                       std::fabs(other.z - tip.z) < SPIKE_SPACING); }))
            {
                tips.push_back(tip);
            }
        }
    }
    for (const FVec3 &frame_tip : tips)
    {
        const FVec3 tip(frame_tip.x * fit.unit, fit.eyeY + frame_tip.y * fit.unit,
                        fit.sellionZ + frame_tip.z * fit.unit);
        const FVec3 out = math::GetNormalized(tip - fit.origin);
        const Float skull = hair.Skull(out);
        const Float surface = skull + std::max(hair.Thickness(out), MIN_THICKNESS * fit.unit);
        const FVec3 base = fit.origin + out * (surface - SPIKE_SINK * fit.unit);
        const FVec3 axis = tip - base;
        const Float length = std::sqrt(math::GetDotProduct(axis, axis));
        if (length < (MIN_SPIKE_LENGTH + SPIKE_SINK) * fit.unit)
        {
            continue;
        }
        const FVec3 forward = axis * (1.0f / length);
        const FVec3 helper = std::fabs(forward.y) < 0.9f ? FVec3(0.0f, 1.0f, 0.0f) : FVec3(1.0f, 0.0f, 0.0f);
        // Thinner for shorter spikes.
        const Float radius = std::clamp(length * SPIKE_WIDTH, MIN_SPIKE_RADIUS * fit.unit, SPIKE_RADIUS * fit.unit);
        const FVec3 u = math::GetNormalized(math::GetCrossProduct(forward, helper)) * radius;
        const FVec3 v = math::GetNormalized(math::GetCrossProduct(forward, u)) * radius;
        const ShellVertex corners[4] = {{base + u, 1.0f}, {base + v, 1.0f}, {base - u, 1.0f}, {base - v, 1.0f}};
        const ShellVertex apex{tip, 1.0f};
        uv = GetSlotUV(hair.Shade(base + axis * 0.5f));
        for (Int32 k = 0; k < 4; ++k)
        {
            const ShellVertex &a = corners[k];
            const ShellVertex &b = corners[(k + 1) % 4];
            const FVec3 normal = math::GetCrossProduct(b.position - a.position, apex.position - a.position);
            AddTriangleFacing(mesh, point(a), point(b), point(apex),
                              math::GetDotProduct(normal, a.position - base) >= 0.0f ? normal : normal * -1.0f);
        }
    }
    return std::clamp(rise, 1.0f, 1.3f);
}
