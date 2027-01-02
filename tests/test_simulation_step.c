#include "require_assert.h"

#include <assert.h>
#include <math.h>
#include <stdio.h>
#include <string.h>

#include "app/body_trails.h"
#include "app/simulation_step.h"
#include "sim/constants.h"
#include "sim/lessons.h"
#include "sim/physics.h"
#include "sim/solar_system.h"

static void assert_vec3d_equal(Vec3d actual, Vec3d expected)
{
    assert(actual.x == expected.x);
    assert(actual.y == expected.y);
    assert(actual.z == expected.z);
}

static void test_trail_sampling_is_independent_of_physics_step_size(void)
{
    SolarSystem system = solar_system_create_sun_mercury_venus_earth_moon_mars_phobos_deimos_vesta_jupiter();
    BodyTrails trails = body_trails_create();
    SimulationClock clock = {0};

    body_trails_record_system(&trails, &system);
    solar_app_step_system_with_trails(&system, &trails, &clock, SOLAR_DAY_SECONDS, 5760);

    assert(body_trails_point_count(&trails, 0) == 0);
    assert(body_trails_point_count(&trails, 1) == 1 + 288);
    assert(body_trails_point_count(&trails, 3) == 1 + 288);
    assert(body_trails_point_count(&trails, 5) == 1 + 288);
    assert(body_trails_point_count(&trails, 6) == 1 + 288);
    assert(body_trails_point_count(&trails, 7) == 1 + 288);
    assert(body_trails_point_count(&trails, 8) == 1 + 288);
    assert(body_trails_point_count(&trails, 9) == 1 + 288);
    assert_vec3d_equal(body_trails_point_at(&trails, 6, body_trails_point_count(&trails, 6) - 1), system.bodies[6].position_m);
    assert_vec3d_equal(body_trails_point_at(&trails, 7, body_trails_point_count(&trails, 7) - 1), system.bodies[7].position_m);
    assert_vec3d_equal(body_trails_point_at(&trails, 8, body_trails_point_count(&trails, 8) - 1), system.bodies[8].position_m);
    assert_vec3d_equal(body_trails_point_at(&trails, 9, body_trails_point_count(&trails, 9) - 1), system.bodies[9].position_m);

    body_trails_destroy(&trails);
}

static void test_frame_partitioning_preserves_state_and_pending_time(void)
{
    SolarSystem system = solar_system_create_sun_mercury_venus_earth_moon_mars_phobos_deimos();
    BodyTrails trails = body_trails_create();
    SolarSystem partitioned = system;
    BodyTrails partitioned_trails = body_trails_create();
    SimulationClock clock = {0};
    SimulationClock partitioned_clock = {0};

    body_trails_record_system(&trails, &system);
    body_trails_record_system(&partitioned_trails, &partitioned);
    solar_app_step_system_with_trails(&system, &trails, &clock, 650.0, 10);
    assert(system.elapsed_seconds == 150 && clock.pending_seconds == 500);
    while (clock.pending_seconds >= 15) solar_app_step_system_with_trails(&system, &trails, &clock, 0, 10);
    for (int i = 0; i < 65; ++i) {
        solar_app_step_system_with_trails(&partitioned, &partitioned_trails, &partitioned_clock, 10.0, 10);
    }

    assert(system.elapsed_seconds == 645.0);
    assert(clock.pending_seconds == 5.0);
    assert(partitioned_clock.pending_seconds == clock.pending_seconds);
    for (size_t i = 0; i < system.body_count; ++i) {
        assert_vec3d_equal(system.bodies[i].position_m, partitioned.bodies[i].position_m);
        assert_vec3d_equal(system.bodies[i].velocity_mps, partitioned.bodies[i].velocity_mps);
    }
    assert(body_trails_point_count(&trails, 1) == 4);
    assert_vec3d_equal(body_trails_point_at(&trails, 1, 3), system.bodies[1].position_m);

    body_trails_destroy(&trails);
    body_trails_destroy(&partitioned_trails);
}

static void test_stalled_frames_are_distinguished_from_slow_frames(void)
{
    /* Ordinary and merely slow frames are real elapsed playback time. */
    assert(!simulation_frame_is_stall(0.0));
    assert(!simulation_frame_is_stall(1.0 / 60.0));
    assert(!simulation_frame_is_stall(0.5));
    assert(!simulation_frame_is_stall(SOLAR_APP_STALL_FRAME_SECONDS));
    /* Sleep, debugger pauses and corrupt clocks are not playback time. */
    assert(simulation_frame_is_stall(nextafter(SOLAR_APP_STALL_FRAME_SECONDS, INFINITY)));
    assert(simulation_frame_is_stall(8.0 * 3600.0));
    assert(simulation_frame_is_stall(-0.01));
    assert(simulation_frame_is_stall(NAN));
    assert(simulation_frame_is_stall(INFINITY));
}

static void test_martian_moons_keep_phase_over_100_days(void)
{
    const double duration = 100.0 * SOLAR_DAY_SECONDS;
    for (int moon = 0; moon < 2; ++moon) {
        Body mars = solar_system_create_mars_at_perihelion();
        mars.position_m = vec3d_zero();
        mars.velocity_mps = vec3d_zero();
        Body satellite = moon == 0 ? solar_system_create_phobos_at_periareion_near_mars(&mars)
                                  : solar_system_create_deimos_at_periareion_near_mars(&mars);
        SolarSystem system = {.bodies = {mars, satellite}, .body_count = 2};
        double a = moon == 0 ? SOLAR_PHOBOS_SEMI_MAJOR_AXIS_M : SOLAR_DEIMOS_SEMI_MAJOR_AXIS_M;
        double e = moon == 0 ? SOLAR_PHOBOS_ECCENTRICITY : SOLAR_DEIMOS_ECCENTRICITY;
        double mu = SOLAR_G * (mars.mass_kg + satellite.mass_kg);
        double mean_anomaly = fmod(sqrt(mu / (a * a * a)) * duration, 2.0 * acos(-1.0));
        double eccentric_anomaly = mean_anomaly;
        for (int i = 0; i < 12; ++i) {
            eccentric_anomaly -= (eccentric_anomaly - e * sin(eccentric_anomaly) - mean_anomaly)
                / (1.0 - e * cos(eccentric_anomaly));
        }
        /* Prograde motion runs from periapsis toward ecliptic +Y, which is
         * simulation -Z; Deimos starts on the opposite side (-X). */
        double direction = moon == 0 ? 1.0 : -1.0;
        Vec3d expected = {direction * a * (cos(eccentric_anomaly) - e), 0.0,
            -direction * a * sqrt(1.0 - e * e) * sin(eccentric_anomaly)};

        for (double t = 0.0; t < duration; t += SOLAR_APP_MAX_PHYSICS_STEP_SECONDS) {
            solar_system_step(&system, fmin(SOLAR_APP_MAX_PHYSICS_STEP_SECONDS, duration - t));
        }
        Vec3d relative = vec3d_sub(system.bodies[1].position_m, system.bodies[0].position_m);
        Vec3d velocity = vec3d_sub(system.bodies[1].velocity_mps, system.bodies[0].velocity_mps);
        double angle_error = fabs(atan2(relative.x * expected.z - relative.z * expected.x,
            relative.x * expected.x + relative.z * expected.z)) * 180.0 / acos(-1.0);
        double energy = 0.5 * vec3d_length_squared(velocity) - mu / vec3d_length(relative);
        double expected_energy = -mu / (2.0 * a);
        printf("%s 100-day phase error: %.6f degrees\n", satellite.name, angle_error);
        fflush(stdout);
        assert(angle_error < 1.0);
        assert(fabs((energy - expected_energy) / expected_energy) < 0.000001);
    }
}

/* Steps a scene with the app step and with half steps, then checks every
 * body's parent-relative position agrees within 1% (V22). */
static void assert_scene_converges(SolarSystem actual, double days, bool print)
{
    SolarSystem reference = actual;
    const double dt = SOLAR_APP_MAX_PHYSICS_STEP_SECONDS;
    for (double t = 0.0; t < days * SOLAR_DAY_SECONDS; t += dt) {
        solar_system_step(&actual, dt);
        solar_system_step(&reference, dt * 0.5);
        solar_system_step(&reference, dt * 0.5);
    }
    double worst = 0;
    for (size_t i = 1; i < actual.body_count; ++i) {
        int parent_index = solar_system_parent_index(&actual, i);
        assert(parent_index >= 0);
        Vec3d position = vec3d_sub(actual.bodies[i].position_m, actual.bodies[parent_index].position_m);
        Vec3d expected = vec3d_sub(reference.bodies[i].position_m, reference.bodies[parent_index].position_m);
        double relative_error = vec3d_length(vec3d_sub(position, expected)) / vec3d_length(expected);
        if (print) printf("%s %.0f-day half-step discrepancy: %.6f%%\n", actual.bodies[i].name, days, 100.0 * relative_error);
        worst = fmax(worst, relative_error);
        assert(relative_error < 0.01);
    }
    if (!print) printf("worst %.0f-day half-step discrepancy over %zu bodies: %.6f%%\n", days, actual.body_count, 100.0 * worst);
}

static void test_full_scene_converges_over_100_days(void)
{
    assert_scene_converges(solar_system_create_current(), 100, true);
}

/* Family scenes hold up to 300 bodies; 20 days still spans dozens of orbits
 * of the fast inner moons (Pan, Cordelia, Naiad: 7-8 hours; Dimorphos: 11.8
 * hours around Didymos) and keeps the
 * sanitizer run affordable. Saturn's Janus/Epimetheus co-orbitals and the
 * Tethys/Dione trojans are included. */
static void test_family_scenes_converge_over_20_days(void)
{
    const BodyId planets[] = {BODY_ID_JUPITER, BODY_ID_SATURN, BODY_ID_URANUS, BODY_ID_NEPTUNE, BODY_ID_PLUTO, BODY_ID_DIDYMOS,
        BODY_ID_PATROCLUS};
    for (size_t k = 0; k < sizeof(planets) / sizeof(planets[0]); ++k) {
        SolarSystem family;
        assert(solar_system_create_family(planets[k], &family));
        assert_scene_converges(family, 20, false);
    }
}

static void test_clock_1pn_flag_and_contact_monitoring_paths(void)
{
    SolarSystem newtonian = solar_system_create_sun_mercury();
    SolarSystem relativistic = newtonian;
    SolarSystem stepped_gr = newtonian;
    BodyTrails trails = body_trails_create();
    BodyTrails stepped_trails = body_trails_create();
    SimulationClock clock_n = {.step_seconds = 300.0, .integrator = PHYSICS_YOSHIDA4, .monitor_contact = true};
    SimulationClock clock_gr = {.step_seconds = 300.0, .integrator = PHYSICS_YOSHIDA4, .monitor_contact = true, .relativistic_1pn = true};
    SimulationClock clock_stepped = {.step_seconds = 300.0, .integrator = PHYSICS_YOSHIDA4, .monitor_contact = true, .relativistic_1pn = true};
    assert(!clock_n.relativistic_1pn);

    physics_compute_accelerations(newtonian.bodies, newtonian.body_count);
    physics_compute_accelerations(relativistic.bodies, relativistic.body_count);
    physics_add_1pn_schwarzschild(relativistic.bodies, relativistic.body_count);
    for (int i = 0; i < 100; ++i) {
        simulation_clock_tick(&newtonian, NULL, &clock_n);
        simulation_clock_tick(&relativistic, &trails, &clock_gr);
    }
    assert(clock_n.contact_tick == 0 && clock_gr.contact_tick == 0);
    assert(vec3d_length(vec3d_sub(relativistic.bodies[1].position_m, newtonian.bodies[1].position_m)) > 1.0);
    /* solar_app_step_system_with_trails primes 1PN accelerations identically. */
    solar_app_step_system_with_trails(&stepped_gr, &stepped_trails, &clock_stepped, 100.0 * 300.0, 200);
    assert(clock_stepped.ticks == 100 && clock_stepped.contact_tick == 0);
    assert(vec3d_length(vec3d_sub(stepped_gr.bodies[1].position_m, relativistic.bodies[1].position_m)) == 0.0);

    /* A plunging trajectory with monitor_contact = true records contact_tick > 0. */
    SolarSystem plunge = solar_system_create_sun_mercury();
    plunge.bodies[1].position_m = (Vec3d){plunge.bodies[0].radius_m + plunge.bodies[1].radius_m + 1000.0, 0.0, 0.0};
    plunge.bodies[1].velocity_mps = (Vec3d){-5000.0, 0.0, 0.0};
    SimulationClock plunge_clock = {.step_seconds = 1.0, .integrator = PHYSICS_VERLET, .monitor_contact = true};
    physics_compute_accelerations(plunge.bodies, plunge.body_count);
    simulation_clock_tick(&plunge, NULL, &plunge_clock);
    assert(plunge_clock.contact_tick == 1);

    body_trails_destroy(&trails);
    body_trails_destroy(&stepped_trails);
}

static void test_non_finite_dt_step_guards_and_post_merge_trail_reset(void)
{
    SolarSystem system = solar_system_create_sun_mercury();
    BodyTrails trails = body_trails_create();
    SimulationClock clock = {.step_seconds = NAN};
    assert(simulation_clock_step_seconds(&clock) == SOLAR_APP_MAX_PHYSICS_STEP_SECONDS);
    clock.step_seconds = INFINITY;
    assert(simulation_clock_step_seconds(&clock) == SOLAR_APP_MAX_PHYSICS_STEP_SECONDS);
    clock.step_seconds = 15.0;
    clock.pending_seconds = 3.0;

    /* NaN, +Inf, and negative dt_seconds must never poison pending_seconds. */
    solar_app_step_system_with_trails(&system, &trails, &clock, NAN, 100);
    solar_app_step_system_with_trails(&system, &trails, &clock, INFINITY, 100);
    solar_app_step_system_with_trails(&system, &trails, &clock, -10.0, 100);
    assert(clock.ticks == 0 && clock.pending_seconds == 3.0);
    body_trails_destroy(&trails);

    /* Merging two colliding spheres resets trails cleanly while preserving cadence. */
    SolarSystem pair = {0};
    pair.bodies[0] = body_create("A", BODY_KIND_ASTEROID, 1e10, 10.0, (Vec3d){-12.0, 0.0, 0.0}, (Vec3d){5.0, 0.0, 0.0}, false);
    pair.bodies[1] = body_create("B", BODY_KIND_ASTEROID, 1e10, 10.0, (Vec3d){12.0, 0.0, 0.0}, (Vec3d){-5.0, 0.0, 0.0}, false);
    pair.body_count = 2;
    BodyTrails merge_trails = body_trails_create();
    merge_trails.sample_interval_seconds = 0.1;
    SimulationClock merge_clock = {.step_seconds = 0.1, .integrator = PHYSICS_VERLET, .collision_mode = COLLISION_MERGE};
    body_trails_record_system(&merge_trails, &pair);
    assert(body_trails_point_count(&merge_trails, 0) == 1 && body_trails_point_count(&merge_trails, 1) == 1);
    solar_app_step_system_with_trails(&pair, &merge_trails, &merge_clock, 1.0, 50);
    assert(pair.body_count == 1 && merge_clock.collision_count == 1);
    assert(merge_trails.sample_interval_seconds == 0.1);
    assert(body_trails_point_count(&merge_trails, 1) == 0);
    assert(body_trails_point_count(&merge_trails, 0) >= 1);
    body_trails_destroy(&merge_trails);
}

static size_t count_subcycle_slow(const SimulationClock *clock, size_t body_count)
{
    size_t n = 0;
    for (size_t i = 0; i < body_count; ++i) {
        if (clock->subcycle_mask[i]) ++n;
    }
    return n;
}

static void assert_subcycle_mask_matches_spec(const SolarSystem *system, const SimulationClock *clock)
{
    assert(clock->subcycle_ready);
    for (size_t i = 0; i < system->body_count; ++i) {
        const Body *b = &system->bodies[i];
        int p = solar_system_parent_index(system, i);
        bool expect = false;
        if (b->mass_kg == 0.0 && !b->fixed && b->kind == BODY_KIND_MOON && p >= 0) {
            const Body *parent = &system->bodies[p];
            if (parent->mass_kg > 0.0 && parent->kind != BODY_KIND_STAR) {
                Vec3d dr = vec3d_sub(b->position_m, parent->position_m);
                Vec3d dv = vec3d_sub(b->velocity_mps, parent->velocity_mps);
                double r_rel = vec3d_length(dr);
                double v2 = vec3d_length_squared(dv);
                double mu = SOLAR_G * parent->mass_kg;
                double eps = 0.5 * v2 - mu / r_rel;
                if (r_rel > 0.0 && eps < 0.0) {
                    double a = -mu / (2.0 * eps);
                    double period = 2.0 * SOLAR_PI * sqrt((a * a * a) / mu);
                    if (r_rel > 0.1 * a && period >= 60.0 * SOLAR_DAY_SECONDS) expect = true;
                }
            }
        }
        assert((clock->subcycle_mask[i] != 0) == expect);
    }
}

static void assert_rrespa_partition_for_scene(BodyId primary)
{
    SolarSystem base = {0};
    assert(solar_system_create_family(primary, &base));

    /* A: single ticks; B: 10-tick bursts; C: whole batch. Pause at 8677 (rem=37) then run to 8704. */
    SolarSystem sys_a = base, sys_b = base, sys_c = base;
    BodyTrails trails_a = body_trails_create();
    BodyTrails trails_b = body_trails_create();
    BodyTrails trails_c = body_trails_create();
    SimulationClock clk_a = {0}, clk_b = {0}, clk_c = {0};

    body_trails_record_system(&trails_a, &sys_a);
    body_trails_record_system(&trails_b, &sys_b);
    body_trails_record_system(&trails_c, &sys_c);

    physics_compute_accelerations(sys_a.bodies, sys_a.body_count);
    for (uint64_t t = 0; t < 8677; ++t) {
        simulation_clock_tick(&sys_a, &trails_a, &clk_a);
    }
    clk_b.pending_seconds = 8677.0 * SOLAR_APP_MAX_PHYSICS_STEP_SECONDS;
    while (clk_b.ticks < 8677) {
        solar_app_step_system_with_trails(&sys_b, &trails_b, &clk_b, 0.0, 10);
    }
    assert(clk_a.ticks == 8677 && clk_b.ticks == 8677);
    assert(clk_b.pending_seconds == 0.0);
    assert_subcycle_mask_matches_spec(&base, &clk_a);
    assert(memcmp(clk_a.subcycle_mask, clk_b.subcycle_mask, sys_a.body_count) == 0);
    SolarSystem fresh_mid = sys_b;
    physics_compute_accelerations(fresh_mid.bodies, fresh_mid.body_count);
    for (size_t i = 0; i < sys_a.body_count; ++i) {
        assert(memcmp(&sys_a.bodies[i].position_m, &sys_b.bodies[i].position_m, sizeof(Vec3d)) == 0);
        assert(memcmp(&sys_a.bodies[i].velocity_mps, &sys_b.bodies[i].velocity_mps, sizeof(Vec3d)) == 0);
        assert(memcmp(&sys_a.bodies[i].acceleration_mps2, &sys_b.bodies[i].acceleration_mps2, sizeof(Vec3d)) == 0);
        assert(memcmp(&sys_b.bodies[i].acceleration_mps2, &fresh_mid.bodies[i].acceleration_mps2, sizeof(Vec3d)) == 0);
    }

    /* Resume mid-superstep from 8677 to 8704 (= 136 * 64). */
    for (uint64_t t = 8677; t < 8704; ++t) {
        simulation_clock_tick(&sys_a, &trails_a, &clk_a);
    }
    clk_b.pending_seconds = 27.0 * SOLAR_APP_MAX_PHYSICS_STEP_SECONDS;
    while (clk_b.ticks < 8704) {
        solar_app_step_system_with_trails(&sys_b, &trails_b, &clk_b, 0.0, 10);
    }
    solar_app_step_system_with_trails(&sys_c, &trails_c, &clk_c, 8704.0 * SOLAR_APP_MAX_PHYSICS_STEP_SECONDS, 10000);

    assert(clk_a.ticks == 8704 && clk_b.ticks == 8704 && clk_c.ticks == 8704);
    assert(sys_a.elapsed_seconds == sys_c.elapsed_seconds);
    for (size_t i = 0; i < sys_a.body_count; ++i) {
        assert(memcmp(&sys_a.bodies[i].position_m, &sys_b.bodies[i].position_m, sizeof(Vec3d)) == 0);
        assert(memcmp(&sys_a.bodies[i].velocity_mps, &sys_b.bodies[i].velocity_mps, sizeof(Vec3d)) == 0);
        assert(memcmp(&sys_a.bodies[i].position_m, &sys_c.bodies[i].position_m, sizeof(Vec3d)) == 0);
        assert(memcmp(&sys_a.bodies[i].velocity_mps, &sys_c.bodies[i].velocity_mps, sizeof(Vec3d)) == 0);
        assert(body_trails_point_count(&trails_b, i) == body_trails_point_count(&trails_a, i));
        assert(body_trails_point_count(&trails_c, i) == body_trails_point_count(&trails_a, i));
        size_t pts = body_trails_point_count(&trails_c, i);
        for (size_t p = 0; p < pts; ++p) {
            Vec3d pa = body_trails_point_at(&trails_a, i, p);
            Vec3d pb = body_trails_point_at(&trails_b, i, p);
            Vec3d pc = body_trails_point_at(&trails_c, i, p);
            assert(memcmp(&pa, &pb, sizeof(Vec3d)) == 0);
            assert(memcmp(&pa, &pc, sizeof(Vec3d)) == 0);
        }
    }

    body_trails_destroy(&trails_a);
    body_trails_destroy(&trails_b);
    body_trails_destroy(&trails_c);
}

static void test_rrespa_subcycling_classification_partition_and_accuracy(void)
{
    /* (d) Core scene has 0 subcycled bodies and matches uniform 15s Verlet bit-for-bit. */
    SolarSystem core_ref = solar_system_create_current();
    SolarSystem core_batched = core_ref;
    BodyTrails core_trails = body_trails_create();
    SimulationClock core_clk = {0};
    physics_compute_accelerations(core_ref.bodies, core_ref.body_count);
    for (int i = 0; i < 640; ++i) {
        physics_step_from_accelerations(core_ref.bodies, core_ref.body_count, SOLAR_APP_MAX_PHYSICS_STEP_SECONDS);
    }
    solar_app_step_system_with_trails(&core_batched, &core_trails, &core_clk, 640.0 * SOLAR_APP_MAX_PHYSICS_STEP_SECONDS, 1000);
    assert(core_clk.subcycle_ready);
    assert(count_subcycle_slow(&core_clk, core_batched.body_count) == 0);
    for (size_t i = 0; i < core_batched.body_count; ++i) {
        assert(memcmp(&core_batched.bodies[i].position_m, &core_ref.bodies[i].position_m, sizeof(Vec3d)) == 0);
        assert(memcmp(&core_batched.bodies[i].velocity_mps, &core_ref.bodies[i].velocity_mps, sizeof(Vec3d)) == 0);
    }

    /* Re-classifies cleanly when reusing a clock at ticks == 0 on saturn-system. */
    core_clk.ticks = 0;
    core_clk.pending_seconds = 0.0;
    SolarSystem sat_reuse = {0};
    assert(solar_system_create_family(BODY_ID_SATURN, &sat_reuse));
    solar_app_step_system_with_trails(&sat_reuse, NULL, &core_clk, SOLAR_APP_MAX_PHYSICS_STEP_SECONDS, 1);
    size_t sat_slow = count_subcycle_slow(&core_clk, sat_reuse.body_count);
    size_t sat_fast = sat_reuse.body_count - sat_slow;
    assert(sat_fast == 33 && sat_slow > 200);
    assert_subcycle_mask_matches_spec(&sat_reuse, &core_clk);

    /* (b) Saturn and Jupiter frame-partitioning bit-identity across mid-superstep pause. */
    assert_rrespa_partition_for_scene(BODY_ID_SATURN);
    assert_rrespa_partition_for_scene(BODY_ID_JUPITER);

    /* (c) 1-day accuracy vs uniform 15s Verlet in saturn-system: 0.0 m (bit-identical) on all
     * 33 inner/massive bodies and < 1e-5 parent-relative position error on outer irregulars. */
    SolarSystem sat_ref = {0};
    assert(solar_system_create_family(BODY_ID_SATURN, &sat_ref));
    SolarSystem sat_respa = sat_ref;
    SimulationClock clk_respa = {0};
    physics_compute_accelerations(sat_ref.bodies, sat_ref.body_count);
    for (int s = 0; s < 5760; ++s) {
        physics_step_from_accelerations(sat_ref.bodies, sat_ref.body_count, SOLAR_APP_MAX_PHYSICS_STEP_SECONDS);
    }
    solar_app_step_system_with_trails(&sat_respa, NULL, &clk_respa, SOLAR_DAY_SECONDS, 6000);
    assert(clk_respa.ticks == 5760);
    double max_slow_rel_err = 0.0;
    for (size_t i = 0; i < sat_respa.body_count; ++i) {
        if (!clk_respa.subcycle_mask[i]) {
            assert(memcmp(&sat_respa.bodies[i].position_m, &sat_ref.bodies[i].position_m, sizeof(Vec3d)) == 0);
            assert(memcmp(&sat_respa.bodies[i].velocity_mps, &sat_ref.bodies[i].velocity_mps, sizeof(Vec3d)) == 0);
        } else {
            int p = solar_system_parent_index(&sat_respa, i);
            assert(p >= 0);
            Vec3d rel_respa = vec3d_sub(sat_respa.bodies[i].position_m, sat_respa.bodies[p].position_m);
            Vec3d rel_ref = vec3d_sub(sat_ref.bodies[i].position_m, sat_ref.bodies[p].position_m);
            double err = vec3d_length(vec3d_sub(rel_respa, rel_ref)) / vec3d_length(rel_ref);
            if (err > max_slow_rel_err) max_slow_rel_err = err;
            assert(err < 1e-5);
        }
    }
    printf("saturn-system 1-day max irregular moon rel error: %.3e\n", max_slow_rel_err);

    /* Mid-cycle observable state accuracy at ticks 1 and 37 vs uniform 15s Verlet:
     * slow irregular moons must keep exact current acceleration and < 1e-7 relative
     * parent-relative velocity error instead of stale half-step drift values. */
    const uint64_t mid_ticks[2] = {1, 37};
    for (size_t m = 0; m < 2; ++m) {
        SolarSystem u_ref = {0};
        assert(solar_system_create_family(BODY_ID_SATURN, &u_ref));
        SolarSystem r_mid = u_ref;
        SimulationClock r_clk = {0};
        physics_compute_accelerations(u_ref.bodies, u_ref.body_count);
        for (uint64_t t = 0; t < mid_ticks[m]; ++t) {
            physics_step_from_accelerations(u_ref.bodies, u_ref.body_count, SOLAR_APP_MAX_PHYSICS_STEP_SECONDS);
        }
        solar_app_step_system_with_trails(&r_mid, NULL, &r_clk,
            (double)mid_ticks[m] * SOLAR_APP_MAX_PHYSICS_STEP_SECONDS, 100);
        assert(r_clk.ticks == mid_ticks[m]);
        SolarSystem exact_a = r_mid;
        physics_compute_accelerations(exact_a.bodies, exact_a.body_count);
        for (size_t i = 0; i < r_mid.body_count; ++i) {
            assert(memcmp(&r_mid.bodies[i].acceleration_mps2, &exact_a.bodies[i].acceleration_mps2, sizeof(Vec3d)) == 0);
            if (!r_clk.subcycle_mask[i]) {
                assert(memcmp(&r_mid.bodies[i].position_m, &u_ref.bodies[i].position_m, sizeof(Vec3d)) == 0);
                assert(memcmp(&r_mid.bodies[i].velocity_mps, &u_ref.bodies[i].velocity_mps, sizeof(Vec3d)) == 0);
            } else {
                int p = solar_system_parent_index(&r_mid, i);
                assert(p >= 0);
                Vec3d rv = vec3d_sub(r_mid.bodies[i].velocity_mps, r_mid.bodies[p].velocity_mps);
                Vec3d uv = vec3d_sub(u_ref.bodies[i].velocity_mps, u_ref.bodies[p].velocity_mps);
                double v_err = vec3d_length(vec3d_sub(rv, uv)) / vec3d_length(uv);
                assert(v_err < 1e-7);
            }
        }
    }

    /* Gating: step != 15s (e.g. 10s), monitor_contact, relativistic_1pn,
     * PHYSICS_EULER, and COLLISION_BOUNCE disable subcycling cleanly. */
    SolarSystem sat_10s = {0};
    assert(solar_system_create_family(BODY_ID_SATURN, &sat_10s));
    SolarSystem sat_10s_ref = sat_10s;
    SimulationClock clk_10s = {.step_seconds = 10.0};
    physics_compute_accelerations(sat_10s_ref.bodies, sat_10s_ref.body_count);
    for (int s = 0; s < 128; ++s) physics_step_from_accelerations(sat_10s_ref.bodies, sat_10s_ref.body_count, 10.0);
    solar_app_step_system_with_trails(&sat_10s, NULL, &clk_10s, 1280.0, 200);
    for (size_t i = 0; i < sat_10s.body_count; ++i) {
        assert(memcmp(&sat_10s.bodies[i].position_m, &sat_10s_ref.bodies[i].position_m, sizeof(Vec3d)) == 0);
    }

    SimulationClock gated_clocks[4] = {
        {.step_seconds = 15.0, .monitor_contact = true},
        {.step_seconds = 15.0, .relativistic_1pn = true},
        {.step_seconds = 15.0, .integrator = PHYSICS_EULER},
        {.step_seconds = 15.0, .collision_mode = COLLISION_BOUNCE}
    };
    for (size_t g = 0; g < 4; ++g) {
        SolarSystem gs = sat_10s_ref;
        solar_app_step_system_with_trails(&gs, NULL, &gated_clocks[g], 15.0, 1);
        assert(!gated_clocks[g].subcycle_ready);
        assert(count_subcycle_slow(&gated_clocks[g], gs.body_count) == 0);
    }

    /* (a) Kernel + SoA Verlet batch bit-identity across all 24 scenes & lessons. */
    for (int preset = 0; preset < LESSON_COUNT; ++preset) {
        SolarSystem seq = {0};
        assert(lesson_create((LessonPreset)preset, 1.0, &seq));
        SolarSystem batched = seq;
        physics_compute_accelerations(seq.bodies, seq.body_count);
        physics_compute_accelerations(batched.bodies, batched.body_count);
        for (size_t i = 0; i < seq.body_count; ++i) {
            assert(memcmp(&batched.bodies[i].acceleration_mps2, &seq.bodies[i].acceleration_mps2, sizeof(Vec3d)) == 0);
        }
        for (int s = 0; s < 16; ++s) physics_step_from_accelerations(seq.bodies, seq.body_count, 15.0);
        physics_verlet_batch_begin(batched.bodies, batched.body_count, NULL);
        physics_verlet_batch_step(15.0, 0, 16, false);
        physics_verlet_batch_end(batched.bodies, batched.body_count);
        for (size_t i = 0; i < seq.body_count; ++i) {
            assert(memcmp(&batched.bodies[i].position_m, &seq.bodies[i].position_m, sizeof(Vec3d)) == 0);
            assert(memcmp(&batched.bodies[i].velocity_mps, &seq.bodies[i].velocity_mps, sizeof(Vec3d)) == 0);
            assert(memcmp(&batched.bodies[i].acceleration_mps2, &seq.bodies[i].acceleration_mps2, sizeof(Vec3d)) == 0);
        }
    }

    body_trails_destroy(&core_trails);
}

static void test_batched_monitored_and_yoshida4_parity(void)
{
    /* Monitored contact crossing in batched advance_ticks matches single-tick
     * simulation_clock_tick bit-for-bit on contact_tick and final state. */
    SolarSystem plunge_seq = solar_system_create_sun_mercury();
    plunge_seq.bodies[1].position_m = (Vec3d){plunge_seq.bodies[0].radius_m + plunge_seq.bodies[1].radius_m + 15000.0, 0.0, 0.0};
    plunge_seq.bodies[1].velocity_mps = (Vec3d){-5000.0, 0.0, 0.0};
    SolarSystem plunge_batch = plunge_seq;
    SimulationClock clk_seq = {.step_seconds = 1.0, .integrator = PHYSICS_VERLET, .monitor_contact = true};
    SimulationClock clk_batch = clk_seq;

    physics_compute_accelerations(plunge_seq.bodies, plunge_seq.body_count);
    for (int t = 0; t < 10; ++t) simulation_clock_tick(&plunge_seq, NULL, &clk_seq);
    simulation_clock_advance_ticks(&plunge_batch, NULL, &clk_batch, 10);

    assert(clk_seq.contact_tick > 0 && clk_batch.contact_tick == clk_seq.contact_tick);
    assert(clk_batch.ticks == clk_seq.ticks && plunge_batch.elapsed_seconds == plunge_seq.elapsed_seconds);
    for (size_t i = 0; i < plunge_seq.body_count; ++i) {
        assert(memcmp(&plunge_batch.bodies[i].position_m, &plunge_seq.bodies[i].position_m, sizeof(Vec3d)) == 0);
        assert(memcmp(&plunge_batch.bodies[i].velocity_mps, &plunge_seq.bodies[i].velocity_mps, sizeof(Vec3d)) == 0);
        assert(memcmp(&plunge_batch.bodies[i].acceleration_mps2, &plunge_seq.bodies[i].acceleration_mps2, sizeof(Vec3d)) == 0);
    }

    /* Yoshida-4 batched stepping with trails matches single-tick bit-for-bit. */
    SolarSystem y4_seq = {0}, y4_batch = {0};
    assert(lesson_create(LESSON_ECCENTRIC, 1.0, &y4_seq));
    y4_batch = y4_seq;
    BodyTrails t_seq = body_trails_create(), t_batch = body_trails_create();
    body_trails_record_system(&t_seq, &y4_seq);
    body_trails_record_system(&t_batch, &y4_batch);
    SimulationClock yc_seq = {.step_seconds = 300.0, .integrator = PHYSICS_YOSHIDA4, .monitor_contact = true};
    SimulationClock yc_batch = yc_seq;
    physics_compute_accelerations(y4_seq.bodies, y4_seq.body_count);
    for (int t = 0; t < 64; ++t) simulation_clock_tick(&y4_seq, &t_seq, &yc_seq);
    simulation_clock_advance_ticks(&y4_batch, &t_batch, &yc_batch, 64);
    assert(yc_batch.ticks == 64 && yc_batch.contact_tick == yc_seq.contact_tick);
    assert(body_trails_point_count(&t_batch, 1) == body_trails_point_count(&t_seq, 1));
    for (size_t i = 0; i < y4_seq.body_count; ++i) {
        assert(memcmp(&y4_batch.bodies[i].position_m, &y4_seq.bodies[i].position_m, sizeof(Vec3d)) == 0);
        assert(memcmp(&y4_batch.bodies[i].velocity_mps, &y4_seq.bodies[i].velocity_mps, sizeof(Vec3d)) == 0);
    }
    body_trails_destroy(&t_seq);
    body_trails_destroy(&t_batch);
}

int main(void)
{
    test_stalled_frames_are_distinguished_from_slow_frames();
    test_martian_moons_keep_phase_over_100_days();
    test_full_scene_converges_over_100_days();
    test_family_scenes_converge_over_20_days();
    test_trail_sampling_is_independent_of_physics_step_size();
    test_frame_partitioning_preserves_state_and_pending_time();
    test_clock_1pn_flag_and_contact_monitoring_paths();
    test_non_finite_dt_step_guards_and_post_merge_trail_reset();
    test_rrespa_subcycling_classification_partition_and_accuracy();
    test_batched_monitored_and_yoshida4_parity();
    puts("test_simulation_step passed");
    return 0;
}
