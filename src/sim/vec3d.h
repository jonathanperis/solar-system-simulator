#ifndef SOLAR_VEC3D_H
#define SOLAR_VEC3D_H

#include <math.h>

typedef struct Vec3d {
    double x;
    double y;
    double z;
} Vec3d;

/* C11 inline definitions let hot simulation loops avoid cross-TU calls while
 * vec3d.c emits the external symbols (preserving catalog-orbits ABI). */
inline Vec3d vec3d_zero(void)
{
    return (Vec3d){0.0, 0.0, 0.0};
}

inline Vec3d vec3d_add(Vec3d a, Vec3d b)
{
    return (Vec3d){a.x + b.x, a.y + b.y, a.z + b.z};
}

inline Vec3d vec3d_sub(Vec3d a, Vec3d b)
{
    return (Vec3d){a.x - b.x, a.y - b.y, a.z - b.z};
}

inline Vec3d vec3d_scale(Vec3d v, double scalar)
{
    return (Vec3d){v.x * scalar, v.y * scalar, v.z * scalar};
}

inline double vec3d_dot(Vec3d a, Vec3d b)
{
    return a.x * b.x + a.y * b.y + a.z * b.z;
}

inline Vec3d vec3d_cross(Vec3d a, Vec3d b)
{
    return (Vec3d){a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x};
}

inline double vec3d_length_squared(Vec3d v)
{
    return vec3d_dot(v, v);
}

inline double vec3d_length(Vec3d v)
{
    return sqrt(vec3d_length_squared(v));
}

#endif
