#include "vec3d.h"

/* Emit external definitions for the C11 inline helpers in vec3d.h so shared
 * libraries (catalog-orbits.dylib) and unoptimized builds resolve every symbol. */
extern inline Vec3d vec3d_zero(void);
extern inline Vec3d vec3d_add(Vec3d a, Vec3d b);
extern inline Vec3d vec3d_sub(Vec3d a, Vec3d b);
extern inline Vec3d vec3d_scale(Vec3d v, double scalar);
extern inline double vec3d_dot(Vec3d a, Vec3d b);
extern inline Vec3d vec3d_cross(Vec3d a, Vec3d b);
extern inline double vec3d_length_squared(Vec3d v);
extern inline double vec3d_length(Vec3d v);
