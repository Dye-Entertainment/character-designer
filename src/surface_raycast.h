#pragma once
#include "primitive/fvec3.h"
#include "math/evogine_math.h"

#include "compiled/warning_off.h"
#include <array>
#include <cmath>
#include <vector>
#include "compiled/warning_on.h"

using SurfaceTriangle = std::array<FVec3, 3>;

struct RayHit
{
    Float distance = -1.0f;
    size_t triangle = 0;
    Float u = 0.0f; // barycentric coordinates of the hit
    Float v = 0.0f;
};

// The farthest triangle a ray crosses (the outer surface, seen from inside); a negative
// distance when it crosses none.
inline RayHit FarthestRayHit(const std::vector<SurfaceTriangle> &triangles, const FVec3 &origin,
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

inline Float FarthestHit(const std::vector<SurfaceTriangle> &triangles, const FVec3 &origin,
                         const FVec3 &direction)
{
    return FarthestRayHit(triangles, origin, direction).distance;
}
