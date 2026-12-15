#include "require_assert.h"

#include <assert.h>
#include <float.h>
#include <math.h>
#include <stdio.h>
#include <string.h>

#include "app/body_trails.h"
#include "sim/constants.h"
#include "sim/solar_system.h"

static void assert_vec3d_equal(Vec3d actual, Vec3d expected)
{
    assert(actual.x == expected.x);
    assert(actual.y == expected.y);
    assert(actual.z == expected.z);
}

static void test_trails_start_empty_for_all_body_slots(void)
{
    BodyTrails trails = body_trails_create();

    for (size_t i = 0; i < SOLAR_SYSTEM_BODY_CAPACITY; ++i) {
        assert(body_trails_point_count(&trails, i) == 0);
    }
}

static void test_trails_record_non_stars(void)
{
    SolarSystem system = solar_system_create_sun_mercury_venus_earth_moon_mars_phobos_deimos_vesta_jupiter();
    BodyTrails trails = body_trails_create();

    body_trails_record_system(&trails, &system);

    assert(body_trails_point_count(&trails, 0) == 0);
    assert(body_trails_point_count(&trails, 1) == 1);
    assert(body_trails_point_count(&trails, 2) == 1);
    assert(body_trails_point_count(&trails, 3) == 1);
    assert(body_trails_point_count(&trails, 4) == 1);
    assert(body_trails_point_count(&trails, 5) == 1);
    assert(body_trails_point_count(&trails, 6) == 1);
    assert(body_trails_point_count(&trails, 7) == 1);
    assert(body_trails_point_count(&trails, 8) == 1);
    assert(body_trails_point_count(&trails, 9) == 1);
    assert_vec3d_equal(body_trails_point_at(&trails, 3, 0), system.bodies[3].position_m);
    assert_vec3d_equal(body_trails_point_at(&trails, 4, 0), system.bodies[4].position_m);
    assert_vec3d_equal(body_trails_point_at(&trails, 5, 0), system.bodies[5].position_m);
    assert_vec3d_equal(body_trails_point_at(&trails, 6, 0), system.bodies[6].position_m);
    assert_vec3d_equal(body_trails_point_at(&trails, 7, 0), system.bodies[7].position_m);
    assert_vec3d_equal(body_trails_point_at(&trails, 8, 0), system.bodies[8].position_m);
    assert_vec3d_equal(body_trails_point_at(&trails, 9, 0), system.bodies[9].position_m);
    body_trails_destroy(&trails);
}

static void test_trails_append_new_positions_after_motion(void)
{
    SolarSystem system = solar_system_create_current();
    BodyTrails trails = body_trails_create();

    body_trails_record_system(&trails, &system);
    solar_system_step(&system, SOLAR_DAY_SECONDS);
    body_trails_record_system(&trails, &system);

    assert(body_trails_point_count(&trails, 3) == 2);
    assert(body_trails_point_count(&trails, 4) == 2);
    assert(body_trails_point_count(&trails, 5) == 2);
    assert(body_trails_point_count(&trails, 6) == 2);
    assert(body_trails_point_count(&trails, 7) == 2);
    assert(body_trails_point_count(&trails, 8) == 2);
    assert(body_trails_point_count(&trails, 9) == 2);
    assert_vec3d_equal(body_trails_point_at(&trails, 3, 1), system.bodies[3].position_m);
    assert_vec3d_equal(body_trails_point_at(&trails, 4, 1), system.bodies[4].position_m);
    assert_vec3d_equal(body_trails_point_at(&trails, 5, 1), system.bodies[5].position_m);
    assert_vec3d_equal(body_trails_point_at(&trails, 6, 1), system.bodies[6].position_m);
    assert_vec3d_equal(body_trails_point_at(&trails, 7, 1), system.bodies[7].position_m);
    assert_vec3d_equal(body_trails_point_at(&trails, 8, 1), system.bodies[8].position_m);
    assert_vec3d_equal(body_trails_point_at(&trails, 9, 1), system.bodies[9].position_m);
    for (size_t i = 10; i < system.body_count; ++i) {
        assert(body_trails_point_count(&trails, i) == 2);
        assert_vec3d_equal(body_trails_point_at(&trails, i, 1), system.bodies[i].position_m);
    }
    assert(strcmp(system.bodies[14].name, "Saturn") == 0);
    assert(body_trails_point_count(&trails, 14) == 2);
    body_trails_destroy(&trails);
}

static void test_trails_keep_every_recorded_point_beyond_initial_capacity(void)
{
    SolarSystem system = solar_system_create_sun_mercury_venus_earth_moon_mars_phobos_deimos();
    BodyTrails trails = body_trails_create();

    for (size_t i = 0; i < SOLAR_TRAIL_INITIAL_CAPACITY + 3; ++i) {
        system.elapsed_seconds = (double)i * 300.0;
        system.bodies[3].position_m = (Vec3d){(double)i, 0.0, 0.0};
        body_trails_record_system(&trails, &system);
    }

    assert(body_trails_point_count(&trails, 3) == SOLAR_TRAIL_INITIAL_CAPACITY + 3);
    assert_vec3d_equal(body_trails_point_at(&trails, 3, 0), (Vec3d){0.0, 0.0, 0.0});
    assert_vec3d_equal(body_trails_point_at(&trails, 3, SOLAR_TRAIL_INITIAL_CAPACITY + 2), (Vec3d){(double)(SOLAR_TRAIL_INITIAL_CAPACITY + 2), 0.0, 0.0});

    body_trails_destroy(&trails);
}

static void test_trails_keep_full_run_endpoints_with_bounded_storage(void)
{
    SolarSystem system = solar_system_create_sun_mercury_venus_earth_moon_mars_phobos_deimos();
    BodyTrails trails = body_trails_create();
    const size_t sample_count = SOLAR_TRAIL_MAX_POINTS * 3 + 7;

    for (size_t i = 0; i < sample_count; ++i) {
        system.elapsed_seconds = (double)i * 300.0;
        system.bodies[3].position_m = (Vec3d){(double)i, 0.0, 0.0};
        body_trails_record_system(&trails, &system);
    }

    assert(body_trails_point_count(&trails, 3) <= SOLAR_TRAIL_MAX_POINTS);
    assert_vec3d_equal(body_trails_point_at(&trails, 3, 0), (Vec3d){0.0, 0.0, 0.0});
    assert_vec3d_equal(
        body_trails_point_at(&trails, 3, body_trails_point_count(&trails, 3) - 1),
        (Vec3d){(double)(sample_count - 1), 0.0, 0.0}
    );
    assert(!body_trails_recording_failed(&trails));

    body_trails_destroy(&trails);
}

static void test_long_curved_history_keeps_temporal_coverage_and_live_endpoint(void)
{
    SolarSystem system = solar_system_create_sun_mercury_venus_earth_moon();
    BodyTrails trails = body_trails_create();
    const double duration = 86.83 * SOLAR_DAY_SECONDS;
    const double period = 87.9677 * SOLAR_DAY_SECONDS;

    /* A known circle detects chords across erased history. The parent/child
     * coordinates independently encode sample times to detect desynchronization. */
    for (double t = 0.0;; t = fmin(t + 60.0, duration)) {
        double angle = 2.0 * acos(-1.0) * t / period;
        system.elapsed_seconds = t;
        system.bodies[1].position_m = (Vec3d){cos(angle), 0.0, sin(angle)};
        system.bodies[3].position_m = (Vec3d){t, 0.0, 0.0};
        system.bodies[4].position_m = (Vec3d){t + 100.0, 0.0, 0.0};
        body_trails_record_system(&trails, &system);
        if (t == duration) break;
    }

    size_t count = body_trails_point_count(&trails, 1);
    assert(count > 2 && count <= SOLAR_TRAIL_MAX_POINTS);
    assert(body_trails_point_count(&trails, 3) == count);
    assert(body_trails_point_count(&trails, 4) == count);
    assert_vec3d_equal(body_trails_point_at(&trails, 1, 0), (Vec3d){1.0, 0.0, 0.0});
    assert_vec3d_equal(body_trails_point_at(&trails, 1, count - 1), system.bodies[1].position_m);

    for (size_t i = 1; i < count; ++i) {
        double previous_time = body_trails_point_at(&trails, 3, i - 1).x;
        double time = body_trails_point_at(&trails, 3, i).x;
        assert(time > previous_time);
        assert(time - previous_time <= 2.0 * duration / (double)(count - 2));
        assert(body_trails_point_at(&trails, 4, i).x == time + 100.0);

        Vec3d midpoint = vec3d_scale(vec3d_add(
            body_trails_point_at(&trails, 1, i - 1), body_trails_point_at(&trails, 1, i)
        ), 0.5);
        assert(1.0 - vec3d_length(midpoint) < 0.0001);
    }
    body_trails_destroy(&trails);
}

static void test_moving_star_compaction_interval_oob_and_destroy(void)
{
    SolarSystem system = solar_system_create_sun_mercury();
    system.bodies[0].fixed = false; /* moving star, as in barycentric-core */
    BodyTrails trails = body_trails_create();

    assert(trails.sample_interval_seconds == SOLAR_TRAIL_INITIAL_INTERVAL_SECONDS);
    for (size_t i = 0; i < SOLAR_TRAIL_MAX_POINTS; ++i) {
        system.elapsed_seconds = (double)i * SOLAR_TRAIL_INITIAL_INTERVAL_SECONDS;
        system.bodies[0].position_m = (Vec3d){(double)i * 10.0, 0.0, 0.0};
        system.bodies[1].position_m = (Vec3d){(double)i * 100.0, 0.0, 0.0};
        body_trails_record_system(&trails, &system);
    }
    /* A moving star records synchronized points alongside planets, and hitting
     * SOLAR_TRAIL_MAX_POINTS compacts and doubles sample_interval_seconds. */
    assert(body_trails_point_count(&trails, 0) == body_trails_point_count(&trails, 1));
    assert(body_trails_point_count(&trails, 0) == (SOLAR_TRAIL_MAX_POINTS + 1) / 2);
    assert(trails.sample_interval_seconds == 2.0 * SOLAR_TRAIL_INITIAL_INTERVAL_SECONDS);
    assert_vec3d_equal(body_trails_point_at(&trails, 0, 0), (Vec3d){0.0, 0.0, 0.0});

    /* Out-of-bounds body and point indices return 0 / zero vector safely. */
    assert(body_trails_point_count(&trails, SOLAR_SYSTEM_BODY_CAPACITY) == 0);
    assert(body_trails_point_count(&trails, SOLAR_SYSTEM_BODY_CAPACITY + 99) == 0);
    assert_vec3d_equal(body_trails_point_at(&trails, SOLAR_SYSTEM_BODY_CAPACITY, 0), vec3d_zero());
    assert_vec3d_equal(body_trails_point_at(&trails, 0, SOLAR_TRAIL_MAX_POINTS + 5), vec3d_zero());

    /* Destroy is idempotent and resets interval to initial cadence. */
    body_trails_destroy(&trails);
    body_trails_destroy(&trails);
    assert(body_trails_point_count(&trails, 0) == 0);
    assert(trails.sample_interval_seconds == SOLAR_TRAIL_INITIAL_INTERVAL_SECONDS);
}

static void test_sample_due_and_sync_latest_helpers(void)
{
    SolarSystem system = solar_system_create_sun_mercury();
    BodyTrails direct = body_trails_create();
    BodyTrails hoisted = body_trails_create();

    assert(!body_trails_sample_due(NULL, 0.0));
    body_trails_sync_latest(NULL, &system);
    body_trails_sync_latest(&hoisted, NULL);

    /* Sample due at t=0 matches initial record, then waits for 300s - roundoff. */
    assert(body_trails_sample_due(&hoisted, 0.0));
    body_trails_record_system(&direct, &system);
    body_trails_record_system(&hoisted, &system);

    assert(!body_trails_sample_due(&hoisted, 285.0));
    assert(body_trails_sample_due(&hoisted, 300.0 - 4.0 * DBL_EPSILON * 300.0));
    assert(body_trails_sample_due(&hoisted, 300.0));

    /* Advance 3 ticks (45s): only latest position updates cleanly via sync_latest. */
    for (int t = 1; t <= 3; ++t) {
        system.elapsed_seconds = 15.0 * (double)t;
        system.bodies[1].position_m.x += 1234.5;
        body_trails_record_system(&direct, &system);
        assert(!body_trails_sample_due(&hoisted, system.elapsed_seconds));
    }
    body_trails_sync_latest(&hoisted, &system);

    assert(hoisted.latest_seconds == direct.latest_seconds);
    assert(body_trails_point_count(&hoisted, 1) == body_trails_point_count(&direct, 1));
    assert_vec3d_equal(
        body_trails_point_at(&hoisted, 1, body_trails_point_count(&hoisted, 1) - 1),
        body_trails_point_at(&direct, 1, body_trails_point_count(&direct, 1) - 1)
    );

    /* Next sample boundary (300s) syncs and appends identically. */
    system.elapsed_seconds = 300.0;
    system.bodies[1].position_m.x += 9999.0;
    assert(body_trails_sample_due(&hoisted, system.elapsed_seconds));
    body_trails_record_system(&direct, &system);
    body_trails_record_system(&hoisted, &system);
    assert(body_trails_point_count(&hoisted, 1) == 2);
    assert(memcmp(&hoisted.trails[1].latest_position_m, &direct.trails[1].latest_position_m, sizeof(Vec3d)) == 0);

    /* Failed state suppresses both sample_due and sync_latest updates. */
    double prev_latest = hoisted.latest_seconds;
    hoisted.recording_failed = true;
    system.elapsed_seconds = 900.0;
    assert(!body_trails_sample_due(&hoisted, system.elapsed_seconds));
    body_trails_sync_latest(&hoisted, &system);
    assert(hoisted.latest_seconds == prev_latest);

    body_trails_destroy(&direct);
    body_trails_destroy(&hoisted);
}

int main(void)
{
    test_trails_start_empty_for_all_body_slots();
    test_trails_record_non_stars();
    test_trails_append_new_positions_after_motion();
    test_trails_keep_every_recorded_point_beyond_initial_capacity();
    test_trails_keep_full_run_endpoints_with_bounded_storage();
    test_long_curved_history_keeps_temporal_coverage_and_live_endpoint();
    test_moving_star_compaction_interval_oob_and_destroy();
    test_sample_due_and_sync_latest_helpers();
    puts("test_body_trails passed");
    return 0;
}
