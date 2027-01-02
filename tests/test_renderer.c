#include "require_assert.h"

#include <assert.h>
#include <math.h>
#include <string.h>
#include <stdio.h>

#include "app/body_trails.h"
#include "sim/physics.h"
#include "render/renderer.h"
#include "sim/constants.h"
#include "sim/lessons.h"
#include "sim/scene_epoch.h"
#include "sim/solar_system.h"
#include "render/render_scale.h"

_Static_assert(sizeof(((RenderResources *)0)->dot) == sizeof(Texture2D), "dot texture slot");
_Static_assert(sizeof(((RenderFrameCache *)0)->corot_ref) == SOLAR_SYSTEM_BODY_CAPACITY * sizeof(int), "corot_ref size");
_Static_assert(sizeof(((RenderResources *)0)->faint_star_meshes) == 8 * sizeof(Mesh), "faint star mesh array");
_Static_assert(sizeof(((RenderResources *)0)->faint_star_counts) == 8 * sizeof(size_t), "faint star counts");
_Static_assert(sizeof(((RenderResources *)0)->corona) == sizeof(Texture2D), "corona texture slot");

static void assert_close(double actual, double expected, double epsilon)
{
    assert(fabs(actual - expected) <= epsilon);
}

static void test_real_scale_radius_uses_physical_meter_scale(void)
{
    Body earth = solar_system_create_earth_at_perihelion();
    Body moon = solar_system_create_moon_at_perigee_near_earth(&earth);

    assert_close(renderer_body_radius(&earth, RENDER_SCALE_REAL), meters_to_render_units(SOLAR_EARTH_RADIUS_M), 1e-12);
    assert_close(renderer_body_radius(&moon, RENDER_SCALE_REAL), meters_to_render_units(SOLAR_MOON_RADIUS_M), 1e-12);
}

static void test_real_scale_position_uses_physical_meter_scale(void)
{
    SolarSystem system = solar_system_create_sun_mercury_venus_earth_moon();
    Vec3d earth_position = renderer_body_position(&system, 3, RENDER_SCALE_REAL);
    Vec3d moon_position = renderer_body_position(&system, 4, RENDER_SCALE_REAL);
    Vec3d expected_earth = meters_vec_to_render_vec3d(system.bodies[3].position_m);
    Vec3d expected_moon = meters_vec_to_render_vec3d(system.bodies[4].position_m);

    assert_close(earth_position.x, expected_earth.x, 1e-12);
    assert_close(earth_position.y, expected_earth.y, 1e-12);
    assert_close(earth_position.z, expected_earth.z, 1e-12);
    assert_close(moon_position.x, expected_moon.x, 1e-12);
    assert_close(moon_position.y, expected_moon.y, 1e-12);
    assert_close(moon_position.z, expected_moon.z, 1e-12);
}

static void test_illustrative_planets_keep_old_visible_radius(void)
{
    Body earth = solar_system_create_earth_at_perihelion();
    Body mars = solar_system_create_mars_at_perihelion();

    assert_close(renderer_body_radius(&earth, RENDER_SCALE_ILLUSTRATIVE), SOLAR_ILLUSTRATIVE_PLANET_RADIUS, 1e-6);
    assert_close(renderer_body_radius(&mars, RENDER_SCALE_ILLUSTRATIVE), SOLAR_ILLUSTRATIVE_PLANET_RADIUS, 1e-6);
}

static void test_real_scale_mars_radius_uses_physical_meter_scale(void)
{
    Body mars = solar_system_create_mars_at_perihelion();

    assert_close(renderer_body_radius(&mars, RENDER_SCALE_REAL), meters_to_render_units(SOLAR_MARS_RADIUS_M), 1e-12);
}

static void test_vesta_uses_physical_radius_in_real_scale_and_distinct_illustrative_radius(void)
{
    Body vesta = solar_system_create_vesta_at_perihelion();

    assert_close(renderer_body_radius(&vesta, RENDER_SCALE_REAL), meters_to_render_units(SOLAR_VESTA_RADIUS_M), 1e-12);
    assert_close(renderer_body_radius(&vesta, RENDER_SCALE_ILLUSTRATIVE), SOLAR_ILLUSTRATIVE_ASTEROID_RADIUS, 1e-6);
    assert(renderer_body_radius(&vesta, RENDER_SCALE_ILLUSTRATIVE) < SOLAR_ILLUSTRATIVE_PLANET_RADIUS);
}

static void test_jupiter_uses_planet_scale_and_distinct_catalog_color(void)
{
    Body jupiter = solar_system_create_jupiter_at_perihelion();
    Color color = renderer_body_color(&jupiter);

    assert_close(renderer_body_radius(&jupiter, RENDER_SCALE_REAL), meters_to_render_units(SOLAR_JUPITER_RADIUS_M), 1e-12);
    assert_close(renderer_body_radius(&jupiter, RENDER_SCALE_ILLUSTRATIVE), SOLAR_ILLUSTRATIVE_PLANET_RADIUS, 1e-6);
    assert(color.r == 206 && color.g == 164 && color.b == 118 && color.a == 255);
}

static void test_saturn_uses_planet_scale_ring_extent_and_distinct_color(void)
{
    Body saturn = solar_system_create_saturn_at_perihelion();
    Color color = renderer_body_color(&saturn);

    assert_close(renderer_body_radius(&saturn, RENDER_SCALE_REAL), meters_to_render_units(SOLAR_SATURN_RADIUS_M), 1e-12);
    assert_close(renderer_body_radius(&saturn, RENDER_SCALE_ILLUSTRATIVE), SOLAR_ILLUSTRATIVE_PLANET_RADIUS, 1e-6);
    assert_close(renderer_body_visual_radius(&saturn, RENDER_SCALE_REAL),
        meters_to_render_units(SOLAR_SATURN_RING_OUTER_RADIUS_M), 1e-12);
    assert(renderer_body_visual_radius(&saturn, RENDER_SCALE_ILLUSTRATIVE) >
        renderer_body_radius(&saturn, RENDER_SCALE_ILLUSTRATIVE));
    assert_close(SOLAR_SATURN_AXIAL_TILT_DEGREES, 26.73, 1e-12);
    assert(color.r == 218 && color.g == 190 && color.b == 130 && color.a == 255);
}

static void test_outer_planets_use_planet_scale_and_distinct_colors(void)
{
    Body bodies[] = {solar_system_create_uranus_at_perihelion(), solar_system_create_neptune_at_perihelion()};
    const double radii[] = {SOLAR_URANUS_RADIUS_M, SOLAR_NEPTUNE_RADIUS_M};
    const Color colors[] = {{139, 211, 220, 255}, {72, 113, 216, 255}};
    for (size_t i = 0; i < 2; ++i) {
        Color color = renderer_body_color(&bodies[i]);
        assert_close(renderer_body_radius(&bodies[i], RENDER_SCALE_REAL), meters_to_render_units(radii[i]), 1e-12);
        assert_close(renderer_body_radius(&bodies[i], RENDER_SCALE_ILLUSTRATIVE), SOLAR_ILLUSTRATIVE_PLANET_RADIUS, 1e-6);
        assert(color.r == colors[i].r && color.g == colors[i].g && color.b == colors[i].b && color.a == colors[i].a);
    }
}

static void test_illustrative_moon_is_smaller_but_still_visible(void)
{
    Body earth = solar_system_create_earth_at_perihelion();
    Body moon = solar_system_create_moon_at_perigee_near_earth(&earth);

    float earth_radius = renderer_body_radius(&earth, RENDER_SCALE_ILLUSTRATIVE);
    float moon_radius = renderer_body_radius(&moon, RENDER_SCALE_ILLUSTRATIVE);
    float expected_moon_radius = SOLAR_ILLUSTRATIVE_PLANET_RADIUS * (float)(SOLAR_MOON_RADIUS_M / SOLAR_EARTH_RADIUS_M);

    assert_close(moon_radius, expected_moon_radius, 1e-6);
    assert(moon_radius > meters_to_render_units(SOLAR_MOON_RADIUS_M));
    assert(earth_radius > moon_radius);
}

static void test_illustrative_earth_and_moon_do_not_overlap_at_perigee(void)
{
    SolarSystem system = solar_system_create_sun_mercury_venus_earth_moon();
    Vec3d earth_position = renderer_body_position(&system, 3, RENDER_SCALE_ILLUSTRATIVE);
    Vec3d moon_position = renderer_body_position(&system, 4, RENDER_SCALE_ILLUSTRATIVE);
    double render_distance = vec3d_length(vec3d_sub(moon_position, earth_position));

    double combined_radius =
        renderer_body_radius(&system.bodies[3], RENDER_SCALE_ILLUSTRATIVE) +
        renderer_body_radius(&system.bodies[4], RENDER_SCALE_ILLUSTRATIVE);

    assert(combined_radius < render_distance);
}


static void test_illustrative_martian_moons_are_visible_and_outside_mars(void)
{
    SolarSystem system = solar_system_create_sun_mercury_venus_earth_moon_mars_phobos_deimos();
    Vec3d mars_position = renderer_body_position(&system, 5, RENDER_SCALE_ILLUSTRATIVE);
    Vec3d phobos_position = renderer_body_position(&system, 6, RENDER_SCALE_ILLUSTRATIVE);
    Vec3d deimos_position = renderer_body_position(&system, 7, RENDER_SCALE_ILLUSTRATIVE);
    double phobos_distance = vec3d_length(vec3d_sub(phobos_position, mars_position));
    double deimos_distance = vec3d_length(vec3d_sub(deimos_position, mars_position));
    double mars_radius = renderer_body_radius(&system.bodies[5], RENDER_SCALE_ILLUSTRATIVE);
    double phobos_radius = renderer_body_radius(&system.bodies[6], RENDER_SCALE_ILLUSTRATIVE);
    double deimos_radius = renderer_body_radius(&system.bodies[7], RENDER_SCALE_ILLUSTRATIVE);

    assert(phobos_radius > 0.0);
    assert(deimos_radius > 0.0);
    assert(phobos_radius < mars_radius);
    assert(deimos_radius < mars_radius);
    assert(mars_radius + phobos_radius < phobos_distance);
    assert(mars_radius + deimos_radius < deimos_distance);
}

static void test_real_scale_trail_point_uses_physical_meter_scale(void)
{
    SolarSystem system = solar_system_create_sun_mercury_venus_earth_moon();
    BodyTrails trails = body_trails_create();
    body_trails_record_system(&trails, &system);

    Vec3d actual = renderer_trail_point_position(&system, &trails, 3, 0, RENDER_SCALE_REAL);
    Vec3d expected = meters_vec_to_render_vec3d(system.bodies[3].position_m);

    assert_close(actual.x, expected.x, 1e-12);
    assert_close(actual.y, expected.y, 1e-12);
    assert_close(actual.z, expected.z, 1e-12);
    body_trails_destroy(&trails);
}

static void test_illustrative_moon_trail_uses_expanded_parent_relative_position(void)
{
    SolarSystem system = solar_system_create_sun_mercury_venus_earth_moon();
    BodyTrails trails = body_trails_create();
    body_trails_record_system(&trails, &system);

    Vec3d actual = renderer_trail_point_position(&system, &trails, 4, 0, RENDER_SCALE_ILLUSTRATIVE);
    Vec3d earth = meters_vec_to_render_vec3d(system.bodies[3].position_m);
    Vec3d moon = meters_vec_to_render_vec3d(system.bodies[4].position_m);
    Vec3d expected = vec3d_add(earth, vec3d_scale(vec3d_sub(moon, earth), SOLAR_ILLUSTRATIVE_MOON_DISTANCE_FACTOR));

    assert_close(actual.x, expected.x, 1e-12);
    assert_close(actual.y, expected.y, 1e-12);
    assert_close(actual.z, expected.z, 1e-12);
    body_trails_destroy(&trails);
}


static void test_illustrative_phobos_trail_matches_visible_body_position(void)
{
    SolarSystem system = solar_system_create_sun_mercury_venus_earth_moon_mars_phobos_deimos();
    BodyTrails trails = body_trails_create();
    body_trails_record_system(&trails, &system);

    Vec3d body_position = renderer_body_position(&system, 6, RENDER_SCALE_ILLUSTRATIVE);
    Vec3d trail_position = renderer_trail_point_position(&system, &trails, 6, 0, RENDER_SCALE_ILLUSTRATIVE);

    assert_close(trail_position.x, body_position.x, 1e-12);
    assert_close(trail_position.y, body_position.y, 1e-12);
    assert_close(trail_position.z, body_position.z, 1e-12);
    body_trails_destroy(&trails);
}

static void test_illustrative_satellite_position_uses_parent_metadata_not_name(void)
{
    SolarSystem system = solar_system_create_sun_mercury_venus_earth_moon_mars_phobos_deimos();
    system.bodies[6].name = "Inner Mars Moon";

    Vec3d mars_position = renderer_body_position(&system, 5, RENDER_SCALE_ILLUSTRATIVE);
    Vec3d phobos_position = renderer_body_position(&system, 6, RENDER_SCALE_ILLUSTRATIVE);
    double render_distance = vec3d_length(vec3d_sub(phobos_position, mars_position));
    double combined_radius =
        renderer_body_radius(&system.bodies[5], RENDER_SCALE_ILLUSTRATIVE) +
        renderer_body_radius(&system.bodies[6], RENDER_SCALE_ILLUSTRATIVE);

    assert(combined_radius < render_distance);
}

static void test_body_color_uses_catalog_id_not_name(void)
{
    Body mars = solar_system_create_mars_at_perihelion();
    mars.name = "Red Planet";

    Color color = renderer_body_color(&mars);

    assert(color.r == ORANGE.r);
    assert(color.g == ORANGE.g);
    assert(color.b == ORANGE.b);
    assert(color.a == ORANGE.a);
}

static void test_vesta_color_uses_catalog_id_not_name(void)
{
    Body vesta = solar_system_create_vesta_at_perihelion();
    vesta.name = "Main Belt Target";

    Color color = renderer_body_color(&vesta);

    assert(color.r == LIGHTGRAY.r);
    assert(color.g == LIGHTGRAY.g);
    assert(color.b == LIGHTGRAY.b);
    assert(color.a == LIGHTGRAY.a);
}

static void test_deimos_mimas_and_uranian_moons_use_honest_albedo_colors(void)
{
    Body deimos = body_create_identified("Deimos", BODY_KIND_MOON, BODY_ID_DEIMOS, BODY_ID_MARS, 1.4e15, 6200, vec3d_zero(), vec3d_zero(), false);
    Color dc = renderer_body_color(&deimos);
    assert(dc.r == 132 && dc.g == 120 && dc.b == 108 && dc.a == 255);

    Body mimas = body_create_identified("Mimas", BODY_KIND_MOON, (BodyId)601, BODY_ID_SATURN, 3.75e19, 198200, vec3d_zero(), vec3d_zero(), false);
    Color mc = renderer_body_color(&mimas);
    assert(mc.r > 210 && mc.g > 210 && mc.b > 210);
    assert(!(mc.r == LIGHTGRAY.r && mc.g == LIGHTGRAY.g && mc.b == LIGHTGRAY.b));

    /* Measured geometric albedos: Ariel (~0.53) > Miranda (~0.32) > Titania (~0.27) > Oberon (~0.23) > Umbriel (~0.21). */
    const BodyId uranian_ids[5] = {(BodyId)701, (BodyId)705, (BodyId)703, (BodyId)704, (BodyId)702};
    Color uc[5];
    for (int k = 0; k < 5; ++k) {
        Body moon = body_create_identified("Uranian", BODY_KIND_MOON, uranian_ids[k], BODY_ID_URANUS, 1e20, 5e5, vec3d_zero(), vec3d_zero(), false);
        uc[k] = renderer_body_color(&moon);
        assert(!(uc[k].r == LIGHTGRAY.r && uc[k].g == LIGHTGRAY.g && uc[k].b == LIGHTGRAY.b));
        if (k > 0) assert(uc[k].g < uc[k - 1].g);
    }
}

static void test_corotating_trail_frame_preserves_l4_and_falls_back_cleanly(void)
{
    assert(RENDER_TRAILS_COROTATING == 2);

    /* 1. Fixed star + rigid circular rotation: an L4 point stays stationary. */
    {
        SolarSystem system = solar_system_create_sun_only();
        Body jupiter = solar_system_create_jupiter_at_perihelion();
        Body trojan = body_create_identified("L4 point", BODY_KIND_ASTEROID, (BodyId)1000001, BODY_ID_SUN,
            0.0, 0.0, vec3d_zero(), vec3d_zero(), false);
        trojan.mass_quality = trojan.radius_quality = PHYSICAL_UNKNOWN;
        assert(solar_system_append(&system, &jupiter));
        assert(solar_system_append(&system, &trojan));

        const double r = SOLAR_JUPITER_SEMI_MAJOR_AXIS_M;
        const double pi = acos(-1.0);
        const double angles_deg[] = {0.0, 40.0, 110.0, 215.0};
        BodyTrails trails = body_trails_create();
        for (size_t k = 0; k < sizeof(angles_deg) / sizeof(angles_deg[0]); ++k) {
            double phi = angles_deg[k] * pi / 180.0;
            double phi_l4 = phi + pi / 3.0;
            system.bodies[1].position_m = (Vec3d){r * cos(phi), 0.0, -r * sin(phi)};
            system.bodies[2].position_m = (Vec3d){r * cos(phi_l4), 0.0, -r * sin(phi_l4)};
            system.elapsed_seconds = (double)k * 300.0;
            body_trails_record_system(&trails, &system);
        }

        for (int mode = RENDER_SCALE_ILLUSTRATIVE; mode <= RENDER_SCALE_REAL; ++mode) {
            RenderFrameCache cache;
            renderer_frame_cache_build(&cache, &system, (RenderScaleMode)mode);
            assert(cache.corot_ref[0] == -1);
            assert(cache.corot_ref[1] == 1);
            assert(cache.corot_ref[2] == 1);
            Vec3d jup_now = renderer_body_position(&system, 1, (RenderScaleMode)mode);
            Vec3d l4_now = renderer_body_position(&system, 2, (RenderScaleMode)mode);
            for (size_t j = 0; j < body_trails_point_count(&trails, 2); ++j) {
                Vec3d slow_j = renderer_trail_point_in_frame(&system, &trails, 1, j, (RenderScaleMode)mode, RENDER_TRAILS_COROTATING);
                Vec3d fast_j = renderer_trail_point_cached(&cache, &system, &trails, 1, j, (RenderScaleMode)mode, RENDER_TRAILS_COROTATING);
                assert(slow_j.x == fast_j.x && slow_j.y == fast_j.y && slow_j.z == fast_j.z);
                assert(vec3d_length(vec3d_sub(slow_j, jup_now)) < 1e-11);

                Vec3d slow_t = renderer_trail_point_in_frame(&system, &trails, 2, j, (RenderScaleMode)mode, RENDER_TRAILS_COROTATING);
                Vec3d fast_t = renderer_trail_point_cached(&cache, &system, &trails, 2, j, (RenderScaleMode)mode, RENDER_TRAILS_COROTATING);
                assert(slow_t.x == fast_t.x && slow_t.y == fast_t.y && slow_t.z == fast_t.z);
                assert(vec3d_length(vec3d_sub(slow_t, l4_now)) < 1e-11);
            }
        }
        body_trails_destroy(&trails);
    }

    /* 2. Moving Sun (LESSON_LAGRANGE): perturbed Trojan oscillates along L4 arc. */
    {
        SolarSystem lagrange;
        assert(lesson_create(LESSON_LAGRANGE, 1.0, &lagrange));
        assert(!lagrange.bodies[0].fixed);
        BodyTrails trails = body_trails_create();
        body_trails_record_system(&trails, &lagrange);

        const double dt = 43200.0; /* 12 h Yoshida-4 step keeps the 49.3-yr L4 libration 6x faster under sanitizers */
        const int steps_per_sample = 60 * 2; /* 60 days per trail sample */
        for (int s = 0; s < 300; ++s) { /* ~49.3 years (>4 Jupiter orbits) */
            for (int k = 0; k < steps_per_sample; ++k) {
                physics_step_with_integrator(lagrange.bodies, lagrange.body_count, dt, PHYSICS_YOSHIDA4);
            }
            lagrange.elapsed_seconds += (double)steps_per_sample * dt;
            body_trails_record_system(&trails, &lagrange);
        }

        RenderFrameCache cache;
        renderer_frame_cache_build(&cache, &lagrange, RENDER_SCALE_REAL);
        assert(cache.parent[0] == -1 && cache.corot_ref[0] == -1);
        assert(cache.parent[1] == 0 && cache.corot_ref[1] == 1);
        assert(cache.parent[2] == 0 && cache.corot_ref[2] == 1);

        const size_t n = body_trails_point_count(&trails, 2);
        assert(n >= 200);
        Vec3d sun_now = cache.position[0];
        Vec3d jup_rel = vec3d_sub(cache.position[1], sun_now);
        double jup_angle = atan2(-jup_rel.z, jup_rel.x);
        double jup_r = vec3d_length(jup_rel);
        double min_deg = 1e9, max_deg = -1e9;
        double parent_min_deg = 1e9, parent_max_deg = -1e9;
        const double rad2deg = 180.0 / acos(-1.0);

        for (size_t j = 0; j < n; ++j) {
            for (int frame = RENDER_TRAILS_ABSOLUTE; frame <= RENDER_TRAILS_COROTATING; ++frame) {
                for (size_t i = 0; i < lagrange.body_count; ++i) {
                    Vec3d slow = renderer_trail_point_in_frame(&lagrange, &trails, i, j, RENDER_SCALE_REAL, (RenderTrailFrame)frame);
                    Vec3d fast = renderer_trail_point_cached(&cache, &lagrange, &trails, i, j, RENDER_SCALE_REAL, (RenderTrailFrame)frame);
                    assert(slow.x == fast.x && slow.y == fast.y && slow.z == fast.z);
                }
            }
            Vec3d sun_abs = renderer_trail_point_cached(&cache, &lagrange, &trails, 0, j, RENDER_SCALE_REAL, RENDER_TRAILS_ABSOLUTE);
            Vec3d sun_corot = renderer_trail_point_cached(&cache, &lagrange, &trails, 0, j, RENDER_SCALE_REAL, RENDER_TRAILS_COROTATING);
            assert(sun_abs.x == sun_corot.x && sun_abs.y == sun_corot.y && sun_abs.z == sun_corot.z);

            Vec3d pt = renderer_trail_point_cached(&cache, &lagrange, &trails, 2, j, RENDER_SCALE_REAL, RENDER_TRAILS_COROTATING);
            Vec3d rel = vec3d_sub(pt, sun_now);
            double r_ratio = vec3d_length(rel) / jup_r;
            assert(r_ratio > 0.98 && r_ratio < 1.02);
            double rel_deg = atan2(sin(atan2(-rel.z, rel.x) - jup_angle), cos(atan2(-rel.z, rel.x) - jup_angle)) * rad2deg;
            if (rel_deg < min_deg) min_deg = rel_deg;
            if (rel_deg > max_deg) max_deg = rel_deg;

            Vec3d pt_parent = renderer_trail_point_cached(&cache, &lagrange, &trails, 2, j, RENDER_SCALE_REAL, RENDER_TRAILS_PARENT);
            Vec3d rel_p = vec3d_sub(pt_parent, sun_now);
            double p_deg = atan2(-rel_p.z, rel_p.x) * rad2deg;
            if (p_deg < parent_min_deg) parent_min_deg = p_deg;
            if (p_deg > parent_max_deg) parent_max_deg = p_deg;
        }
        assert(min_deg > 50.0 && min_deg < 58.0);
        assert(max_deg > 62.0 && max_deg < 70.0);
        assert(max_deg - min_deg > 6.0);
        assert(parent_max_deg - parent_min_deg > 300.0);
        body_trails_destroy(&trails);
    }

    /* 3. Clean fallbacks: missing ref samples, degenerate XZ distance, missing parent sample. */
    {
        SolarSystem sys = {0};
        Body earth = solar_system_create_earth_at_perihelion();
        earth.parent_id = BODY_ID_NONE;
        earth.fixed = false;
        Body moon = solar_system_create_moon_at_perigee_near_earth(&earth);
        Body fixed_star = solar_system_create_sun_only().bodies[0];
        fixed_star.parent_id = BODY_ID_EARTH;
        fixed_star.fixed = true;
        assert(solar_system_append(&sys, &earth));
        assert(solar_system_append(&sys, &moon));
        assert(solar_system_append(&sys, &fixed_star));

        BodyTrails trails = body_trails_create();
        body_trails_record_system(&trails, &sys);
        sys.bodies[0].position_m.x += 1e9;
        sys.bodies[1].position_m.x += 1e9;
        sys.elapsed_seconds = 300.0;
        body_trails_record_system(&trails, &sys);

        RenderFrameCache cache;
        renderer_frame_cache_build(&cache, &sys, RENDER_SCALE_REAL);
        assert(cache.corot_ref[1] == 2); /* heaviest child, fixed star with 0 trail samples */
        assert(body_trails_point_count(&trails, 2) == 0);
        for (size_t j = 0; j < body_trails_point_count(&trails, 1); ++j) {
            Vec3d parent_rel = renderer_trail_point_in_frame(&sys, &trails, 1, j, RENDER_SCALE_REAL, RENDER_TRAILS_PARENT);
            Vec3d slow = renderer_trail_point_in_frame(&sys, &trails, 1, j, RENDER_SCALE_REAL, RENDER_TRAILS_COROTATING);
            Vec3d fast = renderer_trail_point_cached(&cache, &sys, &trails, 1, j, RENDER_SCALE_REAL, RENDER_TRAILS_COROTATING);
            assert(slow.x == parent_rel.x && slow.y == parent_rel.y && slow.z == parent_rel.z);
            assert(fast.x == parent_rel.x && fast.y == parent_rel.y && fast.z == parent_rel.z);
        }
        body_trails_destroy(&trails);
    }

    {
        SolarSystem sys = solar_system_create_sun_only();
        Body ref = solar_system_create_jupiter_at_perihelion();
        Body probe = body_create_identified("Probe", BODY_KIND_ASTEROID, (BodyId)1000001, BODY_ID_SUN,
            0.0, 0.0, (Vec3d){0.0, 0.0, SOLAR_AU_METERS}, vec3d_zero(), false);
        ref.position_m = (Vec3d){0.0, SOLAR_JUPITER_SEMI_MAJOR_AXIS_M, 0.0}; /* zero XZ projection */
        assert(solar_system_append(&sys, &ref));
        assert(solar_system_append(&sys, &probe));

        BodyTrails trails = body_trails_create();
        body_trails_record_system(&trails, &sys);
        sys.bodies[1].position_m = (Vec3d){SOLAR_JUPITER_SEMI_MAJOR_AXIS_M, 0.0, 0.0};
        sys.bodies[2].position_m = (Vec3d){SOLAR_AU_METERS, 0.0, 0.0};
        sys.elapsed_seconds = 300.0;
        body_trails_record_system(&trails, &sys);

        RenderFrameCache cache;
        renderer_frame_cache_build(&cache, &sys, RENDER_SCALE_REAL);
        Vec3d p0_parent = renderer_trail_point_in_frame(&sys, &trails, 2, 0, RENDER_SCALE_REAL, RENDER_TRAILS_PARENT);
        Vec3d p0_slow = renderer_trail_point_in_frame(&sys, &trails, 2, 0, RENDER_SCALE_REAL, RENDER_TRAILS_COROTATING);
        Vec3d p0_fast = renderer_trail_point_cached(&cache, &sys, &trails, 2, 0, RENDER_SCALE_REAL, RENDER_TRAILS_COROTATING);
        assert(isfinite(p0_slow.x) && isfinite(p0_slow.y) && isfinite(p0_slow.z));
        assert(p0_slow.x == p0_parent.x && p0_slow.y == p0_parent.y && p0_slow.z == p0_parent.z);
        assert(p0_fast.x == p0_parent.x && p0_fast.y == p0_parent.y && p0_fast.z == p0_parent.z);
        body_trails_destroy(&trails);
    }

    {
        SolarSystem sys = {0};
        Body earth = solar_system_create_earth_at_perihelion();
        earth.parent_id = BODY_ID_NONE;
        earth.fixed = false;
        Body moon = solar_system_create_moon_at_perigee_near_earth(&earth);
        assert(solar_system_append(&sys, &earth));
        assert(solar_system_append(&sys, &moon));

        BodyTrails trails = body_trails_create();
        body_trails_record_system(&trails, &sys);
        sys.bodies[0].position_m.x += 1e9;
        sys.bodies[1].position_m.x += 1e9;
        sys.elapsed_seconds = 300.0;
        body_trails_record_system(&trails, &sys);
        /* Force missing parent sample at index 1 while keeping latest_seconds == last_sample_seconds. */
        trails.trails[0].count = 1;

        RenderFrameCache cache;
        renderer_frame_cache_build(&cache, &sys, RENDER_SCALE_REAL);
        Vec3d p1_parent = renderer_trail_point_in_frame(&sys, &trails, 1, 1, RENDER_SCALE_REAL, RENDER_TRAILS_PARENT);
        Vec3d p1_slow = renderer_trail_point_in_frame(&sys, &trails, 1, 1, RENDER_SCALE_REAL, RENDER_TRAILS_COROTATING);
        Vec3d p1_fast = renderer_trail_point_cached(&cache, &sys, &trails, 1, 1, RENDER_SCALE_REAL, RENDER_TRAILS_COROTATING);
        assert(isfinite(p1_slow.x) && isfinite(p1_slow.y) && isfinite(p1_slow.z));
        assert(p1_slow.x == p1_parent.x && p1_slow.y == p1_parent.y && p1_slow.z == p1_parent.z);
        assert(p1_fast.x == p1_parent.x && p1_fast.y == p1_parent.y && p1_fast.z == p1_parent.z);
        body_trails_destroy(&trails);
    }
}

static void test_dwarf_planet_albedo_colors(void)
{
    const struct {
        BodyId id;
        const char *label;
        Color expected;
    } cases[] = {
        {BODY_ID_CERES, "Dwarf A", {142, 140, 136, 255}},
        {BODY_ID_ERIS, "Dwarf B", {232, 234, 238, 255}},
        {BODY_ID_HAUMEA, "Dwarf C", {214, 218, 224, 255}},
        {BODY_ID_MAKEMAKE, "Dwarf D", {206, 174, 152, 255}},
    };
    Body pluto = solar_system_create_pluto_at_perihelion();
    Color pluto_color = renderer_body_color(&pluto);
    Color got[4];
    for (size_t i = 0; i < 4; ++i) {
        Body dwarf = body_create_identified(cases[i].label, BODY_KIND_DWARF_PLANET, cases[i].id, BODY_ID_SUN,
            1e21, 5e5, vec3d_zero(), vec3d_zero(), false);
        got[i] = renderer_body_color(&dwarf);
        assert(got[i].r == cases[i].expected.r && got[i].g == cases[i].expected.g
            && got[i].b == cases[i].expected.b && got[i].a == cases[i].expected.a);
        assert(!(got[i].r == LIGHTGRAY.r && got[i].g == LIGHTGRAY.g && got[i].b == LIGHTGRAY.b));
        assert(!(got[i].r == pluto_color.r && got[i].g == pluto_color.g && got[i].b == pluto_color.b));
        for (size_t j = 0; j < i; ++j) {
            assert(!(got[i].r == got[j].r && got[i].g == got[j].g && got[i].b == got[j].b));
        }
    }
}

static void test_trail_rendering_keeps_long_runs_bounded(void)
{
    size_t points_after_500_days = 1 + (size_t)500 * 288;
    size_t rendered_segments = renderer_trail_draw_segment_count(points_after_500_days);

    assert(rendered_segments <= SOLAR_RENDER_MAX_TRAIL_SEGMENTS);
    assert(renderer_trail_sample_stride(points_after_500_days) > 1);
    assert(renderer_trail_draw_segment_count(SOLAR_TRAIL_MAX_POINTS) <= SOLAR_RENDER_MAX_TRAIL_SEGMENTS);
    assert(renderer_trail_draw_segment_count(2) == 1);
}

static void test_system_frame_contains_selected_family_in_both_modes(void)
{
    SolarSystem system = solar_system_create_current();
    SolarSystem original = system;
    const size_t selections[] = {0, 3, 4, 5, 6, 7, 8, 9, 10, 13, 14, 20, 22, 27, 28, 29};
    const size_t roots[] = {0, 3, 3, 5, 5, 5, 8, 9, 9, 9, 14, 14, 22, 22, 28, 28};
    for (int mode = RENDER_SCALE_ILLUSTRATIVE; mode <= RENDER_SCALE_REAL; ++mode) {
        for (size_t s = 0; s < sizeof(selections) / sizeof(selections[0]); ++s) {
            RenderSystemFrame frame = renderer_system_frame(&system, selections[s], mode);
            assert(frame.root_index == roots[s]);
            Vec3d center = renderer_body_position(&system, frame.root_index, mode);
            double expected = 0.0;
            for (size_t i = 0; i < system.body_count; ++i) {
                if (roots[s] == 0 || i == roots[s] || system.bodies[i].parent_id == system.bodies[roots[s]].id) {
                    double extent = vec3d_length(vec3d_sub(renderer_body_position(&system, i, mode), center))
                        + renderer_body_visual_radius(&system.bodies[i], mode);
                    expected = fmax(expected, extent);
                }
            }
            assert_close(frame.radius, expected, 1e-9);
        }
    }
    for (size_t i = 0; i < system.body_count; ++i) {
        assert_close(vec3d_length(vec3d_sub(system.bodies[i].position_m, original.bodies[i].position_m)), 0.0, 0.0);
    }
}

static void test_saturn_body_frame_contains_renderer_only_rings(void)
{
    SolarSystem system = solar_system_create_current();
    SolarSystem original = system;

    for (int mode = RENDER_SCALE_ILLUSTRATIVE; mode <= RENDER_SCALE_REAL; ++mode) {
        RenderSystemFrame frame = renderer_body_frame(&system, 14, mode);
        assert(frame.root_index == 14);
        assert_close(frame.radius, renderer_body_visual_radius(&system.bodies[14], mode), 1e-12);
        assert(frame.radius > renderer_body_radius(&system.bodies[14], mode));
    }
    assert_close(system.bodies[14].radius_m, SOLAR_SATURN_RADIUS_M, 0.0);
    assert_close(vec3d_length(vec3d_sub(system.bodies[14].position_m, original.bodies[14].position_m)), 0.0, 0.0);
}

static void test_individual_moon_frame_and_unknown_radius_marker(void)
{
    /* Small moons with unknown radii live in family scenes: Jupiter's puts
     * Io at index 9 and its last catalog moon, S/2021 J 8, at 123. */
    SolarSystem system;
    assert(solar_system_create_family(BODY_ID_JUPITER, &system));
    assert(strcmp(system.bodies[123].name, "S/2021 J 8") == 0);
    for (int mode = RENDER_SCALE_ILLUSTRATIVE; mode <= RENDER_SCALE_REAL; ++mode) {
        RenderSystemFrame io = renderer_body_frame(&system, 9, mode);
        RenderSystemFrame family = renderer_system_frame(&system, 9, mode);
        RenderSystemFrame unknown = renderer_body_frame(&system, 123, mode);
        assert(io.root_index == 9 && io.radius > 0 && io.radius < family.radius);
        assert(family.root_index == 5);
        assert(unknown.root_index == 123 && unknown.radius > 0);
        assert(system.bodies[123].radius_m == 0);
        assert(system.bodies[123].radius_quality == PHYSICAL_UNKNOWN);
    }
    assert_close(renderer_body_radius(&system.bodies[9], RENDER_SCALE_REAL),
        meters_to_render_units(1821490), 1e-12);
}

static void test_parent_relative_history_vectors_and_magnification(void)
{
    SolarSystem system = solar_system_create_sun_mercury_venus_earth_moon();
    BodyTrails trails = body_trails_create();
    body_trails_record_system(&trails, &system);
    Vec3d shift = {2.0 * SOLAR_AU_METERS, 0, 0};
    system.bodies[3].position_m = vec3d_add(system.bodies[3].position_m, shift);
    system.bodies[4].position_m = vec3d_add(system.bodies[4].position_m, shift);
    system.elapsed_seconds = 300;
    body_trails_record_system(&trails, &system);
    SolarSystem unchanged = system;
    for (int mode = RENDER_SCALE_ILLUSTRATIVE; mode <= RENDER_SCALE_REAL; ++mode) {
        Vec3d past = renderer_trail_point_in_frame(&system, &trails, 4, 0, (RenderScaleMode)mode, RENDER_TRAILS_PARENT);
        Vec3d current = renderer_body_position(&system, 4, (RenderScaleMode)mode);
        assert(vec3d_length(vec3d_sub(past, current)) < 1e-12);
        Vec3d tip = renderer_vector_tip(&system, 4, (RenderScaleMode)mode, false);
        /* At perigee on +X the Moon moves prograde, toward simulation -Z. */
        assert(tip.z < current.z && fabs(tip.x - current.x) < 1e-12);
        assert(renderer_radius_magnification(&system.bodies[4], (RenderScaleMode)mode) >= 1);
    }
    assert(renderer_radius_magnification(&system.bodies[4], RENDER_SCALE_REAL) == 1);
    assert(vec3d_length(vec3d_sub(system.bodies[4].position_m, unchanged.bodies[4].position_m)) == 0);
    body_trails_destroy(&trails);
}

static void test_encounter_probe_is_visible_and_frames_its_parent(void)
{
    SolarSystem system;
    assert(lesson_create(LESSON_ENCOUNTER, 1, &system));
    Vec3d physical = system.bodies[2].position_m;
    Vec3d planet = renderer_body_position(&system, 1, RENDER_SCALE_ILLUSTRATIVE);
    Vec3d probe = renderer_body_position(&system, 2, RENDER_SCALE_ILLUSTRATIVE);
    assert(vec3d_length(vec3d_sub(probe, planet)) > renderer_body_radius(&system.bodies[1], RENDER_SCALE_ILLUSTRATIVE)
        + renderer_body_radius(&system.bodies[2], RENDER_SCALE_ILLUSTRATIVE));
    assert(renderer_system_frame(&system, 2, RENDER_SCALE_ILLUSTRATIVE).root_index == 1);
    assert(vec3d_length(vec3d_sub(physical, system.bodies[2].position_m)) == 0);
}

static void test_moving_sun_history_preserves_parent_relative_frames(void)
{
    SolarSystem system;
    assert(lesson_create(LESSON_BARYCENTRIC_CORE, 1, &system));
    BodyTrails trails = body_trails_create();
    body_trails_record_system(&trails, &system);
    for (size_t i = 0; i < system.body_count; ++i) system.bodies[i].position_m.x += 2 * SOLAR_AU_METERS;
    system.elapsed_seconds = 300;
    body_trails_record_system(&trails, &system);
    assert(body_trails_point_count(&trails, 0) == 2);
    Vec3d historic = renderer_trail_point_in_frame(&system, &trails, 3, 0, RENDER_SCALE_REAL, RENDER_TRAILS_PARENT);
    Vec3d current = renderer_body_position(&system, 3, RENDER_SCALE_REAL);
    assert(vec3d_length(vec3d_sub(historic, current)) < 1e-12);
    body_trails_destroy(&trails);
}

static void test_cached_trail_points_match_uncached_exactly(void)
{
    /* The renderer resolves parents and body positions once per frame
     * (RenderFrameCache) instead of once per trail sample. The cache is a pure
     * speed-up: every point must be bit-identical to the uncached path. */
    SolarSystem system = solar_system_create_current();
    BodyTrails trails = body_trails_create();
    for (int step = 0; step < 6; ++step) {
        body_trails_record_system(&trails, &system);
        for (int k = 0; k < 20; ++k) physics_step(system.bodies, system.body_count, 15.0);
        system.elapsed_seconds += 300.0;
    }
    for (int mode = 0; mode < 2; ++mode) {
        RenderFrameCache cache;
        renderer_frame_cache_build(&cache, &system, (RenderScaleMode)mode);
        for (int frame = RENDER_TRAILS_ABSOLUTE; frame <= RENDER_TRAILS_COROTATING; ++frame) {
            for (size_t i = 0; i < system.body_count; ++i) {
                for (size_t j = 0; j < body_trails_point_count(&trails, i); ++j) {
                    Vec3d slow = renderer_trail_point_in_frame(&system, &trails, i, j, (RenderScaleMode)mode, (RenderTrailFrame)frame);
                    Vec3d fast = renderer_trail_point_cached(&cache, &system, &trails, i, j, (RenderScaleMode)mode, (RenderTrailFrame)frame);
                    assert(slow.x == fast.x && slow.y == fast.y && slow.z == fast.z);
                }
            }
        }
    }
    body_trails_destroy(&trails);
}

static void assert_cached_corotating_matches_uncached(const SolarSystem *system, const BodyTrails *trails, RenderScaleMode mode)
{
    RenderFrameCache cache;
    renderer_frame_cache_build(&cache, system, mode);
    for (size_t i = 0; i < system->body_count; ++i) {
        size_t n = body_trails_point_count(trails, i);
        for (size_t j = 0; j < n; ++j) {
            Vec3d slow = renderer_trail_point_in_frame(system, trails, i, j, mode, RENDER_TRAILS_COROTATING);
            Vec3d fast = renderer_trail_point_cached(&cache, system, trails, i, j, mode, RENDER_TRAILS_COROTATING);
            assert(slow.x == fast.x && slow.y == fast.y && slow.z == fast.z);
        }
    }
}

static void test_corotating_cache_matches_300_body_saturn_and_tie_breaks(void)
{
    /* 1. 300-body saturn-system: cached RENDER_TRAILS_COROTATING matches uncached
     * bit-for-bit across all 300 bodies in both scale modes. */
    {
        static SolarSystem saturn;
        assert(solar_system_create_family(BODY_ID_SATURN, &saturn));
        assert(saturn.body_count == 300);
        assert(saturn.body_count == SOLAR_SYSTEM_BODY_CAPACITY);
        assert(saturn.bodies[5].id == BODY_ID_JUPITER);
        assert(saturn.bodies[6].id == BODY_ID_SATURN);
        int titan = -1;
        for (size_t i = 0; i < saturn.body_count; ++i) {
            if (saturn.bodies[i].id == BODY_ID_TITAN) {
                titan = (int)i;
                break;
            }
        }
        assert(titan >= 9);

        BodyTrails trails = body_trails_create();
        for (int step = 0; step < 3; ++step) {
            body_trails_record_system(&trails, &saturn);
            for (int k = 0; k < 20; ++k) physics_step(saturn.bodies, saturn.body_count, 15.0);
            saturn.elapsed_seconds += 300.0;
        }
        for (int mode = RENDER_SCALE_ILLUSTRATIVE; mode <= RENDER_SCALE_REAL; ++mode) {
            RenderFrameCache cache;
            renderer_frame_cache_build(&cache, &saturn, (RenderScaleMode)mode);
            assert(cache.corot_ref[0] == -1);
            assert(cache.corot_ref[6] == 5);
            for (size_t i = 9; i < saturn.body_count; ++i) {
                assert(cache.parent[i] == 6);
                assert(cache.corot_ref[i] == titan);
            }
            assert_cached_corotating_matches_uncached(&saturn, &trails, (RenderScaleMode)mode);
        }
        body_trails_destroy(&trails);
    }

    /* 2. Equal-mass tie-breaking among children: lowest index wins. */
    {
        SolarSystem sys = solar_system_create_sun_only();
        sys.bodies[0].fixed = false;
        Body a = body_create_identified("A", BODY_KIND_PLANET, (BodyId)1001, BODY_ID_SUN,
            1e24, 1e6, (Vec3d){1e11, 0.0, 0.0}, vec3d_zero(), false);
        Body b = body_create_identified("B", BODY_KIND_PLANET, (BodyId)1002, BODY_ID_SUN,
            5e24, 1e6, (Vec3d){2e11, 0.0, 0.0}, vec3d_zero(), false);
        Body c = body_create_identified("C", BODY_KIND_PLANET, (BodyId)1003, BODY_ID_SUN,
            5e24, 1e6, (Vec3d){0.0, 0.0, 2e11}, vec3d_zero(), false);
        Body d = body_create_identified("D", BODY_KIND_PLANET, (BodyId)1004, BODY_ID_SUN,
            2e24, 1e6, (Vec3d){-2e11, 0.0, 0.0}, vec3d_zero(), false);
        assert(solar_system_append(&sys, &a));
        assert(solar_system_append(&sys, &b));
        assert(solar_system_append(&sys, &c));
        assert(solar_system_append(&sys, &d));

        BodyTrails trails = body_trails_create();
        body_trails_record_system(&trails, &sys);
        sys.bodies[1].position_m = (Vec3d){0.0, 0.0, 1e11};
        sys.bodies[2].position_m = (Vec3d){0.0, 0.0, 2e11};
        sys.bodies[3].position_m = (Vec3d){-2e11, 0.0, 0.0};
        sys.bodies[4].position_m = (Vec3d){0.0, 0.0, -2e11};
        sys.elapsed_seconds = 300.0;
        body_trails_record_system(&trails, &sys);

        RenderFrameCache cache;
        renderer_frame_cache_build(&cache, &sys, RENDER_SCALE_REAL);
        assert(cache.corot_ref[0] == -1);
        for (size_t i = 1; i <= 4; ++i) assert(cache.corot_ref[i] == 2);
        assert_cached_corotating_matches_uncached(&sys, &trails, RENDER_SCALE_REAL);
        body_trails_destroy(&trails);
    }

    /* 3. Childless-parent fallback: second_heaviest_body when p == heaviest_body,
     * otherwise heaviest_body, with lowest-index tie-breaking and single-body -1. */
    {
        SolarSystem single = {0};
        Body self = body_create_identified("Self", BODY_KIND_PLANET, (BodyId)1001, (BodyId)1001,
            100.0, 1e6, (Vec3d){1e11, 0.0, 0.0}, vec3d_zero(), false);
        assert(solar_system_append(&single, &self));
        RenderFrameCache single_cache;
        renderer_frame_cache_build(&single_cache, &single, RENDER_SCALE_REAL);
        assert(single_cache.parent[0] == 0);
        assert(single_cache.corot_ref[0] == -1);
    }

    /* 3a. p == heaviest_body falls back to second_heaviest_body (tie picks lowest index 2). */
    {
        SolarSystem sys = {0};
        Body p0 = body_create_identified("P0", BODY_KIND_PLANET, (BodyId)1001, (BodyId)1001,
            100.0, 1e6, (Vec3d){1e11, 0.0, 0.0}, vec3d_zero(), false);
        Body b1 = body_create_identified("B1", BODY_KIND_PLANET, (BodyId)1002, BODY_ID_NONE,
            10.0, 1e6, (Vec3d){2e11, 0.0, 0.0}, vec3d_zero(), false);
        Body b2 = body_create_identified("B2", BODY_KIND_PLANET, (BodyId)1003, BODY_ID_NONE,
            50.0, 1e6, (Vec3d){0.0, 0.0, 2e11}, vec3d_zero(), false);
        Body b3 = body_create_identified("B3", BODY_KIND_PLANET, (BodyId)1004, BODY_ID_NONE,
            50.0, 1e6, (Vec3d){-2e11, 0.0, 0.0}, vec3d_zero(), false);
        assert(solar_system_append(&sys, &p0));
        assert(solar_system_append(&sys, &b1));
        assert(solar_system_append(&sys, &b2));
        assert(solar_system_append(&sys, &b3));

        BodyTrails trails = body_trails_create();
        body_trails_record_system(&trails, &sys);
        sys.bodies[0].position_m = (Vec3d){0.0, 0.0, 1e11};
        sys.bodies[2].position_m = (Vec3d){2e11, 0.0, 0.0};
        sys.bodies[3].position_m = (Vec3d){0.0, 0.0, -2e11};
        sys.elapsed_seconds = 300.0;
        body_trails_record_system(&trails, &sys);

        RenderFrameCache cache;
        renderer_frame_cache_build(&cache, &sys, RENDER_SCALE_REAL);
        assert(cache.parent[0] == 0);
        assert(cache.corot_ref[0] == 2);
        assert_cached_corotating_matches_uncached(&sys, &trails, RENDER_SCALE_REAL);
        body_trails_destroy(&trails);
    }

    /* 3b. p != heaviest_body falls back to heaviest_body (tie picks lowest index 0). */
    {
        SolarSystem sys = {0};
        Body b0 = body_create_identified("B0", BODY_KIND_PLANET, (BodyId)1001, BODY_ID_NONE,
            100.0, 1e6, (Vec3d){1e11, 0.0, 0.0}, vec3d_zero(), false);
        Body b1 = body_create_identified("B1", BODY_KIND_PLANET, (BodyId)1002, BODY_ID_NONE,
            100.0, 1e6, (Vec3d){0.0, 0.0, 1e11}, vec3d_zero(), false);
        Body p2 = body_create_identified("P2", BODY_KIND_PLANET, (BodyId)1003, (BodyId)1003,
            50.0, 1e6, (Vec3d){2e11, 0.0, 0.0}, vec3d_zero(), false);
        assert(solar_system_append(&sys, &b0));
        assert(solar_system_append(&sys, &b1));
        assert(solar_system_append(&sys, &p2));

        BodyTrails trails = body_trails_create();
        body_trails_record_system(&trails, &sys);
        sys.bodies[0].position_m = (Vec3d){0.0, 0.0, -1e11};
        sys.bodies[2].position_m = (Vec3d){0.0, 0.0, 2e11};
        sys.elapsed_seconds = 300.0;
        body_trails_record_system(&trails, &sys);

        RenderFrameCache cache;
        renderer_frame_cache_build(&cache, &sys, RENDER_SCALE_REAL);
        assert(cache.parent[2] == 2);
        assert(cache.corot_ref[2] == 0);
        assert_cached_corotating_matches_uncached(&sys, &trails, RENDER_SCALE_REAL);
        body_trails_destroy(&trails);
    }

    /* 3c. Equal-mass heaviest pair: p == heaviest_body -> second, p != heaviest_body -> first;
     * plus heaviest at highest index with tied lighter bodies. */
    {
        SolarSystem sys = {0};
        Body b0 = body_create_identified("B0", BODY_KIND_PLANET, (BodyId)1001, (BodyId)1001,
            100.0, 1e6, (Vec3d){1e11, 0.0, 0.0}, vec3d_zero(), false);
        Body b1 = body_create_identified("B1", BODY_KIND_PLANET, (BodyId)1002, (BodyId)1002,
            100.0, 1e6, (Vec3d){0.0, 0.0, 1e11}, vec3d_zero(), false);
        Body b2 = body_create_identified("B2", BODY_KIND_PLANET, (BodyId)1003, BODY_ID_NONE,
            50.0, 1e6, (Vec3d){2e11, 0.0, 0.0}, vec3d_zero(), false);
        assert(solar_system_append(&sys, &b0));
        assert(solar_system_append(&sys, &b1));
        assert(solar_system_append(&sys, &b2));
        RenderFrameCache cache;
        renderer_frame_cache_build(&cache, &sys, RENDER_SCALE_REAL);
        assert(cache.corot_ref[0] == 1);
        assert(cache.corot_ref[1] == 0);
    }

    {
        SolarSystem sys = {0};
        Body b0 = body_create_identified("B0", BODY_KIND_PLANET, (BodyId)1001, BODY_ID_NONE,
            50.0, 1e6, (Vec3d){1e11, 0.0, 0.0}, vec3d_zero(), false);
        Body b1 = body_create_identified("B1", BODY_KIND_PLANET, (BodyId)1002, BODY_ID_NONE,
            50.0, 1e6, (Vec3d){0.0, 0.0, 1e11}, vec3d_zero(), false);
        Body p2 = body_create_identified("P2", BODY_KIND_PLANET, (BodyId)1003, (BodyId)1003,
            100.0, 1e6, (Vec3d){2e11, 0.0, 0.0}, vec3d_zero(), false);
        assert(solar_system_append(&sys, &b0));
        assert(solar_system_append(&sys, &b1));
        assert(solar_system_append(&sys, &p2));
        RenderFrameCache cache;
        renderer_frame_cache_build(&cache, &sys, RENDER_SCALE_REAL);
        assert(cache.corot_ref[2] == 0);
    }
}

/* Moon maps (SPEC A109) are oriented by the IAU rotation models. For a
 * synchronously rotating moon the IAU prime meridian is (close to) the
 * sub-planet point, so in the real 2026-06-09 sky every mapped moon's
 * longitude 0 must face its parent, and Pluto's must face Charon. This checks
 * both the table values and the ICRF-to-simulation conversion. */
static void test_tidally_locked_maps_face_their_parent(void)
{
    SolarSystem system = solar_system_create_current();
    double days = SOLAR_SCENE_EPOCH_JD - RENDER_J2000_JD;
    const int ids[] = {4, 501, 502, 503, 504, 602, 603, 604, 605, 608, 801, 901, 999, 6};
    for (size_t k = 0; k < sizeof(ids) / sizeof(ids[0]); ++k) {
        int index = -1, facing = -1;
        for (size_t i = 0; i < system.body_count; ++i) if ((int)system.bodies[i].id == ids[k]) index = (int)i;
        assert(index >= 0);
        if (ids[k] == 999) {
            for (size_t i = 0; i < system.body_count; ++i) if (system.bodies[i].id == BODY_ID_CHARON) facing = (int)i;
        } else {
            facing = solar_system_parent_index(&system, (size_t)index);
        }
        assert(facing >= 0);
        RenderOrientation orientation = render_body_orientation(system.bodies[index].id, days);
        assert(orientation.known);
        Vec3d toward = vec3d_sub(system.bodies[facing].position_m, system.bodies[index].position_m);
        /* Compare within the equator plane: the sub-planet point's longitude. */
        Vec3d flat = vec3d_sub(toward, vec3d_scale(orientation.pole, vec3d_dot(toward, orientation.pole)));
        double c = vec3d_dot(flat, orientation.prime_meridian) / vec3d_length(flat);
        double degrees = acos(c > 1 ? 1 : c < -1 ? -1 : c) * 180.0 / 3.14159265358979323846;
        /* The Moon librates by several degrees (its periodic terms are omitted);
         * the other moons land within 3 degrees on 2026-06-09. */
        if (degrees > 9.0) {
            fprintf(stderr, "body %d: prime meridian %.1f deg from its parent\n", ids[k], degrees);
            assert(degrees <= 9.0);
        }
    }
}

/* Illustrative scale enlarges Saturn and its rings; a moon that orbits outside
 * the real rings must still be drawn outside the drawn rings (SPEC A115), or
 * the ring plane slices through it on screen. */
static void check_moons_outside_drawn_rings(BodyId planet, double ring_outer_m, int at_least)
{
    SolarSystem system = solar_system_create_current();
    int saturn = -1;
    for (size_t i = 0; i < system.body_count; ++i) if (system.bodies[i].id == planet) saturn = (int)i;
    assert(saturn >= 0);
    Vec3d center = renderer_body_position(&system, (size_t)saturn, RENDER_SCALE_ILLUSTRATIVE);
    double rings = renderer_body_visual_radius(&system.bodies[saturn], RENDER_SCALE_ILLUSTRATIVE);
    int checked = 0;
    for (size_t i = 0; i < system.body_count; ++i) {
        if (solar_system_parent_index(&system, i) != saturn) continue;
        double true_distance = vec3d_length(vec3d_sub(system.bodies[i].position_m, system.bodies[saturn].position_m));
        if (true_distance <= ring_outer_m * RENDER_RING_CLEARANCE_MARGIN) continue;
        double drawn = vec3d_length(vec3d_sub(renderer_body_position(&system, i, RENDER_SCALE_ILLUSTRATIVE), center));
        /* The drawn ring annulus reaches ring_outer_m scaled like the planet. */
        double annulus = renderer_body_radius(&system.bodies[saturn], RENDER_SCALE_ILLUSTRATIVE) * ring_outer_m
            / system.bodies[saturn].radius_m;
        assert(drawn > fmax(rings, annulus) + renderer_body_radius(&system.bodies[i], RENDER_SCALE_ILLUSTRATIVE));
        ++checked;
    }
    assert(checked >= at_least);
}

static void test_illustrative_saturn_moons_stay_outside_the_drawn_rings(void)
{
    check_moons_outside_drawn_rings(BODY_ID_SATURN, SOLAR_SATURN_RING_OUTER_RADIUS_M, 7); /* Mimas through Iapetus */
    check_moons_outside_drawn_rings(BODY_ID_URANUS, render_ring_system(BODY_ID_URANUS)->extent_m, 5); /* Miranda-Oberon (A122) */
    check_moons_outside_drawn_rings(BODY_ID_NEPTUNE, render_ring_system(BODY_ID_NEPTUNE)->extent_m, 1); /* Triton (A126) */
    /* Moons beyond every drawn ring (Jupiter's gossamer rings reach 3.1 radii)
     * clear all of them, not only the main ring (review fix). */
    check_moons_outside_drawn_rings(BODY_ID_JUPITER, render_ring_system(BODY_ID_JUPITER)->outer_m, 4); /* Galileans (A126) */
    {
        /* Thebe, on its own gossamer ring's edge, keeps one clearance over a
         * whole orbit: its drawn distance never jumps (review fix). */
        static SolarSystem family;
        assert(solar_system_create_family(BODY_ID_JUPITER, &family));
        int jupiter = -1, thebe = -1;
        for (size_t i = 0; i < family.body_count; ++i) {
            if (family.bodies[i].id == BODY_ID_JUPITER) jupiter = (int)i;
            if (strcmp(family.bodies[i].name, "Thebe") == 0) thebe = (int)i;
        }
        assert(jupiter >= 0 && thebe >= 0);
        /* Its orbit (a = 221,889 km, e = 0.0175) and its place in the scene
         * both stay under the margin, so it never takes the outer clearance. */
        double margin = render_ring_system(BODY_ID_JUPITER)->outer_m * RENDER_RING_CLEARANCE_MARGIN;
        assert(221889e3 * (1 + 0.0175) < margin);
        assert(vec3d_length(vec3d_sub(family.bodies[thebe].position_m, family.bodies[jupiter].position_m)) < margin);
    }
}

/* Illustrative scale enlarges each planet past its inner moons' orbits.
 * Moons pushed clear of it must keep their true order outward and most of
 * their true spacing: Io, Europa, Ganymede and Callisto may not collapse
 * onto one shared shell (A135). */
static void check_moon_order_survives(const SolarSystem *system, BodyId planet_id, int at_least)
{
    int planet = -1;
    for (size_t i = 0; i < system->body_count; ++i) if (system->bodies[i].id == planet_id) planet = (int)i;
    assert(planet >= 0);
    Vec3d center = renderer_body_position(system, (size_t)planet, RENDER_SCALE_ILLUSTRATIVE);
    int checked = 0;
    for (size_t i = 0; i < system->body_count; ++i) {
        if (solar_system_parent_index(system, i) != planet) continue;
        double true_i = meters_to_render_units(vec3d_length(vec3d_sub(system->bodies[i].position_m, system->bodies[planet].position_m)));
        double drawn_i = vec3d_length(vec3d_sub(renderer_body_position(system, i, RENDER_SCALE_ILLUSTRATIVE), center));
        for (size_t j = 0; j < system->body_count; ++j) {
            if (j == i || solar_system_parent_index(system, j) != planet) continue;
            double true_j = meters_to_render_units(vec3d_length(vec3d_sub(system->bodies[j].position_m, system->bodies[planet].position_m)));
            if (true_j <= true_i * 1.2) continue;
            double drawn_j = vec3d_length(vec3d_sub(renderer_body_position(system, j, RENDER_SCALE_ILLUSTRATIVE), center));
            if (!(drawn_j - drawn_i > 0.5 * (true_j - true_i))) {
                fprintf(stderr, "%s (%.3g) and %s (%.3g) drawn %.3g and %.3g\n", system->bodies[i].name, true_i,
                    system->bodies[j].name, true_j, drawn_i, drawn_j);
                assert(drawn_j - drawn_i > 0.5 * (true_j - true_i));
            }
            ++checked;
        }
    }
    assert(checked >= at_least);
}

/* Mars's moons orbit within seven Mars radii, a pair the enlarged planet
 * dwarfs: illustrative scale spreads them (A155) so Deimos reads clearly
 * outside Phobos, by at least a fifth of Mars's drawn radius. */
static void test_illustrative_martian_moons_read_as_two_orbits(void)
{
    SolarSystem system = solar_system_create_current();
    int mars = -1, phobos = -1, deimos = -1;
    for (size_t i = 0; i < system.body_count; ++i) {
        if (system.bodies[i].id == BODY_ID_MARS) mars = (int)i;
        if (system.bodies[i].id == BODY_ID_PHOBOS) phobos = (int)i;
        if (system.bodies[i].id == BODY_ID_DEIMOS) deimos = (int)i;
    }
    assert(mars >= 0 && phobos >= 0 && deimos >= 0);
    Vec3d center = renderer_body_position(&system, (size_t)mars, RENDER_SCALE_ILLUSTRATIVE);
    double p = vec3d_length(vec3d_sub(renderer_body_position(&system, (size_t)phobos, RENDER_SCALE_ILLUSTRATIVE), center));
    double d = vec3d_length(vec3d_sub(renderer_body_position(&system, (size_t)deimos, RENDER_SCALE_ILLUSTRATIVE), center));
    assert(d - p > 0.2 * renderer_body_radius(&system.bodies[mars], RENDER_SCALE_ILLUSTRATIVE));
    /* Real scale is untouched (double-precision conversion; the scalar
     * meters_to_render_units returns a float). */
    Vec3d real = vec3d_sub(renderer_body_position(&system, (size_t)phobos, RENDER_SCALE_REAL),
        renderer_body_position(&system, (size_t)mars, RENDER_SCALE_REAL));
    double true_distance = vec3d_length(meters_vec_to_render_vec3d(vec3d_sub(system.bodies[phobos].position_m, system.bodies[mars].position_m)));
    assert(fabs(vec3d_length(real) - true_distance) < 1e-9 * true_distance);
}

static void test_illustrative_moons_keep_their_order_outward(void)
{
    SolarSystem system = solar_system_create_current();
    check_moon_order_survives(&system, BODY_ID_JUPITER, 6); /* the four Galileans */
    check_moon_order_survives(&system, BODY_ID_SATURN, 10);
    check_moon_order_survives(&system, BODY_ID_URANUS, 6);
    check_moon_order_survives(&system, BODY_ID_MARS, 1);
}

/* Pluto-Charon shadow events happen only near Pluto's equinoxes (1985-90,
 * the 2110s); in the 2026-06-09 sky Charon cannot shadow Pluto, whatever
 * illustrative scale draws (SPEC A111). */
static void test_charon_casts_no_shadow_on_pluto_in_2026(void)
{
    SolarSystem system = solar_system_create_current();
    int pluto = -1, charon = -1;
    for (size_t i = 0; i < system.body_count; ++i) {
        if (system.bodies[i].id == BODY_ID_PLUTO) pluto = (int)i;
        if (system.bodies[i].id == BODY_ID_CHARON) charon = (int)i;
    }
    assert(pluto >= 0 && charon >= 0);
    RenderEclipseCaster c;
    const Body *p = &system.bodies[pluto], *ch = &system.bodies[charon], *sun = &system.bodies[0];
    assert(!render_eclipse_caster(p->position_m, p->radius_m, ch->position_m, ch->radius_m, sun->position_m, sun->radius_m, 1.0, &c));
    assert(!render_eclipse_caster(ch->position_m, ch->radius_m, p->position_m, p->radius_m, sun->position_m, sun->radius_m, 1.0, &c));
}

/* Keyboard hopping (SPEC A120): left/right step through siblings (planets
 * around the Sun, moons of one planet with known sizes), up to the parent,
 * down to the first moon. */
static void test_navigation_neighbors_hop_through_the_family_tree(void)
{
    SolarSystem system = solar_system_create_current();
    int sun = 0, earth = -1, moon = -1, mars = -1, venus = -1, phobos = -1, deimos = -1;
    for (size_t i = 0; i < system.body_count; ++i) {
        BodyId id = system.bodies[i].id;
        if (id == BODY_ID_EARTH) earth = (int)i;
        if (id == BODY_ID_MOON) moon = (int)i;
        if (id == BODY_ID_MARS) mars = (int)i;
        if (id == BODY_ID_VENUS) venus = (int)i;
        if (id == BODY_ID_PHOBOS) phobos = (int)i;
        if (id == BODY_ID_DEIMOS) deimos = (int)i;
    }
    assert(renderer_navigation_neighbor(&system, (size_t)earth, RENDER_NAV_NEXT) == mars);
    assert(renderer_navigation_neighbor(&system, (size_t)earth, RENDER_NAV_PREVIOUS) == venus);
    assert(renderer_navigation_neighbor(&system, (size_t)earth, RENDER_NAV_UP) == sun);
    assert(renderer_navigation_neighbor(&system, (size_t)earth, RENDER_NAV_DOWN) == moon);
    assert(renderer_navigation_neighbor(&system, (size_t)phobos, RENDER_NAV_NEXT) == deimos);
    assert(renderer_navigation_neighbor(&system, (size_t)deimos, RENDER_NAV_NEXT) == phobos); /* wraps */
    assert(renderer_navigation_neighbor(&system, (size_t)moon, RENDER_NAV_DOWN) == -1);
    assert(renderer_navigation_neighbor(&system, (size_t)sun, RENDER_NAV_UP) == -1);
    int first = renderer_navigation_neighbor(&system, (size_t)sun, RENDER_NAV_DOWN);
    assert(first >= 0 && system.bodies[first].id == BODY_ID_MERCURY);
    /* The Sun has no siblings: right goes to its first child, left wraps to
     * its last (review fix). */
    assert(renderer_navigation_neighbor(&system, (size_t)sun, RENDER_NAV_NEXT) == first);
    int last = renderer_navigation_neighbor(&system, (size_t)sun, RENDER_NAV_PREVIOUS);
    assert(last >= 0 && last != first && solar_system_parent_index(&system, (size_t)last) == sun);
    for (size_t i = (size_t)last + 1; i < system.body_count; ++i)
        assert(solar_system_parent_index(&system, i) != sun || system.bodies[i].radius_quality == PHYSICAL_UNKNOWN);
}

/* Scale morph (SPEC A125): while switching scale the renderer blends from
 * the old mode's sizes and places to the new one's; outside a morph each
 * mode draws exactly as before. */
static void test_scale_morph_blends_sizes_and_places(void)
{
    SolarSystem system = solar_system_create_current();
    size_t earth = 3, moon = 4;
    float r_ill = renderer_body_radius(&system.bodies[earth], RENDER_SCALE_ILLUSTRATIVE);
    float r_real = renderer_body_radius(&system.bodies[earth], RENDER_SCALE_REAL);
    Vec3d m_ill = renderer_body_position(&system, moon, RENDER_SCALE_ILLUSTRATIVE);
    Vec3d m_real = renderer_body_position(&system, moon, RENDER_SCALE_REAL);
    renderer_set_scale_morph(RENDER_SCALE_ILLUSTRATIVE, 0.0f);
    assert(renderer_body_radius(&system.bodies[earth], RENDER_SCALE_REAL) == r_ill);
    assert(vec3d_length(vec3d_sub(renderer_body_position(&system, moon, RENDER_SCALE_REAL), m_ill)) < 1e-12);
    renderer_set_scale_morph(RENDER_SCALE_ILLUSTRATIVE, 0.5f);
    float r_mid = renderer_body_radius(&system.bodies[earth], RENDER_SCALE_REAL);
    assert(r_mid < r_ill && r_mid > r_real);
    /* Log-space size blend: halfway is the geometric mean. */
    assert(fabs(r_mid - sqrtf(r_ill * r_real)) / r_mid < 1e-4);
    /* The mode being left is unaffected (only the target mode blends). */
    assert(renderer_body_radius(&system.bodies[earth], RENDER_SCALE_ILLUSTRATIVE) == r_ill);
    renderer_set_scale_morph(RENDER_SCALE_ILLUSTRATIVE, 1.0f);
    assert(renderer_body_radius(&system.bodies[earth], RENDER_SCALE_REAL) == r_real);
    assert(vec3d_length(vec3d_sub(renderer_body_position(&system, moon, RENDER_SCALE_REAL), m_real)) < 1e-12);

    /* Reverse morph (REAL -> ILLUSTRATIVE) blends radii and trail points back. */
    BodyTrails trails = body_trails_create();
    body_trails_record_system(&trails, &system);
    renderer_set_scale_morph(RENDER_SCALE_REAL, 0.5f);
    float r_rev = renderer_body_radius(&system.bodies[earth], RENDER_SCALE_ILLUSTRATIVE);
    assert(fabsf(r_rev - r_mid) / r_mid < 1e-4f);
    Vec3d t_mid = renderer_trail_point_position(&system, &trails, moon, 0, RENDER_SCALE_ILLUSTRATIVE);
    Vec3d expected_mid = vec3d_scale(vec3d_add(m_real, m_ill), 0.5);
    assert(vec3d_length(vec3d_sub(t_mid, expected_mid)) < 1e-9);
    renderer_set_scale_morph(RENDER_SCALE_REAL, 1.0f);
    body_trails_destroy(&trails);
}

static void test_observer_blockers_targets_labels_vectors_and_trail_window(void)
{
    SolarSystem system = solar_system_create_current();

    /* Scale mode labels and unknown-radius magnification. */
    assert(strcmp(renderer_scale_mode_label(RENDER_SCALE_REAL), "Real scale") == 0);
    assert(strcmp(renderer_scale_mode_label(RENDER_SCALE_ILLUSTRATIVE), "Illustrative") == 0);
    Body unknown = body_create_identified("Unknown", BODY_KIND_MOON, (BodyId)999999, BODY_ID_SATURN,
        0.0, 0.0, vec3d_zero(), vec3d_zero(), false);
    unknown.radius_quality = PHYSICAL_UNKNOWN;
    assert(renderer_radius_magnification(&unknown, RENDER_SCALE_ILLUSTRATIVE) == 0.0);
    assert(renderer_radius_magnification(&unknown, RENDER_SCALE_REAL) == 0.0);

    /* Observer-body skip and bounds safety in renderer_draw_vectors (safe without GL context). */
    renderer_set_observer(3); /* Earth */
    renderer_draw_vectors(&system, 3, RENDER_SCALE_REAL, vec3d_zero());
    renderer_draw_vectors(&system, system.body_count, RENDER_SCALE_REAL, vec3d_zero());
    renderer_draw_vectors(NULL, 0, RENDER_SCALE_REAL, vec3d_zero());
    renderer_set_observer(-1);

    /* Acceleration vector tip points from Earth toward the Sun. */
    physics_compute_accelerations(system.bodies, system.body_count);
    Vec3d earth_pos = renderer_body_position(&system, 3, RENDER_SCALE_ILLUSTRATIVE);
    Vec3d sun_pos = renderer_body_position(&system, 0, RENDER_SCALE_ILLUSTRATIVE);
    Vec3d acc_tip = renderer_vector_tip(&system, 3, RENDER_SCALE_ILLUSTRATIVE, true);
    Vec3d acc_dir = vec3d_sub(acc_tip, earth_pos);
    Vec3d to_sun = vec3d_sub(sun_pos, earth_pos);
    assert(vec3d_dot(acc_dir, to_sun) / (vec3d_length(acc_dir) * vec3d_length(to_sun)) > 0.99);

    /* Blockers, caption bottom, pixel scale, and empty click target picking. */
    renderer_set_pixel_scale(2.0f);
    renderer_set_pixel_scale(0.0f); /* clamps back to 1.0 */
    const float rects[8] = {300.0f, 700.0f, 500.0f, 80.0f, 900.0f, 100.0f, 300.0f, 200.0f};
    renderer_set_blockers(rects, 2);
    assert(fabsf(renderer_caption_bottom(16.0f, 250.0f, 760.0f) - 760.0f) < 1e-4f);
    assert(fabsf(renderer_caption_bottom(16.0f, 400.0f, 760.0f) - 700.0f) < 1e-4f);
    renderer_set_caption_box(16.0f, 650.0f, 200.0f, 30.0f);
    renderer_set_blockers(NULL, 0);
    renderer_set_caption_box(0.0f, 0.0f, 0.0f, 0.0f);
    assert(renderer_pick_target((Vector2){100.0f, 100.0f}) == -1);

    /* Navigation neighbor skips unknown-radius moons in family scenes. */
    static SolarSystem jup_family;
    assert(solar_system_create_family(BODY_ID_JUPITER, &jup_family));
    int jup = -1;
    for (size_t i = 0; i < jup_family.body_count; ++i)
        if (jup_family.bodies[i].id == BODY_ID_JUPITER) { jup = (int)i; break; }
    assert(jup >= 0);
    int child = renderer_navigation_neighbor(&jup_family, (size_t)jup, RENDER_NAV_DOWN);
    assert(child >= 0 && jup_family.bodies[child].radius_quality != PHYSICAL_UNKNOWN);
    int cur = child;
    for (int step = 0; step < 30; ++step) {
        cur = renderer_navigation_neighbor(&jup_family, (size_t)cur, RENDER_NAV_NEXT);
        assert(cur >= 0 && jup_family.bodies[cur].radius_quality != PHYSICAL_UNKNOWN);
    }

    /* trail_path_pixels window (A97): measuring only [first .. point_count)
     * over 1.5 orbits is drastically shorter than measuring 20 full orbits. */
    SolarSystem orbit_sys = solar_system_create_sun_only();
    Body moon = body_create_identified("FastMoon", BODY_KIND_MOON, (BodyId)501, BODY_ID_SUN,
        1e20, 1e6, (Vec3d){1e10, 0.0, 0.0}, (Vec3d){0.0, 0.0, 1e4}, false);
    assert(solar_system_append(&orbit_sys, &moon));
    BodyTrails trails = body_trails_create();
    const double pi = acos(-1.0);
    for (int k = 0; k < 400; ++k) { /* 20 orbits at 20 samples/orbit */
        double angle = 2.0 * pi * (double)k / 20.0;
        orbit_sys.bodies[1].position_m = (Vec3d){1e10 * cos(angle), 0.0, -1e10 * sin(angle)};
        orbit_sys.elapsed_seconds = (double)k * 300.0;
        body_trails_record_system(&trails, &orbit_sys);
    }
    RenderFrameCache cache;
    renderer_frame_cache_build(&cache, &orbit_sys, RENDER_SCALE_REAL);
    Camera3D cam = {.position = {0, 20, 20}, .target = {0, 0, 0}, .up = {0, 1, 0}, .fovy = 45.0f, .projection = CAMERA_PERSPECTIVE};
    size_t total = body_trails_point_count(&trails, 1);
    size_t window = 30; /* 1.5 orbits */
    double full_px = renderer_trail_window_pixels(&cache, &orbit_sys, &trails, 1, 0, total,
        RENDER_SCALE_REAL, RENDER_TRAILS_PARENT, vec3d_zero(), cam, 720.0);
    double win_px = renderer_trail_window_pixels(&cache, &orbit_sys, &trails, 1, total - window, window,
        RENDER_SCALE_REAL, RENDER_TRAILS_PARENT, vec3d_zero(), cam, 720.0);
    assert(full_px > 0.0 && win_px > 0.0 && win_px < full_px * 0.25);
    body_trails_destroy(&trails);
}

static void test_vesta_relief_and_icy_sheen_mapping(void)
{
    assert(RENDER_TEXTURE_VESTA_RELIEF == 31);
    assert(RENDER_TEXTURE_COUNT == 32);
    assert(render_relief_for_body(BODY_ID_VESTA) == RENDER_TEXTURE_VESTA_RELIEF);
    assert(strcmp(render_texture_file(RENDER_TEXTURE_VESTA_RELIEF), "vesta_relief.jpg") == 0);
    assert(render_icy_sheen_for_body(BODY_ID_EUROPA) > 0.0f);
    assert(render_icy_sheen_for_body(BODY_ID_ENCELADUS) > 0.0f);
    assert(render_icy_sheen_for_body(BODY_ID_IO) == 0.0f);
    assert(render_icy_sheen_for_body(BODY_ID_GANYMEDE) == 0.0f);
    assert(render_icy_sheen_for_body(BODY_ID_CALLISTO) == 0.0f);
    assert(render_icy_sheen_for_body(BODY_ID_TITAN) == 0.0f);
}

static void test_faint_star_loader_validation_and_chunk_slicing(void)
{
    /* Reject malformed headers/payloads cleanly. */
    unsigned char bad[16] = {'B', 'A', 'D', '!', 1, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0};
    size_t count = 99;
    assert(!render_faint_stars_header(bad, sizeof(bad), RENDER_FAINT_STAR_CAPACITY, &count));
    unsigned char empty[8] = {'S', 'S', 'T', '2', 0, 0, 0, 0};
    assert(!render_faint_stars_header(empty, sizeof(empty), RENDER_FAINT_STAR_CAPACITY, &count));
    unsigned char truncated[12] = {'S', 'S', 'T', '2', 1, 0, 0, 0, 0, 0, 0, 0};
    assert(!render_faint_stars_header(truncated, sizeof(truncated), RENDER_FAINT_STAR_CAPACITY, &count));

    /* Only draw faint stars when fovy < 15 deg; slice matches chunk boundaries. */
    assert(render_star_limit_magnitude(15.0) < 6.0);
    assert(render_star_limit_magnitude(45.0) == 4.5);
    assert(render_star_limit_magnitude(0.5) == 8.0);
    const short mags[5] = {605, 620, 680, 740, 800};
    assert(render_faint_star_draw_count(mags, 5, render_star_limit_magnitude(15.0)) == 0);
    assert(render_faint_star_draw_count(mags, 5, 6.80) == 3);
    assert(render_faint_star_draw_count(mags, 5, render_star_limit_magnitude(0.5)) == 5);
    size_t chunks[RENDER_FAINT_STAR_MAX_CHUNKS] = {0};
    int n_chunks = render_faint_star_chunks(40000, RENDER_FAINT_STAR_CHUNK_CAPACITY, chunks, RENDER_FAINT_STAR_MAX_CHUNKS);
    assert(n_chunks == 3 && chunks[0] == 16000 && chunks[1] == 16000 && chunks[2] == 8000);
}

static void test_trail_window_pixels_handles_all_frames_and_morph_on_saturn(void)
{
    static SolarSystem saturn;
    assert(solar_system_create_family(BODY_ID_SATURN, &saturn));
    BodyTrails trails = body_trails_create();
    for (int step = 0; step < 5; ++step) {
        body_trails_record_system(&trails, &saturn);
        for (int k = 0; k < 20; ++k) physics_step(saturn.bodies, saturn.body_count, 15.0);
        saturn.elapsed_seconds += 300.0;
    }
    Camera3D cam = {.position = {0, 4, 8}, .target = {0, 0, 0}, .up = {0, 1, 0}, .fovy = 45.0f, .projection = CAMERA_PERSPECTIVE};
    for (int mode = RENDER_SCALE_ILLUSTRATIVE; mode <= RENDER_SCALE_REAL; ++mode) {
        RenderFrameCache cache;
        renderer_frame_cache_build(&cache, &saturn, (RenderScaleMode)mode);
        for (int frame = RENDER_TRAILS_ABSOLUTE; frame <= RENDER_TRAILS_COROTATING; ++frame) {
            for (size_t i = 9; i < 25; ++i) {
                size_t n = body_trails_point_count(&trails, i);
                double px = renderer_trail_window_pixels(&cache, &saturn, &trails, i, 0, n,
                    (RenderScaleMode)mode, (RenderTrailFrame)frame, vec3d_zero(), cam, 720.0);
                assert(isfinite(px) && px >= 0.0);
            }
        }
    }
    body_trails_destroy(&trails);
}

static void test_zero_radius_ring_parent_is_finite_and_nav_stays_consistent(void)
{
    SolarSystem saturn;
    assert(solar_system_create_family(BODY_ID_SATURN, &saturn));
    int saturn_idx = -1, titan_idx = -1;
    for (size_t i = 0; i < saturn.body_count; ++i) {
        if (saturn.bodies[i].id == BODY_ID_SATURN) saturn_idx = (int)i;
        if (saturn.bodies[i].id == BODY_ID_TITAN) titan_idx = (int)i;
    }
    assert(saturn_idx >= 0 && titan_idx >= 0);
    /* Navigation hops through Saturn's known-radius moons in O(N) without skipping. */
    int next = renderer_navigation_neighbor(&saturn, (size_t)titan_idx, RENDER_NAV_NEXT);
    int prev = renderer_navigation_neighbor(&saturn, (size_t)next, RENDER_NAV_PREVIOUS);
    assert(prev == titan_idx);

    /* Adversarial zero-radius ring-bearing parent must never divide by zero. */
    saturn.bodies[saturn_idx].radius_m = 0.0;
    float vr = renderer_body_visual_radius(&saturn.bodies[saturn_idx], RENDER_SCALE_ILLUSTRATIVE);
    Vec3d tp = renderer_body_position(&saturn, (size_t)titan_idx, RENDER_SCALE_ILLUSTRATIVE);
    assert(isfinite(vr) && isfinite(tp.x) && isfinite(tp.y) && isfinite(tp.z));
}

int main(void)
{
    test_zero_radius_ring_parent_is_finite_and_nav_stays_consistent();
    test_trail_window_pixels_handles_all_frames_and_morph_on_saturn();
    test_vesta_relief_and_icy_sheen_mapping();
    test_faint_star_loader_validation_and_chunk_slicing();
    test_scale_morph_blends_sizes_and_places();
    test_observer_blockers_targets_labels_vectors_and_trail_window();
    test_navigation_neighbors_hop_through_the_family_tree();
    test_charon_casts_no_shadow_on_pluto_in_2026();
    test_illustrative_saturn_moons_stay_outside_the_drawn_rings();
    test_illustrative_moons_keep_their_order_outward();
    test_illustrative_martian_moons_read_as_two_orbits();
    test_tidally_locked_maps_face_their_parent();
    test_cached_trail_points_match_uncached_exactly();
    test_corotating_cache_matches_300_body_saturn_and_tie_breaks();
    test_moving_sun_history_preserves_parent_relative_frames();
    test_encounter_probe_is_visible_and_frames_its_parent();
    test_parent_relative_history_vectors_and_magnification();
    /* A 100 m separation at 1000 AU must survive the rendering boundary. */
    Vec3d far = {1000*SOLAR_AU_METERS,0,0};
    Vec3d near = {far.x+100,0,0};
    Vector3 relative = renderer_relative_vector(meters_vec_to_render_vec3d(near), meters_vec_to_render_vec3d(far));
    assert(fabs(relative.x / meters_to_render_units(100) - 1) < .001);
    test_saturn_body_frame_contains_renderer_only_rings();
    test_individual_moon_frame_and_unknown_radius_marker();
    test_system_frame_contains_selected_family_in_both_modes();
    test_real_scale_radius_uses_physical_meter_scale();
    test_real_scale_position_uses_physical_meter_scale();
    test_illustrative_planets_keep_old_visible_radius();
    test_real_scale_mars_radius_uses_physical_meter_scale();
    test_vesta_uses_physical_radius_in_real_scale_and_distinct_illustrative_radius();
    test_jupiter_uses_planet_scale_and_distinct_catalog_color();
    test_saturn_uses_planet_scale_ring_extent_and_distinct_color();
    test_outer_planets_use_planet_scale_and_distinct_colors();
    test_illustrative_moon_is_smaller_but_still_visible();
    test_illustrative_earth_and_moon_do_not_overlap_at_perigee();
    test_illustrative_martian_moons_are_visible_and_outside_mars();
    test_real_scale_trail_point_uses_physical_meter_scale();
    test_illustrative_moon_trail_uses_expanded_parent_relative_position();
    test_illustrative_phobos_trail_matches_visible_body_position();
    test_illustrative_satellite_position_uses_parent_metadata_not_name();
    test_body_color_uses_catalog_id_not_name();
    test_vesta_color_uses_catalog_id_not_name();
    test_deimos_mimas_and_uranian_moons_use_honest_albedo_colors();
    test_dwarf_planet_albedo_colors();
    test_corotating_trail_frame_preserves_l4_and_falls_back_cleanly();
    test_trail_rendering_keeps_long_runs_bounded();
    puts("test_renderer passed");
    return 0;
}
