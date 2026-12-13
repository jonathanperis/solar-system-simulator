#include "require_assert.h"
#include "test_helpers.h"

#include <assert.h>
#include <math.h>
#include <stdio.h>

#include "sim/constants.h"
#include "render/render_scale.h"
#include "sim/units.h"
#include "sim/vec3d.h"

static void test_addition_and_subtraction_preserve_components(void)
{
    Vec3d a = {1.0, -2.0, 3.5};
    Vec3d b = {4.0, 5.0, -6.5};

    Vec3d sum = vec3d_add(a, b);
    ASSERT_VEC3_CLOSE(sum, ((Vec3d){5.0, 3.0, -3.0}), 1e-12);

    Vec3d difference = vec3d_sub(sum, b);
    ASSERT_VEC3_CLOSE(difference, a, 1e-12);
}

static void test_scaling_supports_positive_and_negative_scalars(void)
{
    Vec3d v = {2.0, -3.0, 4.0};
    Vec3d positive = vec3d_scale(v, 2.5);
    Vec3d negative = vec3d_scale(v, -1.5);

    ASSERT_VEC3_CLOSE(positive, ((Vec3d){5.0, -7.5, 10.0}), 1e-12);
    ASSERT_VEC3_CLOSE(negative, ((Vec3d){-3.0, 4.5, -6.0}), 1e-12);
}

static void test_zero_dot_and_cross_products(void)
{
    Vec3d zero = vec3d_zero();
    ASSERT_CLOSE(zero.x, 0.0, 0.0);
    ASSERT_CLOSE(zero.y, 0.0, 0.0);
    ASSERT_CLOSE(zero.z, 0.0, 0.0);

    Vec3d x_axis = {1.0, 0.0, 0.0};
    Vec3d y_axis = {0.0, 1.0, 0.0};
    Vec3d z_axis = {0.0, 0.0, 1.0};

    ASSERT_CLOSE(vec3d_dot(x_axis, y_axis), 0.0, 1e-12);
    Vec3d a = {1.0, -2.0, 3.0};
    Vec3d b = {4.0, 5.0, -6.0};
    ASSERT_CLOSE(vec3d_dot(a, b), -24.0, 1e-12);

    ASSERT_VEC3_CLOSE(vec3d_cross(x_axis, y_axis), z_axis, 1e-15);
    ASSERT_VEC3_CLOSE(vec3d_cross(y_axis, z_axis), x_axis, 1e-15);
    ASSERT_VEC3_CLOSE(vec3d_cross(z_axis, x_axis), y_axis, 1e-15);

    Vec3d ab = vec3d_cross(a, b);
    Vec3d ba = vec3d_cross(b, a);
    ASSERT_VEC3_CLOSE(ab, ((Vec3d){-3.0, 18.0, 13.0}), 1e-12);
    ASSERT_VEC3_CLOSE(vec3d_add(ab, ba), zero, 1e-12);
    ASSERT_CLOSE(vec3d_dot(ab, a), 0.0, 1e-12);
    ASSERT_CLOSE(vec3d_dot(ab, b), 0.0, 1e-12);
    ASSERT_VEC3_CLOSE(vec3d_cross(a, vec3d_scale(a, -3.5)), zero, 1e-12);
}

static void test_length_uses_all_components(void)
{
    Vec3d v = {3.0, 4.0, 12.0};

    ASSERT_CLOSE(vec3d_length_squared(v), 169.0, 1e-12);
    ASSERT_CLOSE(vec3d_length(v), 13.0, 1e-12);
}

static void test_unit_conversions_keep_render_scale_isolated(void)
{
    ASSERT_CLOSE(meters_to_render_units(SOLAR_AU_METERS), 10.0, 1e-6);
    ASSERT_CLOSE(seconds_to_days(SOLAR_DAY_SECONDS), 1.0, 1e-12);

    Vec3d meters = {SOLAR_AU_METERS, 0.5 * SOLAR_AU_METERS, -SOLAR_AU_METERS};
    Vec3d render = meters_vec_to_render_vec3d(meters);
    ASSERT_VEC3_CLOSE(render, ((Vec3d){10.0, 5.0, -10.0}), 1e-6);
}

int main(void)
{
    test_addition_and_subtraction_preserve_components();
    test_scaling_supports_positive_and_negative_scalars();
    test_zero_dot_and_cross_products();
    test_length_uses_all_components();
    test_unit_conversions_keep_render_scale_isolated();
    puts("test_vec3d passed");
    return 0;
}
