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

FVec3 Lerp(const FVec3 &a, const FVec3 &b, const Float t)
{
    return a + (b - a) * t;
}

SurfacePoint MakePoint(const FVec3 &position, const FVec2 &uv, const SkinWeights &skin)
{
    SurfacePoint point;
    point.position = position;
    point.uv = uv;
    point.skin = skin;
    return point;
}

void PushTriangle(
    MeshBuilder &builder, const SurfacePoint &a, const SurfacePoint &b, const SurfacePoint &c,
    const FVec3 &normal
)
{
    const UInt32 base = static_cast<UInt32>(builder.vertices.size());
    for (const SurfacePoint *point : {&a, &b, &c})
    {
        MeshVertex vertex;
        vertex.position = point->position;
        vertex.normal = normal;
        vertex.uv = point->uv;
        vertex.skin = point->skin;
        builder.vertices.push_back(vertex);
    }
    builder.indices.push_back(base);
    builder.indices.push_back(base + 1);
    builder.indices.push_back(base + 2);
}

FVec3 GetCubeFaceNormal(const UInt32 face)
{
    switch (face)
    {
    case 0:
        return FVec3(1.0f, 0.0f, 0.0f);
    case 1:
        return FVec3(-1.0f, 0.0f, 0.0f);
    case 2:
        return FVec3(0.0f, 1.0f, 0.0f);
    case 3:
        return FVec3(0.0f, -1.0f, 0.0f);
    case 4:
        return FVec3(0.0f, 0.0f, 1.0f);
    default:
        return FVec3(0.0f, 0.0f, -1.0f);
    }
}

void GetCubeFaceTangents(const UInt32 face, FVec3 &tangent_u, FVec3 &tangent_v)
{
    switch (face)
    {
    case 0:
        tangent_u = FVec3(0.0f, 0.0f, -1.0f);
        tangent_v = FVec3(0.0f, 1.0f, 0.0f);
        break;
    case 1:
        tangent_u = FVec3(0.0f, 0.0f, 1.0f);
        tangent_v = FVec3(0.0f, 1.0f, 0.0f);
        break;
    case 2:
        tangent_u = FVec3(1.0f, 0.0f, 0.0f);
        tangent_v = FVec3(0.0f, 0.0f, -1.0f);
        break;
    case 3:
        tangent_u = FVec3(1.0f, 0.0f, 0.0f);
        tangent_v = FVec3(0.0f, 0.0f, 1.0f);
        break;
    case 4:
        tangent_u = FVec3(1.0f, 0.0f, 0.0f);
        tangent_v = FVec3(0.0f, 1.0f, 0.0f);
        break;
    default:
        tangent_u = FVec3(-1.0f, 0.0f, 0.0f);
        tangent_v = FVec3(0.0f, 1.0f, 0.0f);
        break;
    }
}
} // namespace

SkinWeights RigidSkin(const JointId joint)
{
    SkinWeights skin;
    skin.joints = {static_cast<UInt8>(joint), 0, 0, 0};
    skin.weights = {1.0f, 0.0f, 0.0f, 0.0f};
    return skin;
}

SkinWeights BlendSkin(const JointId from, const JointId to, const Float to_weight)
{
    if (to_weight <= 0.0f)
    {
        return RigidSkin(from);
    }
    if (to_weight >= 1.0f)
    {
        return RigidSkin(to);
    }
    SkinWeights skin;
    skin.joints = {static_cast<UInt8>(from), static_cast<UInt8>(to), 0, 0};
    skin.weights = {1.0f - to_weight, to_weight, 0.0f, 0.0f};
    return skin;
}

FVec2 GetSlotUV(const ColorSlot slot)
{
    const Int32 index = static_cast<Int32>(slot);
    const Int32 column = index % PALETTE_COLUMNS;
    const Int32 row = index / PALETTE_COLUMNS;
    const Float x = static_cast<Float>(PALETTE_ORIGIN_X + column * PALETTE_CELL_SIZE) +
                    PALETTE_CELL_SIZE * 0.5f;
    const Float y = static_cast<Float>(row * PALETTE_CELL_SIZE) + PALETTE_CELL_SIZE * 0.5f;
    return FVec2{x / ATLAS_WIDTH, y / ATLAS_HEIGHT};
}

FVec2 GetBaseUV(const FVec2 &uv)
{
    const Float size = static_cast<Float>(BASE_REGION_SIZE);
    return FVec2{std::clamp(uv.x, 0.0f, 1.0f) * size / ATLAS_WIDTH,
                 std::clamp(uv.y, 0.0f, 1.0f) * size / ATLAS_HEIGHT};
}

void SpreadPaletteUVs(MeshBuilder &builder)
{
    // Atlas pixels per metre, about that of the base character's head.
    constexpr Float DENSITY = 700.0f;
    constexpr Float MARGIN = 1.0f;
    const Float palette_x = static_cast<Float>(PALETTE_ORIGIN_X) / ATLAS_WIDTH;
    for (size_t i = 0; i + 2 < builder.indices.size(); i += 3)
    {
        MeshVertex &a = builder.vertices[builder.indices[i]];
        MeshVertex &b = builder.vertices[builder.indices[i + 1]];
        MeshVertex &c = builder.vertices[builder.indices[i + 2]];
        if (a.uv.x < palette_x || a.uv.x != b.uv.x || a.uv.x != c.uv.x || a.uv.y != b.uv.y ||
            a.uv.y != c.uv.y)
        {
            continue;
        }
        const Int32 column = static_cast<Int32>(
            (a.uv.x * ATLAS_WIDTH - static_cast<Float>(PALETTE_ORIGIN_X)) / PALETTE_CELL_SIZE
        );
        const Int32 row = static_cast<Int32>(a.uv.y * ATLAS_HEIGHT / PALETTE_CELL_SIZE);
        Float cell_x = static_cast<Float>(PALETTE_ORIGIN_X + column * PALETTE_CELL_SIZE);
        Float cell_y = static_cast<Float>(row * PALETTE_CELL_SIZE);
        Float cell_size = static_cast<Float>(PALETTE_CELL_SIZE);
        if (row * PALETTE_COLUMNS + column == static_cast<Int32>(ColorSlot::HAIR))
        {
            // Hair has its own, larger tile of strands.
            cell_x = static_cast<Float>(HAIR_TILE_X);
            cell_y = static_cast<Float>(HAIR_TILE_Y);
            cell_size = static_cast<Float>(HAIR_TILE_SIZE);
        }

        // A frame on the triangle with its v axis pointing down the world's up, so streaks of
        // the grain (strands of hair) run down the sides.
        const FVec3 normal = a.normal;
        const FVec3 up(0.0f, 1.0f, 0.0f);
        FVec3 tangent = math::GetCrossProduct(up, normal);
        if (math::GetLength(tangent) < 0.2f)
        {
            tangent = math::GetCrossProduct(FVec3(0.0f, 0.0f, 1.0f), normal);
        }
        tangent = math::GetNormalized(tangent);
        const FVec3 bitangent = math::GetCrossProduct(normal, tangent);
        Float u[3];
        Float v[3];
        MeshVertex *corners[3] = {&a, &b, &c};
        for (Int32 k = 0; k < 3; ++k)
        {
            u[k] = math::GetDotProduct(corners[k]->position, tangent) * DENSITY;
            v[k] = -math::GetDotProduct(corners[k]->position, bitangent) * DENSITY;
        }
        const Float min_u = std::min({u[0], u[1], u[2]});
        const Float min_v = std::min({v[0], v[1], v[2]});
        const Float extent = std::max(std::max({u[0], u[1], u[2]}) - min_u,
                                      std::max({v[0], v[1], v[2]}) - min_v);
        const Float room = cell_size - 2.0f * MARGIN;
        const Float scale = extent > room ? room / extent : 1.0f;
        const Float free_u = room - (std::max({u[0], u[1], u[2]}) - min_u) * scale;
        const Float free_v = room - (std::max({v[0], v[1], v[2]}) - min_v) * scale;
        // A repeatable place in the cell per triangle.
        UInt32 hash = static_cast<UInt32>(i) * 2654435761u;
        hash ^= hash >> 15;
        const Float offset_u = static_cast<Float>(hash & 0xFFu) / 255.0f * free_u;
        const Float offset_v = static_cast<Float>((hash >> 8) & 0xFFu) / 255.0f * free_v;
        for (Int32 k = 0; k < 3; ++k)
        {
            const Float x = cell_x + MARGIN + offset_u + (u[k] - min_u) * scale;
            const Float y = cell_y + MARGIN + offset_v + (v[k] - min_v) * scale;
            corners[k]->uv = FVec2{x / ATLAS_WIDTH, y / ATLAS_HEIGHT};
        }
    }
}

void AddTriangleFacing(
    MeshBuilder &builder, SurfacePoint a, SurfacePoint b, SurfacePoint c, const FVec3 &facing
)
{
    FVec3 normal = math::GetCrossProduct(b.position - a.position, c.position - a.position);
    const Float length = math::GetLength(normal);
    if (length < 1e-9f)
    {
        return;
    }
    normal = normal / length;
    if (math::GetDotProduct(normal, facing) < 0.0f)
    {
        std::swap(b, c);
        normal = -normal;
    }
    PushTriangle(builder, a, b, c, normal);
}

void AddTriangleOutward(
    MeshBuilder &builder, const SurfacePoint &a, const SurfacePoint &b, const SurfacePoint &c,
    const FVec3 &interior_point
)
{
    const FVec3 centroid = (a.position + b.position + c.position) / 3.0f;
    AddTriangleFacing(builder, a, b, c, centroid - interior_point);
}

void AddTube(MeshBuilder &builder, const TubeDescription &description)
{
    const auto &rings = description.rings;
    if (rings.size() < 2 || description.sides < 3)
    {
        return;
    }
    const UInt32 sides = description.sides;
    const FVec3 tube_direction = rings.back().center - rings.front().center;
    const Float orientation = math::GetDotProduct(
        math::GetCrossProduct(rings.front().axisU, rings.front().axisV), tube_direction
    );
    const Bool forward_winding = orientation > 0.0f;

    auto ring_point = [&description, sides](const TubeRing &ring, const UInt32 index)
    {
        const UInt32 side = index % sides;
        const Float angle = description.angleOffset + 2.0f * PI * static_cast<Float>(side) / sides;
        const Float scale = side < ring.sideScale.size() ? ring.sideScale[side] : 1.0f;
        return ring.center + (ring.axisU * std::cos(angle) + ring.axisV * std::sin(angle)) * scale;
    };

    for (size_t r = 0; r + 1 < rings.size(); ++r)
    {
        const ColorSlot slot = r < description.bandSlots.size() ? description.bandSlots[r]
                                                                : description.bandSlots.back();
        for (UInt32 k = 0; k < sides; ++k)
        {
            const FVec2 uv = GetSlotUV(
                description.slotOverride ? description.slotOverride(r, k, slot) : slot
            );
            const SurfacePoint a = MakePoint(ring_point(rings[r], k), uv, rings[r].skin);
            const SurfacePoint b = MakePoint(ring_point(rings[r], k + 1), uv, rings[r].skin);
            const SurfacePoint c =
                MakePoint(ring_point(rings[r + 1], k + 1), uv, rings[r + 1].skin);
            const SurfacePoint d = MakePoint(ring_point(rings[r + 1], k), uv, rings[r + 1].skin);

            const FVec3 first_normal =
                math::GetCrossProduct(b.position - a.position, c.position - a.position);
            const FVec3 second_normal =
                math::GetCrossProduct(c.position - a.position, d.position - a.position);
            const FVec3 facing_first = forward_winding ? first_normal : -first_normal;
            const FVec3 facing_second = forward_winding ? second_normal : -second_normal;
            AddTriangleFacing(builder, a, b, c, facing_first);
            AddTriangleFacing(builder, a, c, d, facing_second);
            if (description.doubleSided)
            {
                AddTriangleFacing(builder, a, b, c, -facing_first);
                AddTriangleFacing(builder, a, c, d, -facing_second);
            }
        }
    }

    auto add_cap = [&](const TubeRing &ring, const FVec3 &outward, const ColorSlot slot)
    {
        const FVec2 uv = GetSlotUV(slot);
        const SurfacePoint center = MakePoint(ring.center, uv, ring.skin);
        for (UInt32 k = 0; k < sides; ++k)
        {
            AddTriangleFacing(
                builder, center, MakePoint(ring_point(ring, k), uv, ring.skin),
                MakePoint(ring_point(ring, k + 1), uv, ring.skin), outward
            );
        }
    };

    if (description.capStart)
    {
        add_cap(rings.front(), -tube_direction, description.startCapSlot);
    }
    if (description.capEnd)
    {
        add_cap(rings.back(), tube_direction, description.endCapSlot);
    }
}

void AddCubeSphere(MeshBuilder &builder, const CubeSphereDescription &description)
{
    const UInt32 n = std::max<UInt32>(1, description.subdivisions);
    const FVec2 slot_uv = GetSlotUV(description.slot);

    auto to_world = [&description](const FVec3 &cube_point)
    {
        const FVec3 sphere_point = math::GetNormalized(cube_point);
        const FVec3 local = Lerp(cube_point, sphere_point, description.roundness);
        return description.center + description.axisX * local.x + description.axisY * local.y +
               description.axisZ * local.z;
    };

    for (UInt32 face = 0; face < 6; ++face)
    {
        const FVec3 normal = GetCubeFaceNormal(face);
        FVec3 tangent_u;
        FVec3 tangent_v;
        GetCubeFaceTangents(face, tangent_u, tangent_v);

        for (UInt32 i = 0; i < n; ++i)
        {
            for (UInt32 j = 0; j < n; ++j)
            {
                FVec3 corners[4];
                const UInt32 offsets[4][2] = {{0, 0}, {1, 0}, {1, 1}, {0, 1}};
                FVec3 centroid = FVec3::Zero();
                for (UInt32 c = 0; c < 4; ++c)
                {
                    const Float su = -1.0f + 2.0f * static_cast<Float>(i + offsets[c][0]) / n;
                    const Float sv = -1.0f + 2.0f * static_cast<Float>(j + offsets[c][1]) / n;
                    corners[c] = normal + tangent_u * su + tangent_v * sv;
                    centroid += corners[c];
                }
                centroid = centroid / 4.0f;
                if (description.include && !description.include(centroid))
                {
                    continue;
                }

                SurfacePoint points[4];
                for (UInt32 c = 0; c < 4; ++c)
                {
                    points[c].position = to_world(corners[c]);
                    points[c].uv = slot_uv;
                    points[c].skin = description.skinAt ? description.skinAt(points[c].position)
                                                        : description.skin;
                }
                const FVec3 outward = to_world(centroid) - description.center;
                const FVec3 world_normal = description.axisX * normal.x +
                                           description.axisY * normal.y +
                                           description.axisZ * normal.z;
                const FVec3 facing = outward + world_normal * 0.001f;
                AddTriangleFacing(builder, points[0], points[1], points[2], facing);
                AddTriangleFacing(builder, points[0], points[2], points[3], facing);
            }
        }
    }
}

void AddBox(
    MeshBuilder &builder, const FVec3 &center, const FVec3 &half_extents, const ColorSlot slot,
    const SkinWeights &skin
)
{
    AddOrientedBox(
        builder, center, FVec3(half_extents.x, 0.0f, 0.0f), FVec3(0.0f, half_extents.y, 0.0f),
        FVec3(0.0f, 0.0f, half_extents.z), slot, skin
    );
}

void AddOrientedBox(
    MeshBuilder &builder, const FVec3 &center, const FVec3 &axis_x, const FVec3 &axis_y,
    const FVec3 &axis_z, const ColorSlot slot, const SkinWeights &skin
)
{
    CubeSphereDescription description;
    description.center = center;
    description.axisX = axis_x;
    description.axisY = axis_y;
    description.axisZ = axis_z;
    description.subdivisions = 1;
    description.roundness = 0.0f;
    description.slot = slot;
    description.skin = skin;
    AddCubeSphere(builder, description);
}

TubeRing MakeRingY(
    const FVec3 &center, const Float radius_x, const Float radius_z, const SkinWeights &skin
)
{
    TubeRing ring;
    ring.center = center;
    ring.axisU = FVec3(radius_x, 0.0f, 0.0f);
    ring.axisV = FVec3(0.0f, 0.0f, radius_z);
    ring.skin = skin;
    return ring;
}

TubeRing MakeRingX(
    const FVec3 &center, const Float radius_y, const Float radius_z, const SkinWeights &skin
)
{
    TubeRing ring;
    ring.center = center;
    ring.axisU = FVec3(0.0f, radius_y, 0.0f);
    ring.axisV = FVec3(0.0f, 0.0f, radius_z);
    ring.skin = skin;
    return ring;
}

TubeRing MakeRingZ(
    const FVec3 &center, const Float radius_x, const Float radius_y, const SkinWeights &skin
)
{
    TubeRing ring;
    ring.center = center;
    ring.axisU = FVec3(radius_x, 0.0f, 0.0f);
    ring.axisV = FVec3(0.0f, radius_y, 0.0f);
    ring.skin = skin;
    return ring;
}

UInt32 GetTriangleCount(const MeshBuilder &builder)
{
    return static_cast<UInt32>(builder.indices.size() / 3);
}

std::vector<Float> GetInterleavedRenderVertices(const MeshBuilder &builder)
{
    std::vector<Float> data;
    data.reserve(builder.vertices.size() * 8);
    for (const MeshVertex &vertex : builder.vertices)
    {
        data.push_back(vertex.position.x);
        data.push_back(vertex.position.y);
        data.push_back(vertex.position.z);
        data.push_back(vertex.normal.x);
        data.push_back(vertex.normal.y);
        data.push_back(vertex.normal.z);
        data.push_back(vertex.uv.x);
        data.push_back(vertex.uv.y);
    }
    return data;
}
