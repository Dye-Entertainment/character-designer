#include "headgear_builder.h"
#include "mesh_builder_utils.h"
#include "math/evogine_math.h"

#include "compiled/warning_off.h"
#include <algorithm>
#include <array>
#include <cmath>
#include "compiled/warning_on.h"

namespace
{
constexpr Float PI = 3.14159265358979f;
constexpr Float DEGREES = PI / 180.0f;
// Sides of the hat rings, around the band.
constexpr Int32 SIDES = 16;
// Hats lean back a little: the band is higher over the forehead than at the back of the head.
constexpr Float HAT_TILT = 8.0f * DEGREES;

using Ring = std::array<FVec3, SIDES>;
using Radii = std::array<Float, SIDES>;

size_t Wrap(const Int32 index)
{
    return static_cast<size_t>((index % SIDES + SIDES) % SIDES);
}

SurfacePoint MakeHeadPoint(const FVec3 &position, const ColorSlot slot)
{
    SurfacePoint point;
    point.position = position;
    point.uv = GetSlotUV(slot);
    point.skin = RigidSkin(JointId::HEAD);
    return point;
}

void AddQuad(MeshBuilder &mesh, const FVec3 &a, const FVec3 &b, const FVec3 &c, const FVec3 &d,
             const ColorSlot slot, const FVec3 &facing)
{
    AddTriangleFacing(mesh, MakeHeadPoint(a, slot), MakeHeadPoint(b, slot),
                      MakeHeadPoint(c, slot), facing);
    AddTriangleFacing(mesh, MakeHeadPoint(a, slot), MakeHeadPoint(c, slot),
                      MakeHeadPoint(d, slot), facing);
}

// A bar from a to b (for frames and temples), `half_size` thick.
void AddBar(MeshBuilder &mesh, const FVec3 &a, const FVec3 &b, const Float half_size,
            const ColorSlot slot)
{
    const FVec3 axis = (b - a) * 0.5f;
    // math::GetNormalized gives zero below about 0.35 mm.
    if (math::GetLength(axis) < 5e-4f)
    {
        return;
    }
    const FVec3 direction = math::GetNormalized(axis);
    const FVec3 helper =
        std::fabs(direction.y) > 0.9f ? FVec3(1.0f, 0.0f, 0.0f) : FVec3(0.0f, 1.0f, 0.0f);
    const FVec3 side = math::GetNormalized(math::GetCrossProduct(direction, helper));
    const FVec3 up = math::GetCrossProduct(side, direction);
    AddOrientedBox(mesh, (a + b) * 0.5f, axis + direction * half_size, up * half_size,
                   side * half_size, slot, RigidSkin(JointId::HEAD));
}

// A tube along a path (horns), with a ring of `radii[i]` around each point.
void AddPathTube(MeshBuilder &mesh, const std::vector<FVec3> &points,
                 const std::vector<Float> &radii, const ColorSlot slot)
{
    TubeDescription tube;
    tube.sides = 6;
    tube.capStart = true;
    tube.startCapSlot = slot;
    tube.capEnd = true;
    tube.endCapSlot = slot;
    for (size_t i = 0; i < points.size(); ++i)
    {
        const FVec3 &previous = points[i == 0 ? 0 : i - 1];
        const FVec3 &next = points[std::min(i + 1, points.size() - 1)];
        const FVec3 tangent = math::GetNormalized(next - previous);
        const FVec3 helper =
            std::fabs(tangent.z) > 0.9f ? FVec3(1.0f, 0.0f, 0.0f) : FVec3(0.0f, 0.0f, 1.0f);
        const FVec3 u = math::GetNormalized(math::GetCrossProduct(tangent, helper));
        const FVec3 v = math::GetCrossProduct(tangent, u);
        TubeRing ring;
        ring.center = points[i];
        ring.axisU = u * radii[i];
        ring.axisV = v * radii[i];
        ring.skin = RigidSkin(JointId::HEAD);
        tube.rings.push_back(ring);
        if (i + 1 < points.size())
        {
            tube.bandSlots.push_back(slot);
        }
    }
    AddTube(mesh, tube);
}

// Builds a hat in a frame on the head: `up` leans back by HAT_TILT, heights are along it from
// the frame's origin (inside the head, under the front of the band), and rings around it are
// measured on the head and hair with rays.
class HatBuilder final
{
  public:
    HatBuilder(MeshBuilder &mesh, const CharacterConfig &config, const BodyMetrics &metrics,
               const HeadgearFit &fit)
        : mesh(mesh), fit(fit), metrics(metrics), size(config.hatSize),
          unit(metrics.scale * metrics.headScale)
    {
        up = FVec3(0.0f, std::cos(HAT_TILT), -std::sin(HAT_TILT));
        forward = FVec3(0.0f, std::sin(HAT_TILT), std::cos(HAT_TILT));
        clearance = 0.004f * unit;
    }

    Float Unit() const
    {
        return unit;
    }

    Float Size() const
    {
        return size;
    }

    // Places the band's front (over the forehead) at height y.
    void SetFrontHeight(const Float y)
    {
        const Float center_z = metrics.headCenter.z;
        origin = FVec3(0.0f, y + (center_z - fit.brow.z) * std::tan(HAT_TILT), center_z);
        // The highest point of the head and hair above the origin, also off the axis (the
        // crown is often behind it).
        axisTop = std::max(FarthestHit(fit.outside, origin, up), 0.0f);
        top = axisTop;
        for (const Float tilt : {15.0f * DEGREES, 30.0f * DEGREES})
        {
            for (Int32 j = 0; j < 8; ++j)
            {
                const FVec3 direction =
                    up * std::cos(tilt) + Direction(Azimuth(j * 2)) * std::sin(tilt);
                top = std::max(top, FarthestHit(fit.outside, origin, direction) * std::cos(tilt));
            }
        }
        if (axisTop <= 0.0f)
        {
            axisTop = metrics.headHalfExtents.y;
        }
        top = std::max(top, axisTop);
    }

    // Height of the top of the head (and hair) above the origin.
    Float Top() const
    {
        return top;
    }

    // How far the head and hair reach above the band where the hat rests: a crown has to be
    // at least this tall.
    Float Headroom() const
    {
        return std::max(top - rest, 0.0f);
    }

    FVec3 Direction(const Float azimuth) const
    {
        return side * std::sin(azimuth) + forward * std::cos(azimuth);
    }

    static Float Azimuth(const Int32 index)
    {
        return 2.0f * PI * static_cast<Float>(index) / SIDES;
    }

    FVec3 At(const Float height, const Float azimuth, const Float radius) const
    {
        return origin + up * height + Direction(azimuth) * radius;
    }

    // The outline of the head and hair across the frame at a height: the distance from the axis
    // to the surface on each side, without dents (a hat spans them). 0 where nothing is hit.
    Radii Section(const Float height) const
    {
        Radii radii{};
        // Above the top of the head on the axis the rays would start outside it.
        if (height >= axisTop)
        {
            return radii;
        }
        const FVec3 center = origin + up * height;
        Float sum = 0.0f;
        Int32 count = 0;
        for (Int32 j = 0; j < SIDES; ++j)
        {
            // Three rays across the side, so thin peaks of hair between sides are not missed.
            Float radius = 0.0f;
            for (const Float offset : {-1.0f / 3.0f, 0.0f, 1.0f / 3.0f})
            {
                const Float azimuth = Azimuth(j) + offset * 2.0f * PI / SIDES;
                radius = std::max(radius, FarthestHit(fit.outside, center, Direction(azimuth)));
            }
            radii[static_cast<size_t>(j)] = radius;
            if (radii[static_cast<size_t>(j)] > 0.0f)
            {
                sum += radii[static_cast<size_t>(j)];
                ++count;
            }
        }
        if (count == 0)
        {
            return radii;
        }
        for (Float &radius : radii)
        {
            radius = radius > 0.0f ? radius : sum / static_cast<Float>(count);
        }
        for (Int32 pass = 0; pass < 2; ++pass)
        {
            const Radii previous = radii;
            for (Int32 j = 0; j < SIDES; ++j)
            {
                radii[static_cast<size_t>(j)] =
                    std::max(previous[Wrap(j)],
                             0.5f * (previous[Wrap(j - 1)] + previous[Wrap(j + 1)]));
            }
        }
        return radii;
    }

    // Fits the band to the head and hair from `reference` up: on each side as far out as the
    // widest part above it (a hat has to go over that), with a little clearance. config
    // hatSize then scales the hat around the band. A smaller hat sits higher, its top on the top
    // of the head; a bigger one sits a little lower.
    const Radii &FitBand(const Float reference)
    {
        bandReference = reference;
        const Radii first = Section(reference);
        Radii widest = first;
        constexpr Int32 ROWS = 8;
        for (Int32 i = 1; i < ROWS; ++i)
        {
            const Radii section =
                Section(reference + (axisTop - reference) * static_cast<Float>(i) / ROWS);
            for (Int32 j = 0; j < SIDES; ++j)
            {
                widest[static_cast<size_t>(j)] =
                    std::max(widest[static_cast<size_t>(j)], section[static_cast<size_t>(j)]);
            }
        }
        for (Int32 j = 0; j < SIDES; ++j)
        {
            widest[static_cast<size_t>(j)] =
                std::max(widest[static_cast<size_t>(j)], 0.02f * unit) + clearance;
            band[static_cast<size_t>(j)] = size * widest[static_cast<size_t>(j)];
        }
        envelope = widest;
        const Float span = top - reference;
        rest = size < 1.0f ? reference + span * (1.0f - size)
                           : reference - 0.25f * span * (size - 1.0f);
        return band;
    }

    Float Rest() const
    {
        return rest;
    }

    // Band radius at any azimuth, between the measured sides.
    Float BandRadius(const Float azimuth) const
    {
        const Float position = azimuth / (2.0f * PI) * SIDES;
        const Int32 index = static_cast<Int32>(std::floor(position));
        const Float t = position - static_cast<Float>(index);
        return band[Wrap(index)] * (1.0f - t) + band[Wrap(index + 1)] * t;
    }

    // Radii that keep a ring at `height` above the band clear of the head and hair there:
    // the flat facets between rings cut a little inside the curved surface they span.
    Radii Clear(const Float height) const
    {
        Radii radii = Section(rest + height);
        for (Float &radius : radii)
        {
            radius = radius > 0.0f ? radius * 1.06f + 1.5f * clearance : 0.0f;
        }
        return radii;
    }

    // A ring at `height` above the band, `radius(side, band radius)` from the axis, and at
    // least `wall` clear of the head.
    template <typename TRadius>
    Ring BandRing(const Float height, TRadius radius, const Float wall = 0.0f) const
    {
        const Radii clear = Clear(height);
        Ring ring{};
        for (Int32 j = 0; j < SIDES; ++j)
        {
            const size_t k = static_cast<size_t>(j);
            ring[k] = At(rest + height, Azimuth(j),
                         std::max(radius(j, band[k]), clear[k] + wall));
        }
        return ring;
    }

    Ring BandRing(const Float height, const Float scale, const Float offset) const
    {
        return BandRing(
            height, [&](Int32, const Float radius) { return radius * scale + offset; }, offset
        );
    }

    // A ring of a dome that follows the head and hair: the section `t` above the band's
    // reference height, scaled like the band, `thickness` outside it.
    Ring ShellRing(const Float t, const Float thickness, const Radii &fallback) const
    {
        const Radii section = Section(bandReference + t);
        const Radii clear = Clear(size * t);
        Ring ring{};
        for (Int32 j = 0; j < SIDES; ++j)
        {
            const size_t k = static_cast<size_t>(j);
            Float radius = section[k] > 0.0f ? section[k] : fallback[k] * 0.5f;
            radius = std::min(radius * 1.04f + clearance, envelope[k]) * size;
            ring[k] = At(rest + size * t, Azimuth(j), std::max(radius, clear[k]) + thickness);
        }
        return ring;
    }

    // A dome over the head from the band up: returns its bottom ring and the apex. `skirt` is
    // how far a cuff or rim covers it above the band: its slices start above that.
    Ring AddDome(const Float thickness, const ColorSlot slot, FVec3 &apex, const Float skirt = 0.0f)
    {
        // Slices up to the top of the head on the axis; the apex covers what is above.
        const Float span = axisTop - bandReference;
        constexpr std::array<Float, 7> rows{0.0f, 0.22f, 0.42f, 0.6f, 0.74f, 0.86f, 0.94f};
        std::array<Ring, rows.size()> rings{};
        Radii previous = band;
        for (size_t i = 0; i < rows.size(); ++i)
        {
            const Float start = std::min(skirt / size, 0.5f * span);
            const Float t = i == 0 ? 0.0f : start + rows[i] * (span - start);
            rings[i] = ShellRing(t, thickness, previous);
            for (Int32 j = 0; j < SIDES; ++j)
            {
                const FVec3 offset =
                    rings[i][static_cast<size_t>(j)] - (origin + up * (rest + size * t));
                previous[static_cast<size_t>(j)] = math::GetLength(offset);
            }
            if (i == 0)
            {
                // The bottom of the dome is the band, so the dome sits where the band rests.
                rings[0] = BandRing(0.0f, 1.0f, thickness);
            }
        }
        for (size_t i = 0; i + 1 < rows.size(); ++i)
        {
            AddBand(rings[i], rings[i + 1], slot);
        }
        // The crown of the dome, from rays tilted from straight up: it follows the top of the
        // head also where that is off the axis (usually behind it).
        constexpr Float CROWN_TILT = 20.0f * DEGREES;
        const FVec3 reference = origin + up * bandReference;
        const FVec3 center = origin + up * rest;
        Ring crown{};
        for (Int32 j = 0; j < SIDES; ++j)
        {
            const size_t k = static_cast<size_t>(j);
            const FVec3 direction =
                up * std::cos(CROWN_TILT) + Direction(Azimuth(j)) * std::sin(CROWN_TILT);
            const Float distance =
                std::max(size * std::max(FarthestHit(fit.outside, reference, direction), 0.0f),
                         FarthestHit(fit.outside, center, direction)) *
                    1.03f +
                thickness + 2.0f * clearance;
            crown[k] = center + direction * distance;
            // Never below the last slice, so the dome does not fold.
            const Float lowest = math::GetDotProduct(rings.back()[k] - center, up) + 0.002f * unit;
            const Float height = math::GetDotProduct(crown[k] - center, up);
            if (height < lowest)
            {
                crown[k] = crown[k] + up * (lowest - height);
            }
        }
        AddBand(rings.back(), crown, slot);
        Float crown_height = 0.0f;
        for (const FVec3 &point : crown)
        {
            crown_height = std::max(crown_height, math::GetDotProduct(point - center, up));
        }
        apex = center + up * std::max({size * (top - bandReference) + 2.0f * clearance + thickness,
                                       top - rest + 2.0f * clearance + thickness,
                                       crown_height + 0.004f * unit});
        AddFan(crown, apex, slot, up);
        return rings[0];
    }

    // Quads between two rings, facing away from the hat's axis.
    void AddBand(const Ring &a, const Ring &b, const ColorSlot slot, const Float facing = 1.0f)
    {
        const FVec3 center = origin + up * rest;
        for (Int32 j = 0; j < SIDES; ++j)
        {
            const FVec3 &a0 = a[Wrap(j)];
            const FVec3 &a1 = a[Wrap(j + 1)];
            const FVec3 &b1 = b[Wrap(j + 1)];
            const FVec3 &b0 = b[Wrap(j)];
            const FVec3 middle = (a0 + a1 + b1 + b0) * 0.25f;
            const FVec3 radial = middle - (center + up * math::GetDotProduct(middle - center, up));
            AddQuad(mesh, a0, a1, b1, b0, slot, radial * facing);
        }
    }

    // Quads between two rings facing along `facing` (brims, lips).
    void AddFlat(const Ring &a, const Ring &b, const ColorSlot slot, const FVec3 &facing)
    {
        for (Int32 j = 0; j < SIDES; ++j)
        {
            AddQuad(mesh, a[Wrap(j)], a[Wrap(j + 1)], b[Wrap(j + 1)], b[Wrap(j)], slot, facing);
        }
    }

    void AddFan(const Ring &ring, const FVec3 &apex, const ColorSlot slot, const FVec3 &facing)
    {
        for (Int32 j = 0; j < SIDES; ++j)
        {
            AddTriangleFacing(mesh, MakeHeadPoint(apex, slot), MakeHeadPoint(ring[Wrap(j)], slot),
                              MakeHeadPoint(ring[Wrap(j + 1)], slot), facing);
        }
    }

    // A brim around the band, `width` wide; `lift(azimuth)` raises its edge (curled sides).
    template <typename TLift>
    void AddBrim(const Float width, const Float thickness, const ColorSlot slot, TLift lift)
    {
        Ring inner_top{};
        Ring outer_top{};
        Ring inner_bottom{};
        Ring outer_bottom{};
        for (Int32 j = 0; j < SIDES; ++j)
        {
            const size_t k = static_cast<size_t>(j);
            const Float azimuth = Azimuth(j);
            const Float edge = lift(azimuth);
            inner_top[k] = At(rest, azimuth, band[k] * 0.97f);
            inner_bottom[k] = inner_top[k] - up * thickness;
            outer_top[k] = At(rest + edge, azimuth, band[k] + width);
            outer_bottom[k] = outer_top[k] - up * thickness;
        }
        AddFlat(inner_top, outer_top, slot, up);
        AddFlat(inner_bottom, outer_bottom, slot, -up);
        AddBand(outer_bottom, outer_top, slot);
    }

    // The peak of a cap over the forehead.
    void AddBill(const Float length, const Float thickness, const ColorSlot slot)
    {
        constexpr Int32 COLUMNS = 8;
        constexpr Float SPAN = 72.0f * DEGREES;
        std::array<FVec3, COLUMNS + 1> inner{};
        std::array<FVec3, COLUMNS + 1> outer{};
        for (Int32 c = 0; c <= COLUMNS; ++c)
        {
            const Float azimuth = -SPAN + 2.0f * SPAN * static_cast<Float>(c) / COLUMNS;
            const Float along = std::sqrt(std::max(std::cos(azimuth / SPAN * PI * 0.5f), 0.0f));
            const Float reach = length * (0.08f + 0.92f * along);
            const Float base = azimuth < 0.0f ? azimuth + 2.0f * PI : azimuth;
            inner[static_cast<size_t>(c)] = At(rest, azimuth, BandRadius(base) * 0.97f);
            const FVec3 out = math::GetNormalized(Direction(azimuth) + forward * 0.8f);
            outer[static_cast<size_t>(c)] =
                inner[static_cast<size_t>(c)] + out * reach - up * (0.22f * reach);
        }
        const FVec3 top_facing = up + forward * 0.25f;
        for (Int32 c = 0; c < COLUMNS; ++c)
        {
            const size_t a = static_cast<size_t>(c);
            const size_t b = static_cast<size_t>(c + 1);
            const FVec3 drop = -up * thickness;
            AddQuad(mesh, inner[a], inner[b], outer[b], outer[a], slot, top_facing);
            AddQuad(mesh, inner[a] + drop, inner[b] + drop, outer[b] + drop, outer[a] + drop, slot,
                    -top_facing);
            const FVec3 rim = (outer[a] + outer[b]) * 0.5f - (inner[a] + inner[b]) * 0.5f;
            AddQuad(mesh, outer[a], outer[b], outer[b] + drop, outer[a] + drop, slot, rim);
        }
    }

    FVec3 Up() const
    {
        return up;
    }


  private:
    MeshBuilder &mesh;
    const HeadgearFit &fit;
    const BodyMetrics &metrics;
    Float size = 1.0f;
    Float unit = 1.0f;
    Float clearance = 0.004f;
    FVec3 up{0.0f, 1.0f, 0.0f};
    FVec3 forward{0.0f, 0.0f, 1.0f};
    FVec3 side{1.0f, 0.0f, 0.0f};
    FVec3 origin{0.0f, 0.0f, 0.0f};
    Float top = 0.1f;     // highest point of the head and hair, also off the axis
    Float axisTop = 0.1f; // top of the head and hair on the axis
    Float bandReference = 0.0f;
    Float rest = 0.0f;
    Radii band{};
    Radii envelope{};
};
} // namespace

void AddHatMesh(MeshBuilder &mesh, const CharacterConfig &config, const BodyMetrics &metrics,
                const HeadgearFit &fit)
{
    if (config.hat == HatStyle::NONE || fit.outside.empty())
    {
        return;
    }
    HatBuilder hat(mesh, config, metrics, fit);
    const Float u = hat.Unit();
    const Float z = hat.Size();
    const Float brow = fit.brow.y;
    const Float forehead = std::max(fit.hairline.y - brow, 0.02f * u);
    const FVec3 up = hat.Up();

    switch (config.hat)
    {
    case HatStyle::NONE:
        break;
    case HatStyle::CAP:
    {
        hat.SetFrontHeight(brow + 0.55f * forehead);
        hat.FitBand(0.0f);
        FVec3 apex;
        hat.AddDome(0.006f * u, ColorSlot::HAT, apex);
        hat.AddBill(0.075f * u * z, 0.005f * u, ColorSlot::HAT_SECONDARY);
        AddBox(mesh, apex, FVec3(0.009f, 0.005f, 0.009f) * (u * z), ColorSlot::HAT_SECONDARY,
               RigidSkin(JointId::HEAD));
        break;
    }
    case HatStyle::BEANIE:
    {
        hat.SetFrontHeight(brow + 0.3f * forehead);
        hat.FitBand(0.0f);
        FVec3 apex;
        const Float knit = 0.009f * u;
        const Float cuff = 0.016f * u;
        const Float cuff_height = 0.042f * u * z;
        hat.AddDome(knit, ColorSlot::HAT, apex, cuff_height);
        // The folded cuff.
        const Ring dome_bottom = hat.BandRing(0.0f, 1.0f, knit);
        const Ring cuff_bottom = hat.BandRing(-0.004f * u, 1.0f, cuff);
        const Ring cuff_top = hat.BandRing(cuff_height, 0.985f, cuff);
        const Ring dome_at_top = hat.BandRing(cuff_height, 0.97f, knit);
        hat.AddBand(cuff_bottom, cuff_top, ColorSlot::HAT_SECONDARY);
        hat.AddFlat(dome_bottom, cuff_bottom, ColorSlot::HAT_SECONDARY, -up);
        hat.AddFlat(cuff_top, dome_at_top, ColorSlot::HAT_SECONDARY, up);
        CubeSphereDescription pompom;
        const Float radius = 0.03f * u * z;
        pompom.center = apex + up * (radius * 0.75f);
        pompom.axisX = FVec3(radius, 0.0f, 0.0f);
        pompom.axisY = FVec3(0.0f, radius, 0.0f);
        pompom.axisZ = FVec3(0.0f, 0.0f, radius);
        pompom.subdivisions = 2;
        pompom.roundness = 1.0f;
        pompom.slot = ColorSlot::HAT_SECONDARY;
        pompom.skin = RigidSkin(JointId::HEAD);
        AddCubeSphere(mesh, pompom);
        break;
    }
    case HatStyle::TOPHAT:
    {
        hat.SetFrontHeight(brow + 0.62f * forehead);
        hat.FitBand(0.0f);
        const Float wall = 0.004f * u;
        hat.AddBrim(0.05f * u * z, 0.006f * u,
                    ColorSlot::HAT, [&](const Float azimuth)
                    { return 0.016f * u * z * std::pow(std::sin(azimuth), 2.0f); });
        const Float height = std::max(0.22f * u * z, hat.Headroom() + 0.03f * u);
        const Float ribbon = 0.04f * u * z;
        const Ring base = hat.BandRing(0.0f, 1.0f, wall);
        const Ring ribbon_top = hat.BandRing(ribbon, 1.01f, wall);
        const Ring crown_top = hat.BandRing(height, 1.06f, wall);
        hat.AddBand(base, ribbon_top, ColorSlot::HAT_SECONDARY);
        hat.AddBand(ribbon_top, crown_top, ColorSlot::HAT);
        FVec3 middle(0.0f, 0.0f, 0.0f);
        for (const FVec3 &point : crown_top)
        {
            middle = middle + point / static_cast<Float>(SIDES);
        }
        hat.AddFan(crown_top, middle, ColorSlot::HAT, up);
        break;
    }
    case HatStyle::COWBOY:
    {
        hat.SetFrontHeight(brow + 0.55f * forehead);
        hat.FitBand(0.0f);
        const Float wall = 0.004f * u;
        hat.AddBrim(0.085f * u * z, 0.006f * u, ColorSlot::HAT,
                    [&](const Float azimuth)
                    {
                        const Float s = std::sin(azimuth);
                        const Float c = std::cos(azimuth);
                        return u * z * (0.042f * s * s - 0.01f * c * c);
                    });
        // Tall enough for the head and hair under the crease.
        const Float height = std::max(0.13f * u * z, hat.Headroom() + 0.04f * u);
        const Ring base = hat.BandRing(0.0f, 1.0f, wall);
        const Ring ribbon_top = hat.BandRing(0.03f * u * z, 0.99f, wall);
        // The crown narrows to the top, pinched at the sides.
        const Ring crown_top = hat.BandRing(height, [&](const Int32 j, const Float radius)
        {
            const Float s = std::sin(HatBuilder::Azimuth(j));
            return radius * (0.9f - 0.12f * s * s) + wall;
        }, wall);
        hat.AddBand(base, ribbon_top, ColorSlot::HAT_SECONDARY);
        hat.AddBand(ribbon_top, crown_top, ColorSlot::HAT);
        // A crease along the top.
        FVec3 middle(0.0f, 0.0f, 0.0f);
        for (const FVec3 &point : crown_top)
        {
            middle = middle + point / static_cast<Float>(SIDES);
        }
        hat.AddFan(crown_top, middle - up * (0.025f * u * z), ColorSlot::HAT, up);
        break;
    }
    case HatStyle::WIZARD:
    {
        hat.SetFrontHeight(brow + 0.6f * forehead);
        hat.FitBand(0.0f);
        const Float wall = 0.004f * u;
        hat.AddBrim(0.06f * u * z, 0.005f * u, ColorSlot::HAT,
                    [&](Float) { return -0.008f * u * z; });
        struct ConeRow
        {
            Float height;
            Float scale;
            Float back;
            ColorSlot slot;
        };
        const ConeRow rows[] = {
            {0.0f, 1.0f, 0.0f, ColorSlot::HAT_SECONDARY},
            {0.035f, 0.97f, 0.0f, ColorSlot::HAT},
            {0.07f, 0.88f, 0.002f, ColorSlot::HAT},
            {0.11f, 0.78f, 0.006f, ColorSlot::HAT},
            {0.15f, 0.68f, 0.012f, ColorSlot::HAT},
            {0.21f, 0.54f, 0.025f, ColorSlot::HAT},
            {0.27f, 0.4f, 0.045f, ColorSlot::HAT},
            {0.36f, 0.17f, 0.095f, ColorSlot::HAT},
            {0.42f, 0.02f, 0.16f, ColorSlot::HAT}
        };
        // The cone is stretched to clear tall hair, and bends back only above the head.
        const Float stretch = std::max(1.0f, (hat.Headroom() + 0.04f * u) / (0.15f * u * z));
        std::vector<Ring> rings;
        for (const ConeRow &row : rows)
        {
            const Float height = row.height * u * z * stretch;
            Ring ring = hat.BandRing(height, row.scale, wall);
            const Float above = std::clamp((height - hat.Headroom()) / (0.05f * u), 0.0f, 1.0f);
            const FVec3 bend = FVec3(0.0f, -0.25f * row.back, -row.back) * (u * z * above);
            for (FVec3 &point : ring)
            {
                point = point + bend;
            }
            rings.push_back(ring);
        }
        for (size_t i = 0; i + 1 < rings.size(); ++i)
        {
            hat.AddBand(rings[i], rings[i + 1], rows[i].slot);
        }
        break;
    }
    case HatStyle::CROWN:
    {
        hat.SetFrontHeight(fit.hairline.y + 0.1f * forehead);
        hat.FitBand(0.0f);
        const Float wall = 0.003f * u;
        const Float height = 0.045f * u * z;
        const Ring bottom = hat.BandRing(0.0f, 1.0f, wall);
        const Ring top = hat.BandRing(height, 1.07f, wall);
        hat.AddBand(bottom, top, ColorSlot::HAT);
        hat.AddBand(bottom, top, ColorSlot::HAT, -1.0f);
        // Points on every other side of the rim.
        for (Int32 j = 0; j < SIDES; j += 2)
        {
            const FVec3 &left = top[Wrap(j - 1)];
            const FVec3 &right = top[Wrap(j + 1)];
            const FVec3 &center = top[Wrap(j)];
            const FVec3 outward = center - (left + right) * 0.5f;
            const FVec3 tip = center + up * (0.042f * u * z) + outward * 0.6f;
            for (const Float facing : {1.0f, -1.0f})
            {
                AddTriangleFacing(mesh, MakeHeadPoint(left, ColorSlot::HAT),
                                  MakeHeadPoint(right, ColorSlot::HAT),
                                  MakeHeadPoint(tip, ColorSlot::HAT), outward * facing);
            }
            AddBox(mesh, tip, FVec3(0.004f, 0.004f, 0.004f) * (u * z), ColorSlot::HAT_SECONDARY,
                   RigidSkin(JointId::HEAD));
        }
        const FVec3 gem = (bottom[0] + top[0]) * 0.5f;
        AddBox(mesh, gem, FVec3(0.011f, 0.011f, 0.005f) * (u * z), ColorSlot::HAT_SECONDARY,
               RigidSkin(JointId::HEAD));
        break;
    }
    case HatStyle::VIKING:
    {
        hat.SetFrontHeight(brow + 0.38f * forehead);
        hat.FitBand(0.0f);
        FVec3 apex;
        const Float shell = 0.012f * u;
        hat.AddDome(shell, ColorSlot::HAT, apex, 0.03f * u * z);
        const Float rim = 0.02f * u;
        const Ring dome_bottom = hat.BandRing(0.0f, 1.0f, shell);
        const Ring rim_bottom = hat.BandRing(-0.004f * u, 1.0f, rim);
        const Ring rim_top = hat.BandRing(0.03f * u * z, 0.985f, rim);
        const Ring dome_at_top = hat.BandRing(0.03f * u * z, 0.97f, shell);
        hat.AddBand(rim_bottom, rim_top, ColorSlot::HAT_SECONDARY);
        hat.AddFlat(dome_bottom, rim_bottom, ColorSlot::HAT_SECONDARY, -up);
        hat.AddFlat(rim_top, dome_at_top, ColorSlot::HAT_SECONDARY, up);
        // Horns out of the sides of the helmet.
        const Float height = 0.3f * hat.Top();
        for (const Float side : {1.0f, -1.0f})
        {
            const Float azimuth = side * PI * 0.5f;
            const Float radius = hat.BandRadius(side > 0.0f ? azimuth : azimuth + 2.0f * PI);
            const FVec3 base = hat.At(hat.Rest() + z * height, azimuth, radius * 0.92f + shell);
            const FVec3 x(side, 0.0f, 0.0f);
            const Float s = u * z;
            AddPathTube(mesh,
                        {base - x * (0.012f * s), base + x * (0.03f * s) + up * (0.008f * s),
                         base + x * (0.06f * s) + up * (0.05f * s),
                         base + x * (0.068f * s) + up * (0.1f * s)},
                        {0.024f * s, 0.022f * s, 0.013f * s, 0.002f * s}, ColorSlot::WHITE);
        }
        break;
    }
    case HatStyle::PARTY:
    {
        hat.SetFrontHeight(brow + 0.55f * forehead);
        hat.FitBand(0.72f * hat.Top());
        const Float height = 0.22f * u * z;
        std::vector<Ring> rings;
        constexpr Int32 STEPS = 4;
        for (Int32 i = 0; i <= STEPS; ++i)
        {
            const Float t = static_cast<Float>(i) / STEPS;
            rings.push_back(hat.BandRing(height * t, (1.0f - t) * 0.98f, 0.002f * u));
        }
        for (Int32 i = 0; i < STEPS; ++i)
        {
            hat.AddBand(rings[static_cast<size_t>(i)], rings[static_cast<size_t>(i + 1)],
                        i % 2 == 0 ? ColorSlot::HAT : ColorSlot::HAT_SECONDARY);
        }
        FVec3 base_center(0.0f, 0.0f, 0.0f);
        FVec3 tip(0.0f, 0.0f, 0.0f);
        for (Int32 j = 0; j < SIDES; ++j)
        {
            base_center = base_center + rings.front()[static_cast<size_t>(j)] / static_cast<Float>(SIDES);
            tip = tip + rings.back()[static_cast<size_t>(j)] / static_cast<Float>(SIDES);
        }
        hat.AddFan(rings.front(), base_center, ColorSlot::HAT, -up);
        AddBox(mesh, tip + up * (0.01f * u * z), FVec3(0.016f, 0.016f, 0.016f) * (u * z),
               ColorSlot::HAT_SECONDARY, RigidSkin(JointId::HEAD));
        break;
    }
    }
}

namespace
{
// Outline of a lens in its own frame: x away from the nose, y up, in lens half widths.
std::vector<FVec2> LensOutline(const GlassesStyle style)
{
    std::vector<FVec2> points;
    auto chamfered = [&points](const Float top_width, const Float bottom_width, const Float top,
                               const Float bottom, const Float corner)
    {
        // Counterclockwise seen from the front of the lens, starting at the outer top.
        points = {
            {top_width - corner, top},     {-top_width + corner, top},
            {-top_width, top - corner},    {-bottom_width, bottom + corner},
            {-bottom_width + corner, bottom}, {bottom_width - corner, bottom},
            {bottom_width, bottom + corner},  {top_width, top - corner}
        };
    };
    switch (style)
    {
    case GlassesStyle::ROUND:
        for (Int32 i = 0; i < 12; ++i)
        {
            const Float angle = PI * 0.5f + 2.0f * PI * static_cast<Float>(i) / 12.0f;
            points.push_back({0.8f * std::cos(angle), 0.8f * std::sin(angle)});
        }
        break;
    case GlassesStyle::SUNGLASSES:
        chamfered(1.08f, 0.94f, 0.62f, -0.62f, 0.22f);
        break;
    case GlassesStyle::AVIATOR:
        // A teardrop: a straight brow line, the bottom hanging down towards the nose.
        for (Int32 i = 0; i < 14; ++i)
        {
            const Float angle = 2.0f * PI * static_cast<Float>(i) / 14.0f;
            const Float s = std::sin(angle);
            const Float x = std::cos(angle) - (s < 0.0f ? 0.18f * -s : 0.0f);
            points.push_back({x * 1.02f, s * (s > 0.0f ? 0.5f : 0.88f)});
        }
        break;
    default:
        chamfered(1.0f, 1.0f, 0.58f, -0.62f, 0.16f);
        break;
    }
    return points;
}

class GlassesBuilder final
{
  public:
    GlassesBuilder(MeshBuilder &mesh, const BodyMetrics &metrics, const HeadgearFit &fit)
        : mesh(mesh), metrics(metrics), fit(fit), unit(metrics.scale * metrics.headScale)
    {
    }

    // How far forward the face is at (x, y): rays from the middle of the head forward.
    Float FaceDepth(const Float x, const Float y) const
    {
        // A few rays side by side: one on the middle of the face can slip between triangles.
        Float depth = -1e9f;
        for (const Float offset : {-0.003f, 0.0f, 0.003f})
        {
            const FVec3 start(x + offset * unit, y, metrics.headCenter.z);
            const Float distance = FarthestHit(fit.head, start, FVec3(0.0f, 0.0f, 1.0f));
            if (distance > 0.0f)
            {
                depth = std::max(depth, start.z + distance);
            }
        }
        return depth > -1e8f ? depth : fit.bridge.z;
    }

    // The side of the head at (y, z), for the temples.
    Float HeadSide(const Float side, const Float y, const Float z, const Float fallback) const
    {
        const Float distance = FarthestHit(fit.head, FVec3(0.0f, y, z), FVec3(side, 0.0f, 0.0f));
        return distance > 0.0f ? distance : fallback;
    }

    // A temple from the hinge back along the side of the head to behind the ear.
    void AddTemple(const FVec3 &hinge, const Float side, const Float bar)
    {
        const Float end_z = metrics.headCenter.z - 0.25f * metrics.headHalfExtents.z;
        std::vector<FVec3> path{hinge};
        Float previous = std::fabs(hinge.x);
        constexpr Int32 STEPS = 4;
        for (Int32 i = 1; i <= STEPS; ++i)
        {
            const Float t = static_cast<Float>(i) / STEPS;
            const Float z = hinge.z - 0.012f * unit + (end_z - hinge.z + 0.012f * unit) * t;
            Float x = HeadSide(side, hinge.y, z, previous) + 0.004f * unit;
            if (i == 1)
            {
                x = std::max(x, std::fabs(hinge.x));
            }
            previous = x;
            path.push_back(FVec3(side * x, hinge.y, z));
        }
        const FVec3 last = path.back();
        path.push_back(last + FVec3(0.0f, -0.022f * unit, -0.012f * unit));
        for (size_t i = 0; i + 1 < path.size(); ++i)
        {
            AddBar(mesh, path[i], path[i + 1], bar, ColorSlot::FRAME);
        }
    }

    // A lens frame (and a tinted lens) around `outline` (points in the lens plane).
    void AddFrame(const std::vector<FVec3> &outline, const FVec3 &center, const FVec3 &normal,
                  const Float width, const Float depth, const Bool lens)
    {
        const size_t count = outline.size();
        std::vector<FVec3> inner_front(count);
        std::vector<FVec3> inner_back(count);
        std::vector<FVec3> outer_front(count);
        std::vector<FVec3> outer_back(count);
        const FVec3 front = normal * (depth * 0.5f);
        for (size_t i = 0; i < count; ++i)
        {
            const FVec3 radial = outline[i] - center;
            const Float length = std::max(math::GetLength(radial), 1e-5f);
            const FVec3 outer = outline[i] + radial * (width / length);
            inner_front[i] = outline[i] + front;
            inner_back[i] = outline[i] - front;
            outer_front[i] = outer + front;
            outer_back[i] = outer - front;
        }
        for (size_t i = 0; i < count; ++i)
        {
            const size_t j = (i + 1) % count;
            const FVec3 radial = (outline[i] + outline[j]) * 0.5f - center;
            AddQuad(mesh, inner_front[i], inner_front[j], outer_front[j], outer_front[i],
                    ColorSlot::FRAME, normal);
            AddQuad(mesh, inner_back[i], inner_back[j], outer_back[j], outer_back[i],
                    ColorSlot::FRAME, -normal);
            AddQuad(mesh, outer_front[i], outer_front[j], outer_back[j], outer_back[i],
                    ColorSlot::FRAME, radial);
            AddQuad(mesh, inner_front[i], inner_front[j], inner_back[j], inner_back[i],
                    ColorSlot::FRAME, -radial);
            if (lens)
            {
                for (const Float facing : {1.0f, -1.0f})
                {
                    AddTriangleFacing(mesh, MakeHeadPoint(center, ColorSlot::LENS),
                                      MakeHeadPoint(outline[i], ColorSlot::LENS),
                                      MakeHeadPoint(outline[j], ColorSlot::LENS),
                                      normal * facing);
                }
            }
        }
    }

    void AddGlasses(const GlassesStyle style)
    {
        const Float spacing = std::max(std::fabs(fit.leftEye.x - fit.rightEye.x), 0.03f * unit);
        const Float half_width = spacing * (style == GlassesStyle::ROUND ? 0.4f : 0.44f);
        const Float wrap = 7.0f * DEGREES;
        const Bool tinted = style == GlassesStyle::SUNGLASSES || style == GlassesStyle::AVIATOR;
        const Float frame = unit * (style == GlassesStyle::AVIATOR     ? 0.0028f
                                    : style == GlassesStyle::SUNGLASSES ? 0.0065f
                                                                         : 0.0045f);
        const Float depth = 0.004f * unit;
        const std::vector<FVec2> shape = LensOutline(style);

        std::array<FVec3, 2> inner_top{};
        std::array<FVec3, 2> inner_bottom{};
        for (Int32 lens = 0; lens < 2; ++lens)
        {
            const FVec3 &eye = lens == 0 ? fit.leftEye : fit.rightEye;
            const Float side = eye.x >= 0.0f ? 1.0f : -1.0f;
            // x of the lens frame points away from the nose and back with the wrap.
            const FVec3 axis_x(side * std::cos(wrap), 0.0f, -std::sin(wrap));
            const FVec3 axis_y(0.0f, 1.0f, 0.0f);
            const FVec3 normal(side * std::sin(wrap), 0.0f, std::cos(wrap));
            // In front of the face under the lens (but the nose, where the lens rests).
            Float center_z = -1e9f;
            for (const FVec2 &p : shape)
            {
                const Float x = eye.x + side * p.x * half_width;
                const Float y = eye.y + p.y * half_width;
                if (p.x < -0.4f && p.y < -0.1f)
                {
                    continue;
                }
                center_z = std::max(center_z, FaceDepth(x, y) + 0.008f * unit +
                                                  p.x * half_width * std::sin(wrap));
            }
            center_z = std::max(center_z, FaceDepth(eye.x, eye.y) + 0.01f * unit);
            const FVec3 center(eye.x, eye.y, center_z);
            std::vector<FVec3> outline;
            for (const FVec2 &p : shape)
            {
                outline.push_back(center + axis_x * (p.x * half_width) + axis_y * (p.y * half_width));
            }
            if (side < 0.0f)
            {
                std::reverse(outline.begin(), outline.end());
            }
            AddFrame(outline, center, normal, frame, depth, tinted);

            // The hinge at the outer top corner, the temple back to the ear.
            const FVec3 hinge = center + axis_x * (half_width * 1.02f + frame) +
                                axis_y * (0.32f * half_width) - normal * (depth * 0.5f);
            AddTemple(hinge, side, 0.0022f * unit);

            const Int32 index = side > 0.0f ? 0 : 1;
            inner_top[static_cast<size_t>(index)] =
                center - axis_x * (half_width * (style == GlassesStyle::ROUND ? 0.72f : 0.96f)) +
                axis_y * (0.3f * half_width);
            inner_bottom[static_cast<size_t>(index)] =
                center - axis_x * (half_width * 0.98f) + axis_y * (0.52f * half_width);
        }
        AddBar(mesh, inner_top[0], inner_top[1], 0.0024f * unit, ColorSlot::FRAME);
        if (style == GlassesStyle::AVIATOR)
        {
            AddBar(mesh, inner_bottom[0], inner_bottom[1], 0.0018f * unit, ColorSlot::FRAME);
        }
    }

    // One wraparound shield over both eyes, under a thin frame.
    void AddVisor()
    {
        const Float spacing = std::max(std::fabs(fit.leftEye.x - fit.rightEye.x), 0.03f * unit);
        const Float eye_y = (fit.leftEye.y + fit.rightEye.y) * 0.5f;
        const Float half = spacing * 0.5f + spacing * 0.5f;
        const Float top = eye_y + 0.3f * spacing;
        const Float bottom = eye_y - 0.3f * spacing;
        const Float curve = 5.0f / unit;
        constexpr Int32 COLUMNS = 10;
        Float center_z = -1e9f;
        for (Int32 c = 0; c <= COLUMNS; ++c)
        {
            const Float x = -half + 2.0f * half * static_cast<Float>(c) / COLUMNS;
            for (const Float y : {top, eye_y, bottom})
            {
                if (std::fabs(x) < 0.2f * spacing && y < eye_y)
                {
                    continue; // the nose
                }
                center_z = std::max(center_z, FaceDepth(x, y) + 0.009f * unit + curve * x * x);
            }
        }
        std::array<FVec3, COLUMNS + 1> upper{};
        std::array<FVec3, COLUMNS + 1> lower{};
        std::array<FVec3, COLUMNS + 1> rim{};
        for (Int32 c = 0; c <= COLUMNS; ++c)
        {
            const Float x = -half + 2.0f * half * static_cast<Float>(c) / COLUMNS;
            const Float z = center_z - curve * x * x;
            // A notch for the nose in the middle of the bottom edge.
            const Float notch = 0.12f * spacing *
                                std::max(0.0f, 1.0f - std::fabs(x) / (0.22f * spacing));
            upper[static_cast<size_t>(c)] = FVec3(x, top, z);
            lower[static_cast<size_t>(c)] = FVec3(x, bottom + notch, z);
            rim[static_cast<size_t>(c)] = FVec3(x, top + 0.007f * unit, z);
        }
        const FVec3 back(0.0f, 0.0f, 0.0025f * unit);
        for (Int32 c = 0; c < COLUMNS; ++c)
        {
            const size_t a = static_cast<size_t>(c);
            const size_t b = static_cast<size_t>(c + 1);
            // Not normalized: math::GetNormalized gives zero for vectors this short.
            const FVec3 facing =
                math::GetCrossProduct(upper[b] - upper[a], lower[a] - upper[a]);
            const FVec3 out = facing.z >= 0.0f ? facing : -facing;
            AddQuad(mesh, upper[a], upper[b], lower[b], lower[a], ColorSlot::LENS, out);
            AddQuad(mesh, upper[a] - back, upper[b] - back, lower[b] - back, lower[a] - back,
                    ColorSlot::LENS, -out);
            AddQuad(mesh, lower[a], lower[b], lower[b] - back, lower[a] - back, ColorSlot::LENS,
                    FVec3(0.0f, -1.0f, 0.0f));
            AddQuad(mesh, rim[a], rim[b], upper[b], upper[a], ColorSlot::FRAME, out);
            AddQuad(mesh, rim[a] - back, rim[b] - back, upper[b] - back, upper[a] - back,
                    ColorSlot::FRAME, -out);
            AddQuad(mesh, rim[a], rim[b], rim[b] - back, rim[a] - back, ColorSlot::FRAME,
                    FVec3(0.0f, 1.0f, 0.0f));
        }
        for (const Int32 c : {0, COLUMNS})
        {
            const FVec3 &edge = rim[static_cast<size_t>(c)];
            const Float side = edge.x >= 0.0f ? 1.0f : -1.0f;
            const FVec3 hinge(edge.x, (top + edge.y) * 0.5f, edge.z - 0.0025f * unit);
            AddTemple(hinge, side, 0.0026f * unit);
        }
    }

  private:
    MeshBuilder &mesh;
    const BodyMetrics &metrics;
    const HeadgearFit &fit;
    Float unit = 1.0f;
};
} // namespace

void AddGlassesMesh(MeshBuilder &mesh, const CharacterConfig &config, const BodyMetrics &metrics,
                    const HeadgearFit &fit)
{
    if (config.glasses == GlassesStyle::NONE || fit.head.empty())
    {
        return;
    }
    GlassesBuilder builder(mesh, metrics, fit);
    if (config.glasses == GlassesStyle::VISOR)
    {
        builder.AddVisor();
    }
    else
    {
        builder.AddGlasses(config.glasses);
    }
}
