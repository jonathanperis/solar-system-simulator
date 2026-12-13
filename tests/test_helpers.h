#ifndef SOLAR_TEST_HELPERS_H
#define SOLAR_TEST_HELPERS_H

#include <math.h>
#include <stdio.h>
#include <stdlib.h>

#include "sim/vec3d.h"

#define TEST_PI 3.14159265358979323846

static inline void solar_test_assert_close(
    double actual,
    double expected,
    double epsilon,
    const char *file,
    int line,
    const char *actual_expr,
    const char *expected_expr
)
{
    double diff = fabs(actual - expected);
    if (!(diff <= epsilon)) {
        fprintf(stderr, "%s:%d: ASSERT_CLOSE failed: %s (%.17g) vs %s (%.17g), diff=%.17g > eps=%.17g\n",
            file, line, actual_expr, actual, expected_expr, expected, diff, epsilon);
        abort();
    }
}

static inline void solar_test_assert_rel_close(
    double actual,
    double expected,
    double rel_eps,
    const char *file,
    int line,
    const char *actual_expr,
    const char *expected_expr
)
{
    double scale = fmax(fabs(expected), 1e-300);
    double diff = fabs(actual - expected);
    if (!(diff <= rel_eps * scale)) {
        fprintf(stderr, "%s:%d: ASSERT_REL_CLOSE failed: %s (%.17g) vs %s (%.17g), diff=%.17g, rel=%.17g > %.17g\n",
            file, line, actual_expr, actual, expected_expr, expected, diff, diff / scale, rel_eps);
        abort();
    }
}

static inline void solar_test_assert_vec3_close(
    Vec3d actual,
    Vec3d expected,
    double epsilon,
    const char *file,
    int line,
    const char *actual_expr,
    const char *expected_expr
)
{
    double diff = vec3d_length(vec3d_sub(actual, expected));
    if (!(diff <= epsilon)) {
        fprintf(stderr,
            "%s:%d: ASSERT_VEC3_CLOSE failed: %s (%.17g, %.17g, %.17g) vs %s (%.17g, %.17g, %.17g), diff=%.17g > eps=%.17g\n",
            file, line, actual_expr, actual.x, actual.y, actual.z,
            expected_expr, expected.x, expected.y, expected.z, diff, epsilon);
        abort();
    }
}

#define ASSERT_CLOSE(actual, expected, eps) \
    solar_test_assert_close((actual), (expected), (eps), __FILE__, __LINE__, #actual, #expected)
#define ASSERT_REL_CLOSE(actual, expected, rel_eps) \
    solar_test_assert_rel_close((actual), (expected), (rel_eps), __FILE__, __LINE__, #actual, #expected)
#define ASSERT_VEC3_CLOSE(actual, expected, eps) \
    solar_test_assert_vec3_close((actual), (expected), (eps), __FILE__, __LINE__, #actual, #expected)

#endif
