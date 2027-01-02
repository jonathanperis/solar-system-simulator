#include "require_assert.h"
#include "test_helpers.h"

#include <assert.h>
#include <math.h>
#include <stdio.h>
#include <string.h>

#include "sim/body.h"
#include "sim/constants.h"
#include "sim/physics.h"
#include "sim/vec3d.h"

#define assert_close(a, b, eps) ASSERT_CLOSE((a), (b), (eps))

static void test_sun_only_body_acceleration_is_zero(void)
{
    Body sun = body_create("Sun", BODY_KIND_STAR, SOLAR_SUN_MASS_KG, SOLAR_SUN_RADIUS_M, vec3d_zero(), vec3d_zero(), true);

    physics_compute_accelerations(&sun, 1);

    assert_close(sun.acceleration_mps2.x, 0.0, 1e-18);
    assert_close(sun.acceleration_mps2.y, 0.0, 1e-18);
    assert_close(sun.acceleration_mps2.z, 0.0, 1e-18);
}

static void test_solar_gravity_at_one_au_has_expected_magnitude_and_direction(void)
{
    Body probe = body_create("Probe", BODY_KIND_ASTEROID, 1.0, 1.0, (Vec3d){SOLAR_AU_METERS, 0.0, 0.0}, vec3d_zero(), false);
    Body sun = body_create("Sun", BODY_KIND_STAR, SOLAR_SUN_MASS_KG, SOLAR_SUN_RADIUS_M, vec3d_zero(), vec3d_zero(), true);

    Vec3d acceleration = gravitational_acceleration_from(&probe, &sun);
    double expected = SOLAR_G * SOLAR_SUN_MASS_KG / (SOLAR_AU_METERS * SOLAR_AU_METERS);

    assert_close(acceleration.x, -expected, expected * 1e-12);
    assert_close(acceleration.y, 0.0, 1e-18);
    assert_close(acceleration.z, 0.0, 1e-18);
    assert_close(vec3d_length(acceleration), expected, expected * 1e-12);
}

static void test_zero_distance_contributes_no_acceleration(void)
{
    Body a = body_create("A", BODY_KIND_ASTEROID, 1.0, 1.0, vec3d_zero(), vec3d_zero(), false);
    Body b = body_create("B", BODY_KIND_ASTEROID, 2.0, 1.0, vec3d_zero(), vec3d_zero(), false);

    Vec3d acceleration = gravitational_acceleration_from(&a, &b);

    assert_close(acceleration.x, 0.0, 1e-18);
    assert_close(acceleration.y, 0.0, 1e-18);
    assert_close(acceleration.z, 0.0, 1e-18);
}

static void test_step_keeps_fixed_sun_at_origin(void)
{
    Body sun = body_create("Sun", BODY_KIND_STAR, SOLAR_SUN_MASS_KG, SOLAR_SUN_RADIUS_M, vec3d_zero(), (Vec3d){100.0, 0.0, 0.0}, true);

    physics_step(&sun, 1, SOLAR_DAY_SECONDS);

    assert_close(sun.position_m.x, 0.0, 1e-12);
    assert_close(sun.position_m.y, 0.0, 1e-12);
    assert_close(sun.position_m.z, 0.0, 1e-12);
    assert_close(sun.velocity_mps.x, 100.0, 1e-12);
}

static void test_step_moves_unaccelerated_body_linearly(void)
{
    Body probe = body_create("Probe", BODY_KIND_ASTEROID, 1.0, 1.0, vec3d_zero(), (Vec3d){10.0, -2.0, 0.5}, false);

    physics_step(&probe, 1, 3.0);

    assert_close(probe.position_m.x, 30.0, 1e-12);
    assert_close(probe.position_m.y, -6.0, 1e-12);
    assert_close(probe.position_m.z, 1.5, 1e-12);
    assert_close(probe.velocity_mps.x, 10.0, 1e-12);
}

static void test_massless_particles_feel_gravity_without_backreaction(void)
{
    Body bodies[] = {
        body_create("Source", BODY_KIND_PLANET, 1e20, 100, vec3d_zero(), vec3d_zero(), false),
        body_create("Tracer", BODY_KIND_MOON, 0, 0, (Vec3d){1e6, 0, 0}, vec3d_zero(), false),
    };
    physics_step(bodies, 2, 15);
    assert(bodies[0].position_m.x == 0 && bodies[0].velocity_mps.x == 0);
    assert(bodies[1].position_m.x < 1e6 && bodies[1].velocity_mps.x < 0);
}

static void test_optimized_accelerations_match_pairwise_formula(void)
{
    Body bodies[] = {
        body_create("A", BODY_KIND_PLANET, 1e20, 100, (Vec3d){0, 0, 0}, vec3d_zero(), false),
        body_create("Tracer", BODY_KIND_MOON, 0, 0, (Vec3d){1e6, -2e6, 3e6}, vec3d_zero(), false),
        body_create("B", BODY_KIND_MOON, 2e18, 10, (Vec3d){-3e6, 1e6, 2e6}, vec3d_zero(), false)
    };
    Vec3d expected[3] = {0};
    for (size_t i = 0; i < 3; ++i) {
        for (size_t j = 0; j < 3; ++j) expected[i] = vec3d_add(expected[i], gravitational_acceleration_from(&bodies[i], &bodies[j]));
    }
    physics_compute_accelerations(bodies, 3);
    for (size_t i = 0; i < 3; ++i) {
        assert_close(bodies[i].acceleration_mps2.x, expected[i].x, 1e-18);
        assert_close(bodies[i].acceleration_mps2.y, expected[i].y, 1e-18);
        assert_close(bodies[i].acceleration_mps2.z, expected[i].z, 1e-18);
    }
}

/* A94: a test particle around an oblate planet regresses its node at the
 * secular J2 rate -3/2 n J2 (R/a)^2 cos i. */
static void test_j2_nodal_precession_matches_the_secular_rate(void)
{
    const double radius = 60268000.0, j2 = 0.016298, mass = 5.6832e26;
    const double a = 3.0 * radius, inclination = acos(-1.0) / 6.0;
    Body planet = body_create_identified("Planet", BODY_KIND_PLANET, (BodyId)1, BODY_ID_NONE, mass, radius,
        vec3d_zero(), vec3d_zero(), true);
    planet.j2 = j2;
    planet.j2_radius_m = radius;
    planet.pole = (Vec3d){0, 1, 0};
    double mu = SOLAR_G * mass, speed = sqrt(mu / a);
    /* Circular orbit through +X, tilted about X by the inclination: the
     * ascending node starts on +X in the equatorial (x, z) plane. */
    Body moon = body_create_identified("Moon", BODY_KIND_MOON, (BodyId)2, (BodyId)1, 0, 0, (Vec3d){a, 0, 0},
        (Vec3d){0, speed * sin(inclination), -speed * cos(inclination)}, false);
    Body bodies[] = {planet, moon};
    const double dt = 15, days = 20;
    double first = 0, previous = 0, unwrapped = 0;
    for (int day = 0; day <= days; ++day) {
        Vec3d h = vec3d_cross(bodies[1].position_m, bodies[1].velocity_mps);
        /* Node line = pole x h, in the equatorial plane; its angle about +Y. */
        Vec3d node = vec3d_cross((Vec3d){0, 1, 0}, h);
        double angle = atan2(-node.z, node.x);
        if (day == 0) first = previous = unwrapped = angle;
        else {
            double step = atan2(sin(angle - previous), cos(angle - previous));
            unwrapped += step;
            previous = angle;
        }
        for (int i = 0; i < 5760 && day < days; ++i) physics_step(bodies, 2, dt);
    }
    double measured = (unwrapped - first) / (days * SOLAR_DAY_SECONDS);
    double n = sqrt(mu / (a * a * a));
    double expected = -1.5 * n * j2 * (radius / a) * (radius / a) * cos(inclination);
    assert(measured < 0 && fabs(measured / expected - 1) < 0.02);
}

/* A94: the planet takes the reaction to its J2 pull on a massive moon. */
static void test_j2_conserves_momentum(void)
{
    Body planet = body_create_identified("Planet", BODY_KIND_PLANET, (BodyId)1, BODY_ID_NONE, 1.9e27, 7e7,
        vec3d_zero(), vec3d_zero(), false);
    planet.j2 = 0.0147;
    planet.j2_radius_m = 7.1492e7;
    planet.pole = (Vec3d){0, 1, 0};
    Body moon = body_create_identified("Moon", BODY_KIND_MOON, (BodyId)2, (BodyId)1, 1.5e23, 2.6e6,
        (Vec3d){1.07e9, 2e7, 0}, (Vec3d){0, 300, 10880}, false);
    Body bodies[] = {planet, moon};
    Vec3d before = vec3d_add(vec3d_scale(bodies[0].velocity_mps, bodies[0].mass_kg), vec3d_scale(bodies[1].velocity_mps, bodies[1].mass_kg));
    for (int i = 0; i < 5760; ++i) physics_step(bodies, 2, 15);
    Vec3d after = vec3d_add(vec3d_scale(bodies[0].velocity_mps, bodies[0].mass_kg), vec3d_scale(bodies[1].velocity_mps, bodies[1].mass_kg));
    double scale = bodies[1].mass_kg * 10880;
    assert(vec3d_length(vec3d_sub(after, before)) < 1e-9 * scale);
}

static void test_yoshida4_fourth_order_convergence(void)
{
    assert(PHYSICS_YOSHIDA4 == 2);
    const double a = SOLAR_AU_METERS, e = 0.5, q = a * (1.0 - e);
    const double mu = SOLAR_G * SOLAR_SUN_MASS_KG;
    const double v_peri = sqrt(mu * (2.0 / q - 1.0 / a));
    const double period = 2.0 * acos(-1.0) * sqrt(a * a * a / mu);

    Body initial[2] = {
        body_create("Sun", BODY_KIND_STAR, SOLAR_SUN_MASS_KG, SOLAR_SUN_RADIUS_M, vec3d_zero(), vec3d_zero(), true),
        body_create("Planet", BODY_KIND_PLANET, SOLAR_EARTH_MASS_KG, SOLAR_EARTH_RADIUS_M, (Vec3d){q, 0, 0},
            (Vec3d){0, 0, -v_peri}, false)
    };
    double err[2] = {0};
    const int steps[2] = {200, 400};
    for (int pass = 0; pass < 2; ++pass) {
        Body bodies[2] = {initial[0], initial[1]};
        double dt = period / steps[pass];
        physics_compute_accelerations(bodies, 2);
        for (int s = 0; s < steps[pass]; ++s) physics_step_yoshida4_from_accelerations(bodies, 2, dt);
        /* After one full period, an exact orbit returns to (q, 0, 0). */
        err[pass] = vec3d_length(vec3d_sub(bodies[1].position_m, initial[1].position_m)) / a;
        /* Verify acceleration_mps2 is left current at the final positions. */
        Vec3d actual_acc = bodies[1].acceleration_mps2;
        physics_compute_accelerations(bodies, 2);
        assert(actual_acc.x == bodies[1].acceleration_mps2.x);
        assert(actual_acc.y == bodies[1].acceleration_mps2.y);
        assert(actual_acc.z == bodies[1].acceleration_mps2.z);
    }
    double ratio = err[0] / err[1];
    assert(ratio > 14.5 && ratio < 17.5);

    Body verlet[2] = {initial[0], initial[1]};
    double dt_v = period / 200.0;
    for (int s = 0; s < 200; ++s) physics_step_with_integrator(verlet, 2, dt_v, PHYSICS_VERLET);
    double verlet_err = vec3d_length(vec3d_sub(verlet[1].position_m, initial[1].position_m)) / a;
    assert(err[0] < verlet_err * 0.01);
}

static void test_schwarzschild_1pn_acceleration_and_newtonian_default(void)
{
    const double c = 299792458.0;
    const double q = SOLAR_MERCURY_PERIHELION_M, v = SOLAR_MERCURY_PERIHELION_SPEED_MPS;
    Body bodies[2] = {
        body_create_identified("Sun", BODY_KIND_STAR, BODY_ID_SUN, BODY_ID_NONE, SOLAR_SUN_MASS_KG,
            SOLAR_SUN_RADIUS_M, vec3d_zero(), vec3d_zero(), true),
        body_create_identified("Mercury", BODY_KIND_PLANET, BODY_ID_MERCURY, BODY_ID_SUN, SOLAR_MERCURY_MASS_KG,
            SOLAR_MERCURY_RADIUS_M, (Vec3d){q, 1e9, -2e9}, (Vec3d){5e3, -1e3, -v}, false)
    };
    physics_compute_accelerations(bodies, 2);
    Vec3d sun_before = bodies[0].acceleration_mps2;
    Vec3d newtonian = bodies[1].acceleration_mps2;
    Vec3d expected_newton = gravitational_acceleration_from(&bodies[1], &bodies[0]);
    assert_close(newtonian.x, expected_newton.x, 1e-18);
    assert_close(newtonian.y, expected_newton.y, 1e-18);
    assert_close(newtonian.z, expected_newton.z, 1e-18);

    physics_add_1pn_schwarzschild(bodies, 2);
    Vec3d delta = vec3d_sub(bodies[1].acceleration_mps2, newtonian);
    Vec3d r = bodies[1].position_m, vel = bodies[1].velocity_mps;
    double rlen = vec3d_length(r), gm = SOLAR_G * SOLAR_SUN_MASS_KG;
    double factor = gm / (c * c * rlen * rlen * rlen);
    Vec3d expected_1pn = vec3d_scale(vec3d_add(vec3d_scale(r, 4.0 * gm / rlen - vec3d_length_squared(vel)),
        vec3d_scale(vel, 4.0 * vec3d_dot(r, vel))), factor);
    assert_close(delta.x, expected_1pn.x, 1e-18);
    assert_close(delta.y, expected_1pn.y, 1e-18);
    assert_close(delta.z, expected_1pn.z, 1e-18);
    assert(bodies[0].acceleration_mps2.x == sun_before.x && bodies[0].acceleration_mps2.y == sun_before.y &&
           bodies[0].acceleration_mps2.z == sun_before.z);
}

static double specific_1pn_energy(Vec3d r, Vec3d v, double mu)
{
    double dist = vec3d_length(r);
    double v2 = vec3d_length_squared(v);
    double inv_c2 = 1.0 / (SOLAR_C_MPS * SOLAR_C_MPS);
    double u = mu / dist;
    return 0.5 * v2 - u + inv_c2 * (0.375 * v2 * v2 + 1.5 * u * v2 + 0.5 * u * u);
}

static void test_1pn_verlet_and_yoshida4_convergence_and_reversibility(void)
{
    const double mu = SOLAR_G * SOLAR_SUN_MASS_KG;
    const double a = SOLAR_MERCURY_SEMI_MAJOR_AXIS_M;
    const double period = 2.0 * TEST_PI * sqrt(a * a * a / mu);
    const Body initial[2] = {
        body_create_identified("Sun", BODY_KIND_STAR, BODY_ID_SUN, BODY_ID_NONE, SOLAR_SUN_MASS_KG,
            SOLAR_SUN_RADIUS_M, vec3d_zero(), vec3d_zero(), true),
        body_create_identified("Mercury", BODY_KIND_PLANET, BODY_ID_MERCURY, BODY_ID_SUN, SOLAR_MERCURY_MASS_KG,
            SOLAR_MERCURY_RADIUS_M, (Vec3d){SOLAR_MERCURY_PERIHELION_M, 0.0, 0.0},
            (Vec3d){0.0, 0.0, -SOLAR_MERCURY_PERIHELION_SPEED_MPS}, false)
    };
    const double e0 = specific_1pn_energy(initial[1].position_m, initial[1].velocity_mps, mu);

    /* Verlet 1PN: implicit fixed-point half-kick restores O(dt^2) bounded energy
     * oscillation (no O(dt) secular drift) and leaves exit acceleration consistent. */
    const double verlet_dts[3] = {3600.0, 1800.0, 900.0};
    double verlet_err[3] = {0};
    for (int k = 0; k < 3; ++k) {
        Body b[2] = {initial[0], initial[1]};
        physics_compute_accelerations(b, 2);
        physics_add_1pn_schwarzschild(b, 2);
        int steps = (int)llround(2.0 * period / verlet_dts[k]);
        double max_rel = 0.0;
        for (int s = 0; s < steps; ++s) {
            physics_step_clock_from_accelerations(b, 2, verlet_dts[k], PHYSICS_VERLET, true);
            double rel = fabs(specific_1pn_energy(b[1].position_m, b[1].velocity_mps, mu) - e0) / fabs(e0);
            if (rel > max_rel) max_rel = rel;
        }
        verlet_err[k] = max_rel;
        Vec3d exit_acc = b[1].acceleration_mps2;
        physics_compute_accelerations(b, 2);
        physics_add_1pn_schwarzschild(b, 2);
        ASSERT_VEC3_CLOSE(exit_acc, b[1].acceleration_mps2, 1e-18);
    }
    double v_ratio1 = verlet_err[0] / verlet_err[1];
    double v_ratio2 = verlet_err[1] / verlet_err[2];
    assert(v_ratio1 > 3.8 && v_ratio1 < 4.2);
    assert(v_ratio2 > 3.8 && v_ratio2 < 4.2);

    /* Yoshida-4 1PN: O(dt^4) scaling at coarse steps and vastly better than Verlet at dt = 3600 s. */
    const double y4_dts[3] = {28800.0, 14400.0, 3600.0};
    double y4_err[3] = {0};
    for (int k = 0; k < 3; ++k) {
        Body b[2] = {initial[0], initial[1]};
        physics_compute_accelerations(b, 2);
        physics_add_1pn_schwarzschild(b, 2);
        int steps = (int)llround(2.0 * period / y4_dts[k]);
        double max_rel = 0.0;
        for (int s = 0; s < steps; ++s) {
            physics_step_clock_from_accelerations(b, 2, y4_dts[k], PHYSICS_YOSHIDA4, true);
            double rel = fabs(specific_1pn_energy(b[1].position_m, b[1].velocity_mps, mu) - e0) / fabs(e0);
            if (rel > max_rel) max_rel = rel;
        }
        y4_err[k] = max_rel;
    }
    double y4_ratio = y4_err[0] / y4_err[1];
    assert(y4_ratio > 14.0 && y4_ratio < 18.0);
    assert(y4_err[2] < verlet_err[0] * 1e-4);

    /* Time-reversibility: N steps at +dt then N steps at -dt recover initial state
     * to near machine precision for both Verlet and Yoshida-4 (Newtonian & 1PN). */
    for (int pn = 0; pn <= 1; ++pn) {
        for (int m = 0; m < 2; ++m) {
            PhysicsIntegrator method = m == 0 ? PHYSICS_VERLET : PHYSICS_YOSHIDA4;
            Body b[2] = {initial[0], initial[1]};
            physics_compute_accelerations(b, 2);
            if (pn) physics_add_1pn_schwarzschild(b, 2);
            for (int s = 0; s < 200; ++s) physics_step_clock_from_accelerations(b, 2, 1800.0, method, pn != 0);
            for (int s = 0; s < 200; ++s) physics_step_clock_from_accelerations(b, 2, -1800.0, method, pn != 0);
            ASSERT_VEC3_CLOSE(b[1].position_m, initial[1].position_m, 1e-12 * a);
            ASSERT_VEC3_CLOSE(b[1].velocity_mps, initial[1].velocity_mps, 1e-12 * SOLAR_MERCURY_PERIHELION_SPEED_MPS);
        }
    }
}

static void scalar_kernel_reference(const Body *bodies, size_t count, Vec3d *out)
{
    for (size_t i = 0; i < count; ++i) {
        out[i] = vec3d_zero();
        for (size_t j = 0; j < count; ++j) {
            if (bodies[j].mass_kg != 0.0)
                out[i] = vec3d_add(out[i], gravitational_acceleration_from(&bodies[i], &bodies[j]));
        }
    }
    for (size_t p = 0; p < count; ++p) {
        if (!(bodies[p].j2 > 0.0) || !(bodies[p].mass_kg > 0.0) ||
            bodies[p].id == BODY_ID_NONE || bodies[p].id == BODY_ID_UNKNOWN) continue;
        for (size_t i = 0; i < count; ++i) {
            if (i == p || bodies[i].parent_id != bodies[p].id) continue;
            Vec3d acc = physics_oblateness_acceleration(&bodies[p], &bodies[i]);
            out[i] = vec3d_add(out[i], acc);
            if (bodies[i].mass_kg != 0.0)
                out[p] = vec3d_sub(out[p], vec3d_scale(acc, bodies[i].mass_kg / bodies[p].mass_kg));
        }
    }
}

static void test_multiblock_520_and_66_oblate_primary_kernel_bit_identity(void)
{
    /* Multi-block (> PHYSICS_TARGET_BLOCK = 512) gravity + oblateness parity. */
    static Body large[520];
    static Vec3d expected_large[520];
    for (size_t i = 0; i < 520; ++i) {
        BodyId id = (BodyId)(1000 + i);
        BodyId pid = i < 4 ? BODY_ID_NONE : (BodyId)(1000 + (i % 4));
        double mass = i < 4 ? 1e26 * (double)(i + 1) : (i % 11 == 0 ? 1e20 : 0.0);
        large[i] = body_create_identified("B", i < 4 ? BODY_KIND_PLANET : BODY_KIND_MOON,
            id, pid, mass, 1e6,
            (Vec3d){1e9 * (double)(i + 1), -2e8 * (double)((int)(i % 13) - 6), 3e8 * (double)((int)(i % 7) - 3)},
            vec3d_zero(), false);
        if (i < 4) {
            large[i].j2 = 0.015;
            large[i].j2_radius_m = 6e7;
            large[i].pole = (Vec3d){0.0, 0.8, 0.6};
        }
    }
    scalar_kernel_reference(large, 520, expected_large);
    physics_compute_accelerations(large, 520);
    for (size_t i = 0; i < 520; ++i) {
        assert(memcmp(&large[i].acceleration_mps2, &expected_large[i], sizeof(Vec3d)) == 0);
    }

    /* > PHYSICS_OBLATE_BATCH (64) oblate primaries, including a primary placed
     * between its moons so the non-contiguous fallback path is exercised too. */
    static Body many_oblate[200];
    static Vec3d expected_oblate[200];
    size_t idx = 0;
    for (size_t p = 0; p < 66; ++p) {
        BodyId pid = (BodyId)(2000 + p);
        double base_x = 1e10 * (double)(p + 1);
        Body m_before = body_create_identified("M0", BODY_KIND_MOON, (BodyId)(3000 + 2 * p), pid,
            p % 3 == 0 ? 1e20 : 0.0, 1e5, (Vec3d){base_x + 2e8, 3e7, -4e7}, vec3d_zero(), false);
        Body primary = body_create_identified("P", BODY_KIND_PLANET, pid, BODY_ID_NONE,
            5e26, 6e7, (Vec3d){base_x, 1e7 * (double)(p % 5), -2e7 * (double)(p % 3)}, vec3d_zero(), false);
        primary.j2 = 0.012;
        primary.j2_radius_m = 6e7;
        primary.pole = (Vec3d){0.0, 1.0, 0.0};
        Body m_after = body_create_identified("M1", BODY_KIND_MOON, (BodyId)(3001 + 2 * p), pid,
            0.0, 1e5, (Vec3d){base_x - 2.5e8, -5e7, 6e7}, vec3d_zero(), false);
        many_oblate[idx++] = m_before;
        many_oblate[idx++] = primary;
        many_oblate[idx++] = m_after;
    }
    scalar_kernel_reference(many_oblate, idx, expected_oblate);
    physics_compute_accelerations(many_oblate, idx);
    for (size_t i = 0; i < idx; ++i) {
        assert(memcmp(&many_oblate[i].acceleration_mps2, &expected_oblate[i], sizeof(Vec3d)) == 0);
    }
}

static void test_j2_potential_gradient_and_isolated_energy_conservation(void)
{
    Body planet = body_create_identified("Planet", BODY_KIND_PLANET, (BodyId)1, BODY_ID_NONE,
        5.6832e26, 6.0268e7, (Vec3d){1e8, -2e7, 3e7}, vec3d_zero(), false);
    planet.j2 = 0.016298;
    planet.j2_radius_m = 6.0268e7;
    double tilt = 0.47;
    planet.pole = (Vec3d){sin(tilt) * 0.6, cos(tilt), sin(tilt) * 0.8};

    const Vec3d offsets[3] = {
        {1.8e8, 5e7, -7e7},
        {-2.1e8, 1.4e8, 9e7},
        {4e7, -1.9e8, 1.3e8},
    };
    /* Optimal central-difference step ~1e-5 * r (~1000 m at r ~ 2e8 m) balances
     * O((eps/r)^2) truncation against floating-point subtraction roundoff. */
    const double eps = 1000.0;
    for (int k = 0; k < 3; ++k) {
        Body moon = body_create_identified("Moon", BODY_KIND_MOON, (BodyId)2, (BodyId)1,
            1.345e23, 2.5e6, vec3d_add(planet.position_m, offsets[k]), vec3d_zero(), false);
        Vec3d a_j2 = physics_oblateness_acceleration(&planet, &moon);
        double grad[3];
        for (int axis = 0; axis < 3; ++axis) {
            Body plus = moon, minus = moon;
            if (axis == 0) { plus.position_m.x += eps; minus.position_m.x -= eps; }
            else if (axis == 1) { plus.position_m.y += eps; minus.position_m.y -= eps; }
            else { plus.position_m.z += eps; minus.position_m.z -= eps; }
            grad[axis] = (physics_oblateness_potential_j(&planet, &plus) -
                physics_oblateness_potential_j(&planet, &minus)) / (2.0 * eps);
        }
        Vec3d from_pot = {-grad[0] / moon.mass_kg, -grad[1] / moon.mass_kg, -grad[2] / moon.mass_kg};
        ASSERT_VEC3_CLOSE(a_j2, from_pot, 1e-9 * vec3d_length(a_j2));
    }

    /* Isolated oblate planet + inclined massive moon conserves total K + U_N + U_J2. */
    planet.position_m = vec3d_zero();
    planet.velocity_mps = vec3d_zero();
    double a = 3.0 * planet.j2_radius_m;
    double mu = SOLAR_G * (planet.mass_kg + 1.345e23);
    double v = sqrt(mu / a);
    Body moon = body_create_identified("Moon", BODY_KIND_MOON, (BodyId)2, (BodyId)1,
        1.345e23, 2.5e6, (Vec3d){a, 0.0, 0.0}, (Vec3d){0.0, v * sin(0.5), -v * cos(0.5)}, false);
    Body pair[2] = {planet, moon};
    double e_init = 0.0;
    physics_compute_accelerations(pair, 2);
    for (int step = 0; step <= 2000; ++step) {
        double k_e = 0.5 * pair[0].mass_kg * vec3d_length_squared(pair[0].velocity_mps) +
            0.5 * pair[1].mass_kg * vec3d_length_squared(pair[1].velocity_mps);
        double dist = vec3d_length(vec3d_sub(pair[1].position_m, pair[0].position_m));
        double u_n = -SOLAR_G * pair[0].mass_kg * pair[1].mass_kg / dist;
        double u_j2 = physics_oblateness_potential_j(&pair[0], &pair[1]);
        double total = k_e + u_n + u_j2;
        if (step == 0) {
            e_init = total;
            assert(fabs(u_j2) > 1e-4 * fabs(u_n));
        } else {
            ASSERT_REL_CLOSE(total, e_init, 1e-10);
        }
        if (step < 2000) physics_step_from_accelerations(pair, 2, 5.0);
    }
}

static void test_j2_edge_cases_zero_mass_unknown_id_and_nan_parity(void)
{
    /* Massless body with j2 > 0 must not divide by zero / inject NaN into reaction. */
    Body massless_oblate[2] = {
        body_create_identified("Ghost", BODY_KIND_PLANET, (BodyId)50, BODY_ID_NONE,
            0.0, 1e6, vec3d_zero(), vec3d_zero(), false),
        body_create_identified("Moon", BODY_KIND_MOON, (BodyId)51, (BodyId)50,
            1e20, 1e5, (Vec3d){1e8, 2e7, 0.0}, vec3d_zero(), false)
    };
    massless_oblate[0].j2 = 0.015;
    massless_oblate[0].j2_radius_m = 1e6;
    massless_oblate[0].pole = (Vec3d){0.0, 1.0, 0.0};
    ASSERT_VEC3_CLOSE(physics_oblateness_acceleration(&massless_oblate[0], &massless_oblate[1]), vec3d_zero(), 0.0);
    ASSERT_CLOSE(physics_oblateness_potential_j(&massless_oblate[0], &massless_oblate[1]), 0.0, 0.0);
    physics_compute_accelerations(massless_oblate, 2);
    assert(isfinite(massless_oblate[0].acceleration_mps2.x) && isfinite(massless_oblate[1].acceleration_mps2.x));
    ASSERT_VEC3_CLOSE(massless_oblate[1].acceleration_mps2, vec3d_zero(), 0.0);

    /* BODY_ID_UNKNOWN and BODY_ID_NONE primaries are ignored identically by scalar and kernel. */
    BodyId bad_ids[2] = {BODY_ID_UNKNOWN, BODY_ID_NONE};
    for (int k = 0; k < 2; ++k) {
        Body pair[2] = {
            body_create_identified("Unknown", BODY_KIND_PLANET, bad_ids[k], BODY_ID_NONE,
                1e26, 6e7, vec3d_zero(), vec3d_zero(), false),
            body_create_identified("Orphan", BODY_KIND_MOON, (BodyId)77, bad_ids[k],
                1e20, 1e5, (Vec3d){2e8, 3e7, 0.0}, vec3d_zero(), false)
        };
        pair[0].j2 = 0.02;
        pair[0].j2_radius_m = 6e7;
        pair[0].pole = (Vec3d){0.0, 1.0, 0.0};
        ASSERT_VEC3_CLOSE(physics_oblateness_acceleration(&pair[0], &pair[1]), vec3d_zero(), 0.0);
        ASSERT_CLOSE(physics_oblateness_potential_j(&pair[0], &pair[1]), 0.0, 0.0);
        Vec3d newton = gravitational_acceleration_from(&pair[1], &pair[0]);
        physics_compute_accelerations(pair, 2);
        assert(memcmp(&pair[1].acceleration_mps2, &newton, sizeof(Vec3d)) == 0);
    }

    /* NaN position propagates in both physics_oblateness_acceleration and compute_j2_block. */
    Body nan_pair[2] = {
        body_create_identified("Planet", BODY_KIND_PLANET, (BodyId)1, BODY_ID_NONE,
            1e26, 6e7, vec3d_zero(), vec3d_zero(), false),
        body_create_identified("BadMoon", BODY_KIND_MOON, (BodyId)2, (BodyId)1,
            0.0, 0.0, (Vec3d){NAN, 1e8, 0.0}, vec3d_zero(), false)
    };
    nan_pair[0].j2 = 0.015;
    nan_pair[0].j2_radius_m = 6e7;
    nan_pair[0].pole = (Vec3d){0.0, 1.0, 0.0};
    Vec3d scalar_nan = physics_oblateness_acceleration(&nan_pair[0], &nan_pair[1]);
    assert(isnan(scalar_nan.x) && isnan(scalar_nan.y) && isnan(scalar_nan.z));
    physics_compute_accelerations(nan_pair, 2);
    assert(isnan(nan_pair[1].acceleration_mps2.x));
}

static void test_masked_and_batch_kernel_bit_identity_and_nan_edge_cases(void)
{
    /* Masked kernel (<=512 and >512) preserves unskipped targets bit-for-bit,
     * leaves skipped target accelerations untouched, and matches scalar NaN/zero rules. */
    static Body small[40];
    static Vec3d expected[40];
    uint8_t skip[40] = {0};
    for (size_t i = 0; i < 40; ++i) {
        BodyId id = (BodyId)(100 + i);
        BodyId pid = i < 2 ? BODY_ID_NONE : (BodyId)(100 + (i % 2));
        double mass = i < 6 ? 1e26 * (double)(i + 1) : 0.0;
        small[i] = body_create_identified("B", i < 2 ? BODY_KIND_PLANET : BODY_KIND_MOON,
            id, pid, mass, 1e6,
            (Vec3d){1e9 * (double)(i + 1), -2e8 * (double)((int)(i % 9) - 4), 3e8 * (double)((int)(i % 7) - 3)},
            (Vec3d){100.0 * (double)(i % 5), -250.0, 50.0 * (double)(i % 3)}, i == 0);
        if (i < 2) {
            small[i].j2 = 0.016;
            small[i].j2_radius_m = 6e7;
            small[i].pole = (Vec3d){0.0, 0.8, 0.6};
        }
        if (i >= 10 && (i % 3) == 0) {
            skip[i] = 1;
            small[i].acceleration_mps2 = (Vec3d){42.0, -7.0, 13.0};
        }
    }
    scalar_kernel_reference(small, 40, expected);
    physics_compute_accelerations_masked(small, 40, skip);
    for (size_t i = 0; i < 40; ++i) {
        if (skip[i]) {
            Vec3d sentinel = {42.0, -7.0, 13.0};
            assert(memcmp(&small[i].acceleration_mps2, &sentinel, sizeof(Vec3d)) == 0);
        } else {
            assert(memcmp(&small[i].acceleration_mps2, &expected[i], sizeof(Vec3d)) == 0);
        }
    }

    /* Persistent SoA Verlet batch matches scalar physics_step bit-for-bit (subcycle_active = false). */
    Body seq[40], batched[40];
    memcpy(seq, small, sizeof(small));
    memcpy(batched, small, sizeof(small));
    physics_compute_accelerations(seq, 40);
    physics_compute_accelerations(batched, 40);
    for (int s = 0; s < 32; ++s) {
        physics_step_from_accelerations(seq, 40, 15.0);
    }
    physics_verlet_batch_begin(batched, 40, NULL);
    physics_verlet_batch_step(15.0, 0, 13, false);
    physics_verlet_batch_sync_positions(batched, 40);
    for (size_t i = 0; i < 40; ++i) {
        assert(isfinite(batched[i].position_m.x));
    }
    physics_verlet_batch_step(15.0, 13, 19, false);
    physics_verlet_batch_end(batched, 40);
    for (size_t i = 0; i < 40; ++i) {
        assert(memcmp(&batched[i].position_m, &seq[i].position_m, sizeof(Vec3d)) == 0);
        assert(memcmp(&batched[i].velocity_mps, &seq[i].velocity_mps, sizeof(Vec3d)) == 0);
        assert(memcmp(&batched[i].acceleration_mps2, &seq[i].acceleration_mps2, sizeof(Vec3d)) == 0);
    }

    /* Multi-block (>512) masked parity. */
    static Body large[530];
    static Vec3d expected_large[530];
    static uint8_t skip_large[530];
    for (size_t i = 0; i < 530; ++i) {
        skip_large[i] = (i > 10 && (i % 5) == 0) ? 1 : 0;
        large[i] = body_create_identified("L", i < 3 ? BODY_KIND_PLANET : BODY_KIND_MOON,
            (BodyId)(5000 + i), i < 3 ? BODY_ID_NONE : (BodyId)(5000 + (i % 3)),
            i < 3 ? 2e26 : 0.0, 1e6,
            (Vec3d){2e9 * (double)(i + 1), 1e8 * (double)(i % 11), -3e8 * (double)(i % 7)},
            vec3d_zero(), false);
        if (i < 3) {
            large[i].j2 = 0.015;
            large[i].j2_radius_m = 6e7;
            large[i].pole = (Vec3d){0.0, 1.0, 0.0};
        }
        if (skip_large[i]) {
            large[i].acceleration_mps2 = (Vec3d){99.0, 88.0, 77.0};
        }
    }
    scalar_kernel_reference(large, 530, expected_large);
    physics_compute_accelerations_masked(large, 530, skip_large);
    for (size_t i = 0; i < 530; ++i) {
        if (skip_large[i]) {
            Vec3d sentinel = {99.0, 88.0, 77.0};
            assert(memcmp(&large[i].acceleration_mps2, &sentinel, sizeof(Vec3d)) == 0);
        } else {
            assert(memcmp(&large[i].acceleration_mps2, &expected_large[i], sizeof(Vec3d)) == 0);
        }
    }

    /* Gravity branchless NaN / coincident checks: coincident finite bodies contribute
     * 0.0 identically to scalar, and a NaN-coordinate target propagates NaN. */
    Body grav_edge[3] = {
        body_create("CoincidentA", BODY_KIND_STAR, 1e24, 1e5, (Vec3d){100.0, 200.0, -50.0}, vec3d_zero(), false),
        body_create("CoincidentB", BODY_KIND_PLANET, 2e24, 1e5, (Vec3d){100.0, 200.0, -50.0}, vec3d_zero(), false),
        body_create("NaNTarget", BODY_KIND_MOON, 0.0, 0.0, (Vec3d){NAN, 0.0, 0.0}, vec3d_zero(), false)
    };
    Vec3d edge_expected[3];
    scalar_kernel_reference(grav_edge, 3, edge_expected);
    physics_compute_accelerations(grav_edge, 3);
    assert(memcmp(&grav_edge[0].acceleration_mps2, &edge_expected[0], sizeof(Vec3d)) == 0);
    assert(memcmp(&grav_edge[1].acceleration_mps2, &edge_expected[1], sizeof(Vec3d)) == 0);
    assert(isnan(grav_edge[2].acceleration_mps2.x));
}

static void test_adversarial_batch_hardening_and_yoshida4_parity(void)
{
    /* Invalid arguments and > PHYSICS_TARGET_BLOCK must fail closed. */
    Body one = body_create("S", BODY_KIND_STAR, 1e24, 1e6, vec3d_zero(), vec3d_zero(), true);
    assert(!physics_verlet_batch_begin(NULL, 1, NULL));
    assert(!physics_verlet_batch_begin(&one, 0, NULL));
    assert(!physics_verlet_batch_begin(&one, PHYSICS_TARGET_BLOCK + 1, NULL));

    /* Adversarial massive body marked in slow_mask must be rejected cleanly. */
    uint8_t bad_slow[1] = {1};
    assert(!physics_verlet_batch_begin(&one, 1, bad_slow));

    /* Adversarial duplicate oblate primary IDs with many moons would overflow
     * PHYSICS_TARGET_BLOCK if accepted into batch moon lists; must reject cleanly
     * while scalar/masked physics_compute_accelerations stays bit-identical. */
    static Body dup_oblate[320];
    static Vec3d dup_expected[320];
    for (size_t i = 0; i < 320; ++i) {
        bool is_primary = i < 2;
        dup_oblate[i] = body_create_identified(is_primary ? "DupP" : "Moon",
            is_primary ? BODY_KIND_PLANET : BODY_KIND_MOON,
            is_primary ? (BodyId)777 : (BodyId)(2000 + i),
            is_primary ? BODY_ID_NONE : (BodyId)777,
            is_primary ? 5e26 : 0.0, 1e6,
            (Vec3d){1e9 * (double)(i + 1), -1e8 * (double)(i % 7), 2e8 * (double)(i % 5)},
            vec3d_zero(), false);
        if (is_primary) {
            dup_oblate[i].j2 = 0.015;
            dup_oblate[i].j2_radius_m = 6e7;
            dup_oblate[i].pole = (Vec3d){0.0, 1.0, 0.0};
        }
    }
    assert(!physics_verlet_batch_begin(dup_oblate, 320, NULL));
    scalar_kernel_reference(dup_oblate, 320, dup_expected);
    physics_compute_accelerations(dup_oblate, 320);
    for (size_t i = 0; i < 320; ++i) {
        assert(memcmp(&dup_oblate[i].acceleration_mps2, &dup_expected[i], sizeof(Vec3d)) == 0);
    }

    /* Mid-array fixed bodies and subnormal/huge coordinates keep exact parity. */
    Body tricky[12];
    for (size_t i = 0; i < 12; ++i) {
        tricky[i] = body_create_identified("T", i == 0 ? BODY_KIND_STAR : BODY_KIND_PLANET,
            (BodyId)(900 + i), i == 0 ? BODY_ID_NONE : (BodyId)900,
            i < 6 ? 1e24 * (double)(i + 1) : 0.0, 1e5,
            (Vec3d){1e9 * (double)(i + 1), 1e8 * (double)(i % 3), -2e8 * (double)(i % 4)},
            (Vec3d){10.0 * (double)i, -5.0 * (double)i, 2.0 * (double)i},
            i == 0 || i == 4 || i == 9);
    }
    Body tricky_seq[12];
    memcpy(tricky_seq, tricky, sizeof(tricky));
    physics_compute_accelerations(tricky_seq, 12);
    for (int s = 0; s < 16; ++s) physics_step_from_accelerations(tricky_seq, 12, 15.0);
    assert(physics_verlet_batch_begin(tricky, 12, NULL));
    physics_verlet_batch_prime_accelerations(false);
    physics_verlet_batch_step(15.0, 0, 16, false);
    physics_verlet_batch_end(tricky, 12);
    for (size_t i = 0; i < 12; ++i) {
        assert(memcmp(&tricky[i].position_m, &tricky_seq[i].position_m, sizeof(Vec3d)) == 0);
        assert(memcmp(&tricky[i].velocity_mps, &tricky_seq[i].velocity_mps, sizeof(Vec3d)) == 0);
        assert(memcmp(&tricky[i].acceleration_mps2, &tricky_seq[i].acceleration_mps2, sizeof(Vec3d)) == 0);
    }

    /* Yoshida-4 persistent SoA batch matches scalar yoshida4 bit-for-bit,
     * including J2 oblateness, min_dist_sq tracking, and swept contact detection. */
    Body y4_seq[10], y4_batch[10];
    for (size_t i = 0; i < 10; ++i) {
        y4_seq[i] = body_create_identified("Y", i == 0 ? BODY_KIND_PLANET : BODY_KIND_MOON,
            (BodyId)(400 + i), i == 0 ? BODY_ID_NONE : (BodyId)400,
            i == 0 ? 5.6832e26 : (i < 4 ? 1e22 : 0.0), i == 0 ? 6e7 : 5e5,
            (Vec3d){i == 0 ? 0.0 : 2e8 * (double)i, 1e7 * (double)(i % 3), -2e7 * (double)(i % 2)},
            (Vec3d){0.0, 200.0 * (double)(i % 2), i == 0 ? 0.0 : -12000.0 / sqrt((double)i)},
            i == 0);
        if (i == 0) {
            y4_seq[i].j2 = 0.016298;
            y4_seq[i].j2_radius_m = 6.0268e7;
            y4_seq[i].pole = (Vec3d){0.0, 1.0, 0.0};
        }
    }
    memcpy(y4_batch, y4_seq, sizeof(y4_seq));
    physics_compute_accelerations(y4_seq, 10);
    double expected_min_d2 = INFINITY;
    for (int s = 0; s < 24; ++s) {
        physics_step_yoshida4_from_accelerations(y4_seq, 10, 30.0);
        double d2 = vec3d_length_squared(vec3d_sub(y4_seq[1].position_m, y4_seq[0].position_m));
        if (d2 < expected_min_d2) expected_min_d2 = d2;
    }
    PhysicsBatchTrack track = {.subject_orig = 1, .parent_orig = 0, .min_dist_sq = INFINITY, .monitor_contact = true};
    assert(physics_verlet_batch_begin(y4_batch, 10, NULL));
    physics_verlet_batch_prime_accelerations(false);
    physics_yoshida4_batch_step_tracked(30.0, 0, 24, &track);
    physics_verlet_batch_end(y4_batch, 10);
    assert(track.contact_tick == 0);
    assert(memcmp(&track.min_dist_sq, &expected_min_d2, sizeof(double)) == 0);
    for (size_t i = 0; i < 10; ++i) {
        assert(memcmp(&y4_batch[i].position_m, &y4_seq[i].position_m, sizeof(Vec3d)) == 0);
        assert(memcmp(&y4_batch[i].velocity_mps, &y4_seq[i].velocity_mps, sizeof(Vec3d)) == 0);
        assert(memcmp(&y4_batch[i].acceleration_mps2, &y4_seq[i].acceleration_mps2, sizeof(Vec3d)) == 0);
    }
}

int main(void)
{
    test_optimized_accelerations_match_pairwise_formula();
    test_massless_particles_feel_gravity_without_backreaction();
    test_j2_nodal_precession_matches_the_secular_rate();
    test_j2_conserves_momentum();
    test_yoshida4_fourth_order_convergence();
    test_schwarzschild_1pn_acceleration_and_newtonian_default();
    test_1pn_verlet_and_yoshida4_convergence_and_reversibility();
    test_multiblock_520_and_66_oblate_primary_kernel_bit_identity();
    test_j2_potential_gradient_and_isolated_energy_conservation();
    test_j2_edge_cases_zero_mass_unknown_id_and_nan_parity();
    test_masked_and_batch_kernel_bit_identity_and_nan_edge_cases();
    test_adversarial_batch_hardening_and_yoshida4_parity();
    test_sun_only_body_acceleration_is_zero();
    test_solar_gravity_at_one_au_has_expected_magnitude_and_direction();
    test_zero_distance_contributes_no_acceleration();
    test_step_keeps_fixed_sun_at_origin();
    test_step_moves_unaccelerated_body_linearly();
    puts("test_physics passed");
    return 0;
}
