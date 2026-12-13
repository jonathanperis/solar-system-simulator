#include "require_assert.h"
#include "test_helpers.h"

#include <assert.h>
#include <math.h>
#include <stdio.h>
#include <string.h>

#include "app/simulation_session.h"
#include "sim/collisions.h"
#include "sim/constants.h"
#include "sim/diagnostics.h"
#include "sim/orbit.h"

static void test_barycentric_translation_and_force_decomposition(void)
{
    SolarSystem core = solar_system_create_current(), barycentric;
    assert(lesson_create(LESSON_BARYCENTRIC_CORE, 1, &barycentric));
    PhysicsDiagnostics d = physics_diagnostics(&barycentric);
    assert(d.isolated && vec3d_length(d.center_of_mass_m) < 1e-5);
    double momentum_scale = SOLAR_JUPITER_MASS_KG * 15000;
    assert(vec3d_length(d.momentum_kg_mps) / momentum_scale < 1e-14);
    for (size_t i = 1; i < core.body_count; ++i) {
        Vec3d a = vec3d_sub(core.bodies[i].position_m, core.bodies[0].position_m);
        Vec3d b = vec3d_sub(barycentric.bodies[i].position_m, barycentric.bodies[0].position_m);
        assert(vec3d_length(vec3d_sub(a, b)) / vec3d_length(a) < 1e-14);
    }
    Vec3d sun = barycentric.bodies[0].position_m;
    for (int i = 0; i < 100; ++i) solar_system_step(&barycentric, 15);
    assert(vec3d_length(vec3d_sub(sun, barycentric.bodies[0].position_m)) > 1);
    assert(vec3d_length(vec3d_sub(physics_diagnostics(&barycentric).momentum_kg_mps, d.momentum_kg_mps)) / momentum_scale < 1e-12);
    ForceContribution forces[SOLAR_SYSTEM_BODY_CAPACITY];
    size_t count = physics_force_breakdown(&core, 4, forces, SOLAR_SYSTEM_BODY_CAPACITY);
    Vec3d sum = vec3d_zero(); double fractions = 0;
    for (size_t i = 0; i < count; ++i) {
        sum = vec3d_add(sum, forces[i].acceleration_mps2);
        fractions += forces[i].magnitude_fraction;
        if (i) assert(forces[i-1].magnitude_mps2 >= forces[i].magnitude_mps2);
    }
    physics_compute_accelerations(core.bodies, core.body_count);
    assert(vec3d_length(vec3d_sub(sum, core.bodies[4].acceleration_mps2)) < 1e-15);
    assert(fabs(fractions - 1) < 1e-14);
}

static void test_resonance_and_encounter_states_are_explicit_experiments(void)
{
    SolarSystem resonance, encounter;
    assert(lesson_create(LESSON_RESONANCE, 1, &resonance));
    assert(lesson_create(LESSON_ENCOUNTER, 1, &encounter));
    assert(resonance.body_count == 3 && resonance.bodies[2].mass_kg == 0);
    double mu = SOLAR_G * SOLAR_SUN_MASS_KG;
    double q = vec3d_length(resonance.bodies[2].position_m);
    double axis = 1 / (2 / q - vec3d_length_squared(resonance.bodies[2].velocity_mps) / mu);
    assert(fabs(pow(axis / vec3d_length(resonance.bodies[1].position_m), 1.5) - 2.0 / 3.0) < 1e-12);
    assert(fabs(fabs(lesson_resonant_angle_degrees(&resonance)) - 180) < 1e-9);
    /* 180 degrees reads the same in a mirrored frame, so also check a signed
     * case: Jupiter 30 degrees counterclockwise from the particle's periapsis
     * (seen from ecliptic north) gives 3*30 - 2*0 - 0 = +90 degrees. */
    SolarSystem signed_case = resonance;
    double radius_j = vec3d_length(resonance.bodies[1].position_m), speed_j = vec3d_length(resonance.bodies[1].velocity_mps);
    double lambda = acos(-1.0) / 6;
    signed_case.bodies[1].position_m = orbit_ecliptic_to_simulation((Vec3d){radius_j * cos(lambda), radius_j * sin(lambda), 0});
    signed_case.bodies[1].velocity_mps = orbit_ecliptic_to_simulation((Vec3d){-speed_j * sin(lambda), speed_j * cos(lambda), 0});
    assert(fabs(lesson_resonant_angle_degrees(&signed_case) - 90) < 1e-9);
    assert(encounter.bodies[2].parent_id == BODY_ID_EARTH);
    double radius = vec3d_length(vec3d_sub(encounter.bodies[2].position_m, encounter.bodies[1].position_m));
    assert(radius > 40 * SOLAR_EARTH_RADIUS_M && radius < 41 * SOLAR_EARTH_RADIUS_M);
}

static void test_head_on_collision_conservation_and_reset(void)
{
    for (int mode = COLLISION_BOUNCE; mode <= COLLISION_MERGE; ++mode) {
        SimulationSession session = simulation_session_create();
        assert(simulation_session_start_configured_lesson(&session, LESSON_COLLISION, 1, PHYSICS_VERLET, .1, (CollisionMode)mode));
        assert(simulation_session_time_scale(&session) == 5);
        PhysicsDiagnostics before = physics_diagnostics(&session.system);
        session.paused = true;
        for (int i = 0; i < 200; ++i) simulation_session_single_step(&session);
        PhysicsDiagnostics after = physics_diagnostics(&session.system);
        assert(session.clock.collision_count == 1);
        assert(after.total_mass_kg == before.total_mass_kg);
        assert(vec3d_length(vec3d_sub(after.momentum_kg_mps, before.momentum_kg_mps)) < 1e-10);
        if (mode == COLLISION_BOUNCE) {
            assert(session.system.body_count == 2);
            assert(session.system.bodies[0].velocity_mps.x < 0);
            assert(fabs(after.kinetic_energy_j / before.kinetic_energy_j - 1) < 1e-9);
        } else {
            assert(session.system.body_count == 1 && session.selected_body_index == 0);
            assert(after.kinetic_energy_j < 1e-10);
            assert(fabs(session.system.bodies[0].radius_m - cbrt(2000)) < 1e-12);
            assert(session.clock.dissipated_energy_j > 999);
        }
        simulation_session_reset(&session);
        assert(session.system.body_count == 2 && session.clock.collision_count == 0);
        assert(!simulation_session_start_configured_lesson(&session, LESSON_COLLISION, 1, PHYSICS_VERLET, 15, (CollisionMode)mode));
        simulation_session_destroy(&session);
    }
}

/* Point-mass gravity has no surface: below these factors the analytic
 * two-body periapsis lies inside the parent plus subject radius (A54). */
static void test_lessons_refuse_speeds_whose_orbit_enters_the_parent(void)
{
    const struct { LessonPreset preset; double low, high, former_failure; } limits[] = {
        {LESSON_PHOBOS, 0.72, 0.74, 0.5},      /* 1,343 km periapsis vs 3,390 km Mars */
        {LESSON_EARTH_MOON, 0.20, 0.21, 0.15}, /* Earth + Moon radii */
        {LESSON_ECCENTRIC, 0.11, 0.12, 0.1},   /* Sun + Earth radii from 0.5 AU */
        {LESSON_ENCOUNTER, 0.28, 0.31, 0.25},  /* hyperbolic flyby, 4 Earth radii offset */
    };
    for (size_t k = 0; k < sizeof(limits) / sizeof(limits[0]); ++k) {
        double minimum = lesson_minimum_velocity_factor(limits[k].preset);
        assert(minimum >= limits[k].low && minimum <= limits[k].high);
        assert(fabs(minimum * 100 - round(minimum * 100)) < 1e-9); /* whole hundredths for UI steps */
        SolarSystem system;
        assert(!lesson_create(limits[k].preset, limits[k].former_failure, &system));
        assert(!lesson_create(limits[k].preset, minimum - 0.01, &system));
        assert(!lesson_configuration_valid(limits[k].preset, limits[k].former_failure, PHYSICS_VERLET, 15, COLLISION_NONE));
        assert(lesson_create(limits[k].preset, minimum, &system));
        assert(lesson_configuration_valid(limits[k].preset, minimum, PHYSICS_VERLET, 15, COLLISION_NONE));
        size_t subject = lesson_subject_index(limits[k].preset);
        int parent = solar_system_parent_index(&system, subject);
        assert(parent >= 0);
        const Body *body = &system.bodies[subject], *center = &system.bodies[parent];
        double mu = SOLAR_G * (center->mass_kg + (center->fixed ? 0 : body->mass_kg));
        double closest = orbit_closest_approach_m(vec3d_sub(body->position_m, center->position_m),
            vec3d_sub(body->velocity_mps, center->velocity_mps), mu);
        assert(closest >= center->radius_m + body->radius_m);
    }
    /* Lessons that never reach contact keep the general 0.1 floor; fixed
     * presets keep factor 1; the collision lesson models contact itself. */
    assert(lesson_minimum_velocity_factor(LESSON_CIRCULAR) == 0.1);
    assert(lesson_minimum_velocity_factor(LESSON_ESCAPE) == 0.1);
    assert(lesson_minimum_velocity_factor(LESSON_INCLINED) == 0.1);
    assert(lesson_minimum_velocity_factor(LESSON_RESONANCE) == 0.1);
    assert(lesson_minimum_velocity_factor(LESSON_COLLISION) == 0.1);
    assert(lesson_minimum_velocity_factor(LESSON_CORE) == 1.0);
    assert(lesson_minimum_velocity_factor(LESSON_BARYCENTRIC_CORE) == 1.0);

    /* Independent closed form for one case: from apoapsis r0 with tangential
     * speed v, the other apsis is r0 k / (2 - k) with k = v^2 r0 / mu. */
    double r0 = SOLAR_PHOBOS_PERIAREION_M, mu = SOLAR_G * (SOLAR_MARS_MASS_KG + SOLAR_PHOBOS_MASS_KG);
    double v = 0.5 * SOLAR_PHOBOS_PERIAREION_SPEED_MPS, kk = v * v * r0 / mu;
    double expected = r0 * kk / (2 - kk);
    assert(fabs(orbit_closest_approach_m((Vec3d){r0, 0, 0}, (Vec3d){0, 0, -v}, mu) / expected - 1) < 1e-12);
    assert(expected < 1.4e6 && expected > 1.3e6); /* the audit's 1,343 km */
    /* Pinned conic cases (r = 1e7 m; escape speed there is sqrt(2 mu / r)). */
    double r = 1e7, escape = sqrt(2 * mu / r), circular = sqrt(mu / r);
    assert(orbit_closest_approach_m((Vec3d){r, 0, 0}, (Vec3d){-1e3, 0, 0}, mu) == 0);           /* radial, falling in */
    assert(orbit_closest_approach_m((Vec3d){r, 0, 0}, (Vec3d){0.5 * escape, 0, 0}, mu) == 0);   /* radial, bound: falls back */
    assert(orbit_closest_approach_m((Vec3d){r, 0, 0}, (Vec3d){1e5, 0, 0}, mu) == r);            /* open, receding */
    assert(fabs(orbit_closest_approach_m((Vec3d){r, 0, 0}, (Vec3d){0, 0, -circular}, mu) / r - 1) < 1e-12); /* circular */
    assert(orbit_closest_approach_m(vec3d_zero(), (Vec3d){1, 0, 0}, mu) == 0);                 /* at the focus */
    /* Approaching hyperbola with impact parameter b: q = p/(1+e) from h = b v. */
    double v_in = 3 * escape, b = 2 * r, h = b * v_in;
    Vec3d start = {-10 * r, 0, b}, toward = {v_in, 0, 0};
    double energy = 0.5 * v_in * v_in - mu / vec3d_length(start);
    double e_hyp = sqrt(1 + 2 * energy * h * h / (mu * mu));
    assert(fabs(orbit_closest_approach_m(start, toward, mu) / (h * h / (mu * (1 + e_hyp))) - 1) < 1e-12);
    /* Near-parabolic, tangential at periapsis: the start itself is closest. */
    assert(fabs(orbit_closest_approach_m((Vec3d){r, 0, 0}, (Vec3d){0, 0, -escape * (1 - 1e-12)}, mu) / r - 1) < 1e-9);
    assert(fabs(orbit_closest_approach_m((Vec3d){r, 0, 0}, (Vec3d){0, 0, -escape * (1 + 1e-12)}, mu) / r - 1) < 1e-9);
}

static void test_contact_is_detected_along_each_step(void)
{
    SolarSystem system = {.body_count = 2};
    system.bodies[0] = body_create("A", BODY_KIND_PLANET, 1, 10, vec3d_zero(), vec3d_zero(), false);
    system.bodies[1] = body_create("B", BODY_KIND_ASTEROID, 1, 0, (Vec3d){-100, 1, 0}, vec3d_zero(), false);
    Vec3d before[2] = {system.bodies[0].position_m, system.bodies[1].position_m};
    /* The endpoints are 100 m apart on either side, but the straight path
     * between them passes 1 m from A's center: a 10 m sphere was crossed. */
    system.bodies[1].position_m = (Vec3d){100, 1, 0};
    assert(collision_contact_during_step(before, &system));
    system.bodies[1].position_m = (Vec3d){100, 20, 0};
    before[1] = (Vec3d){-100, 20, 0};
    assert(!collision_contact_during_step(before, &system));

    /* A session flags the first contact tick and keeps it until reset. */
    SimulationSession session = simulation_session_create();
    double minimum = lesson_minimum_velocity_factor(LESSON_PHOBOS);
    assert(simulation_session_start_lesson(&session, LESSON_PHOBOS, minimum, PHYSICS_VERLET, 15));
    assert(session.clock.monitor_contact && session.clock.contact_tick == 0);
    session.paused = true;
    /* Aim Phobos so one 15 s step carries it from one side of Mars to the
     * other: it crosses the centre mid-step, yet both sampled endpoints lie
     * outside the contact sphere, so only the swept test can notice. */
    Body *moon = &session.system.bodies[1];
    const Body *mars = &session.system.bodies[0];
    Vec3d across = vec3d_scale(vec3d_sub(mars->position_m, moon->position_m), 2.0 / 15.0);
    moon->velocity_mps = vec3d_add(mars->velocity_mps, across);
    simulation_session_single_step(&session);
    double contact = SOLAR_MARS_RADIUS_M + SOLAR_PHOBOS_RADIUS_M;
    assert(vec3d_length(vec3d_sub(session.system.bodies[1].position_m, session.system.bodies[0].position_m)) > contact);
    assert(session.clock.contact_tick == 1);
    simulation_session_single_step(&session);
    assert(session.clock.contact_tick == 1);
    simulation_session_reset(&session);
    assert(session.clock.contact_tick == 0 && session.clock.monitor_contact);
    assert(simulation_session_start_lesson(&session, LESSON_CORE, 1, PHYSICS_VERLET, 15));
    assert(!session.clock.monitor_contact);
    /* Catalog experiments (up to 25 bodies) are monitored too; the swept
     * check sizes its buffer to the full scene capacity. */
    assert(simulation_session_start_experiment(&session, "SOLAR_EXPERIMENT_V1 2461200.5\n"
        "20000004\tVesta\t2.148\t0.09\t7.14\t103.7\t151.4\t2461000.5\t0\t0\t2\t2\n"));
    assert(session.clock.monitor_contact && session.clock.contact_tick == 0);
    Body *vesta = &session.system.bodies[9];
    vesta->velocity_mps = vec3d_scale(vec3d_sub(session.system.bodies[0].position_m, vesta->position_m), 2.0 / 15.0);
    simulation_session_single_step(&session);
    assert(session.clock.contact_tick == 1);
    simulation_session_destroy(&session);
}

static double two_body_period_s(const SolarSystem *lesson)
{
    SimulationSession session = simulation_session_create();
    session.system = *lesson;
    BodyInspection body = simulation_session_inspect_body(&session, 1);
    simulation_session_destroy(&session);
    return body.orbital_period_s;
}

/* SPEC A96: DART slowed Dimorphos along its orbit; 0.985 of the pre-impact
 * speed shortens the two-body period by about half an hour (observed ~33 min). */
static void test_dart_lesson_reproduces_the_period_change(void)
{
    SolarSystem before, after;
    assert(lesson_create(LESSON_DART, 1, &before) && lesson_create(LESSON_DART, 0.985, &after));
    assert(before.body_count == 2 && before.bodies[0].id == BODY_ID_DIDYMOS && before.bodies[1].id == BODY_ID_DIMORPHOS);
    double pre = two_body_period_s(&before), post = two_body_period_s(&after);
    assert(fabs(pre / 44418.722 - 1) < 0.01);
    double minutes = (pre - post) / 60;
    assert(minutes > 28 && minutes < 36);
    /* Started at periapsis, so the analytic two-body reference applies. */
    Vec3d relative;
    assert(lesson_reference_position(&before, 1, 3600, &relative));
    /* The orbit is retrograde seen from ecliptic north (i ~ 171 deg). */
    Vec3d h = vec3d_cross(vec3d_sub(before.bodies[1].position_m, before.bodies[0].position_m),
        vec3d_sub(before.bodies[1].velocity_mps, before.bodies[0].velocity_mps));
    assert(h.y < 0);
}

/* SPEC A96: Charon is 12% of Pluto's mass, so the pair's barycenter (the
 * lesson origin) lies outside Pluto. */
static void test_pluto_charon_lesson_orbits_a_point_outside_pluto(void)
{
    SolarSystem pair;
    assert(lesson_create(LESSON_PLUTO_CHARON, 1, &pair));
    assert(pair.body_count == 2 && pair.bodies[0].id == BODY_ID_PLUTO && pair.bodies[1].id == BODY_ID_CHARON);
    assert(vec3d_length(pair.bodies[0].position_m) > SOLAR_PLUTO_RADIUS_M);
    Vec3d momentum = vec3d_add(vec3d_scale(pair.bodies[0].velocity_mps, pair.bodies[0].mass_kg),
        vec3d_scale(pair.bodies[1].velocity_mps, pair.bodies[1].mass_kg));
    assert(vec3d_length(momentum) < 1e-6 * pair.bodies[1].mass_kg);
    assert(fabs(two_body_period_s(&pair) / (6.387222 * SOLAR_DAY_SECONDS) - 1) < 0.002);
    Vec3d relative;
    assert(lesson_reference_position(&pair, 1, 86400, &relative));
}

static void test_new_lesson_metadata_and_bounds(void)
{
    assert(LESSON_DART == 19);
    assert(LESSON_J2_PRECESSION == 20 && LESSON_LAGRANGE == 21 && LESSON_TRANSFER == 22 &&
           LESSON_GR_PRECESSION == 23 && LESSON_COUNT == 24);
    const struct {
        LessonPreset preset;
        const char *name;
        size_t subject;
        double min_low, min_high;
        bool has_reference;
    } cases[] = {
        {LESSON_J2_PRECESSION, "j2-precession", 1, 0.88, 0.90, false},
        {LESSON_LAGRANGE, "lagrange", 2, 0.10, 0.10, false},
        {LESSON_TRANSFER, "transfer", 3, 0.10, 0.10, false},
        /* GR 1PN is enabled on SimulationClock (withheld in comparison.c);
         * the raw two-body SolarSystem itself is point-mass Sun + Mercury. */
        {LESSON_GR_PRECESSION, "gr-precession", 1, 0.15, 0.17, true},
    };
    for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); ++i) {
        LessonPreset p = cases[i].preset;
        assert(strcmp(lesson_name(p), cases[i].name) == 0);
        assert(!lesson_is_scene(p));
        assert(!lesson_starts_at_epoch(p));
        assert(lesson_monitors_contact(p));
        assert(lesson_default_step(p) == 15.0);
        assert(lesson_subject_index(p) == cases[i].subject);
        double minimum = lesson_minimum_velocity_factor(p);
        assert(minimum >= cases[i].min_low && minimum <= cases[i].min_high);
        SolarSystem system;
        assert(lesson_create(p, 1.0, &system));
        Vec3d relative;
        assert(lesson_reference_position(&system, cases[i].subject, 3600.0, &relative) == cases[i].has_reference);
        if (minimum > 0.1) assert(!lesson_create(p, minimum - 0.01, &system));
    }
}

static void test_j2_precession_lesson_matches_secular_nodal_rate(void)
{
    SimulationSession session = simulation_session_create();
    assert(simulation_session_start_lesson(&session, LESSON_J2_PRECESSION, 1.0, PHYSICS_VERLET, 15.0));
    assert(!session.clock.relativistic_1pn);
    const Body *earth = &session.system.bodies[0];
    assert(earth->id == BODY_ID_EARTH && earth->j2 == SOLAR_EARTH_J2 && earth->j2_radius_m == SOLAR_EARTH_J2_RADIUS_M);
    assert(earth->pole.x == 0.0 && earth->pole.y == 1.0 && earth->pole.z == 0.0);

    const double a = 1.5 * SOLAR_EARTH_RADIUS_M, e = 0.05, inc = TEST_PI / 4.0;
    const double mu = SOLAR_G * SOLAR_EARTH_MASS_KG;
    const double p = a * (1.0 - e * e), n = sqrt(mu / (a * a * a));
    const double expected = -1.5 * n * SOLAR_EARTH_J2 * (SOLAR_EARTH_J2_RADIUS_M / p) * (SOLAR_EARTH_J2_RADIUS_M / p) * cos(inc);

    const int days = 20;
    double first = 0.0, previous = 0.0, unwrapped = 0.0;
    for (int day = 0; day <= days; ++day) {
        Vec3d r = vec3d_sub(session.system.bodies[1].position_m, session.system.bodies[0].position_m);
        Vec3d v = vec3d_sub(session.system.bodies[1].velocity_mps, session.system.bodies[0].velocity_mps);
        Vec3d h = vec3d_cross(r, v);
        Vec3d node = vec3d_cross((Vec3d){0, 1, 0}, h);
        double angle = atan2(-node.z, node.x);
        if (day == 0) first = previous = unwrapped = angle;
        else {
            unwrapped += atan2(sin(angle - previous), cos(angle - previous));
            previous = angle;
        }
        for (int i = 0; i < 5760 && day < days; ++i) simulation_session_advance_tick(&session, false);
    }
    double measured = (unwrapped - first) / (days * SOLAR_DAY_SECONDS);
    assert(measured < 0.0 && fabs(measured / expected - 1.0) < 0.01);
    assert(session.clock.contact_tick == 0);
    simulation_session_destroy(&session);
}

static void test_lagrange_l4_trojan_librates_around_l4(void)
{
    SimulationSession session = simulation_session_create();
    assert(simulation_session_start_lesson(&session, LESSON_LAGRANGE, 1.0, PHYSICS_YOSHIDA4, 3600.0));
    assert(session.system.body_count == 3 && session.system.bodies[2].mass_kg == 0.0);
    PhysicsDiagnostics diag = physics_diagnostics(&session.system);
    assert(diag.isolated && vec3d_length(diag.center_of_mass_m) < 1e-4);
    assert(vec3d_length(diag.momentum_kg_mps) < 1e-9 * SOLAR_JUPITER_MASS_KG * 13000.0);
    assert(isnan(lesson_resonant_angle_degrees(&session.system)));

    /* Run 100 years (at dt = 3600 s with Yoshida4) and verify tadpole libration around L4 (+60 deg). */
    double min_deg = 1e9, max_deg = -1e9, min_r = 1e30, max_r = 0.0;
    const double rad2deg = 180.0 / acos(-1.0);
    const int total_steps = 100 * 365 * 24;
    for (int step = 0; step <= total_steps; ++step) {
        if (step % 240 == 0) {
            Vec3d sj = vec3d_sub(session.system.bodies[1].position_m, session.system.bodies[0].position_m);
            Vec3d st = vec3d_sub(session.system.bodies[2].position_m, session.system.bodies[0].position_m);
            double th_j = atan2(-sj.z, sj.x), th_t = atan2(-st.z, st.x);
            double rel_deg = atan2(sin(th_t - th_j), cos(th_t - th_j)) * rad2deg;
            if (step == 0) assert(fabs(rel_deg - 65.0) < 1e-9);
            if (rel_deg < min_deg) min_deg = rel_deg;
            if (rel_deg > max_deg) max_deg = rel_deg;
            double r_ratio = vec3d_length(st) / SOLAR_JUPITER_SEMI_MAJOR_AXIS_M;
            if (r_ratio < min_r) min_r = r_ratio;
            if (r_ratio > max_r) max_r = r_ratio;
        }
        if (step < total_steps) simulation_session_advance_tick(&session, false);
    }
    assert(min_deg > 50.0 && min_deg < 58.0);
    assert(max_deg > 62.0 && max_deg < 70.0);
    assert(min_r > 0.99 && max_r < 1.01);
    assert(session.clock.contact_tick == 0);
    simulation_session_destroy(&session);
}

static double run_transfer_min_mars_distance(double velocity_factor, uint64_t *contact_tick)
{
    SimulationSession session = simulation_session_create();
    const double dt = 900.0;
    assert(simulation_session_start_lesson(&session, LESSON_TRANSFER, velocity_factor, PHYSICS_VERLET, dt));
    assert(session.system.body_count == 4);
    double a_t = 0.5 * (SOLAR_AU_METERS + SOLAR_MARS_SEMI_MAJOR_AXIS_M);
    double t_h = acos(-1.0) * sqrt(a_t * a_t * a_t / (SOLAR_G * SOLAR_SUN_MASS_KG));
    int steps = (int)llround(1.05 * t_h / dt);
    double min_mars = 1e30;
    for (int s = 0; s < steps; ++s) {
        simulation_session_advance_tick(&session, false);
        double d = vec3d_length(vec3d_sub(session.system.bodies[3].position_m, session.system.bodies[2].position_m));
        if (d < min_mars) min_mars = d;
    }
    *contact_tick = session.clock.contact_tick;
    simulation_session_destroy(&session);
    return min_mars;
}

static void test_transfer_lesson_hits_mars_at_hohmann_speed_and_misses_otherwise(void)
{
    uint64_t contact_ideal = 1, contact_slow = 1, contact_fast = 1;
    double hit = run_transfer_min_mars_distance(1.0, &contact_ideal);
    double slow = run_transfer_min_mars_distance(0.95, &contact_slow);
    double fast = run_transfer_min_mars_distance(1.05, &contact_fast);
    assert(contact_ideal == 0 && contact_slow == 0 && contact_fast == 0);
    assert(hit < 0.005 * SOLAR_MARS_SEMI_MAJOR_AXIS_M);
    assert(slow > 0.20 * SOLAR_MARS_SEMI_MAJOR_AXIS_M);
    assert(fast > 0.05 * SOLAR_MARS_SEMI_MAJOR_AXIS_M);
}

static double measure_mercury_precession_arcsec_per_century(bool with_1pn)
{
    SimulationSession session = simulation_session_create();
    const double dt = 300.0;
    assert(simulation_session_start_lesson(&session, LESSON_GR_PRECESSION, 1.0, PHYSICS_YOSHIDA4, dt));
    assert(session.clock.relativistic_1pn);
    if (!with_1pn) {
        session.clock.relativistic_1pn = false;
        physics_compute_accelerations(session.system.bodies, session.system.body_count);
    }
    const double mu = SOLAR_G * SOLAR_SUN_MASS_KG;
    const double a = SOLAR_MERCURY_SEMI_MAJOR_AXIS_M;
    const double period = 2.0 * acos(-1.0) * sqrt(a * a * a / mu);
    const int orbits = 40;
    const int steps = (int)llround(orbits * period / dt);
    for (int s = 0; s < steps; ++s) simulation_session_advance_tick(&session, false);
    const Body *merc = &session.system.bodies[1];
    Vec3d r = merc->position_m, v = merc->velocity_mps;
    Vec3d h = vec3d_cross(r, v);
    Vec3d evec = vec3d_sub(vec3d_scale(vec3d_cross(v, h), 1.0 / mu), vec3d_scale(r, 1.0 / vec3d_length(r)));
    double omega = atan2(-evec.z, evec.x);
    double century_seconds = 100.0 * 365.25 * SOLAR_DAY_SECONDS;
    double arcsec_per_rad = 180.0 / acos(-1.0) * 3600.0;
    double rate = omega * (century_seconds / session.system.elapsed_seconds) * arcsec_per_rad;
    simulation_session_destroy(&session);
    return rate;
}

static void test_gr_precession_lesson_matches_schwarzschild_rate(void)
{
    const double c = 299792458.0;
    const double mu = SOLAR_G * SOLAR_SUN_MASS_KG;
    const double a = SOLAR_MERCURY_SEMI_MAJOR_AXIS_M, e = SOLAR_MERCURY_ECCENTRICITY;
    const double period = 2.0 * acos(-1.0) * sqrt(a * a * a / mu);
    const double century_seconds = 100.0 * 365.25 * SOLAR_DAY_SECONDS;
    const double arcsec_per_rad = 180.0 / acos(-1.0) * 3600.0;
    const double theory = (6.0 * acos(-1.0) * mu / (c * c * a * (1.0 - e * e))) * (century_seconds / period) * arcsec_per_rad;

    double rate_1pn = measure_mercury_precession_arcsec_per_century(true);
    double rate_newton = measure_mercury_precession_arcsec_per_century(false);
    assert(fabs(theory - 42.98) < 0.02);
    assert(fabs(rate_1pn - theory) < 0.05);
    assert(fabs(rate_newton) < 0.01);
}

static void test_collisions_unequal_mass_zero_distance_and_moving_frame(void)
{
    /* Unequal-mass elastic bounce conserves momentum, COM, and kinetic energy. */
    SolarSystem bounce = {.body_count = 2};
    bounce.bodies[0] = body_create("A", BODY_KIND_ASTEROID, 10.0, 5.0, (Vec3d){-4.0, 0.0, 0.0}, (Vec3d){12.0, 0.0, 0.0}, false);
    bounce.bodies[1] = body_create("B", BODY_KIND_ASTEROID, 30.0, 5.0, (Vec3d){4.0, 0.0, 0.0}, (Vec3d){-4.0, 0.0, 0.0}, false);
    PhysicsDiagnostics before_b = physics_diagnostics(&bounce);
    double loss = 99.0;
    assert(collision_resolve_pair(&bounce, COLLISION_BOUNCE, &loss));
    ASSERT_CLOSE(loss, 0.0, 0.0);
    PhysicsDiagnostics after_b = physics_diagnostics(&bounce);
    ASSERT_VEC3_CLOSE(after_b.momentum_kg_mps, before_b.momentum_kg_mps, 1e-12);
    ASSERT_VEC3_CLOSE(after_b.center_of_mass_m, before_b.center_of_mass_m, 1e-12);
    ASSERT_REL_CLOSE(after_b.kinetic_energy_j, before_b.kinetic_energy_j, 1e-12);
    ASSERT_CLOSE(vec3d_length(vec3d_sub(bounce.bodies[1].position_m, bounce.bodies[0].position_m)), 10.0, 1e-12);
    /* Already receding pair must not collide again. */
    assert(!collision_resolve_pair(&bounce, COLLISION_BOUNCE, &loss));

    /* Unequal-mass merge in a fast-moving inertial frame (+1e7 m/s boost):
     * reduced-mass loss stays Galilean-invariant with zero cancellation. */
    const double m_a = 10.0, m_b = 30.0, r_a = 3.0, r_b = 5.0;
    const Vec3d boost = {1e7, -2e7, 5e6};
    SolarSystem merge = {.body_count = 2};
    merge.bodies[0] = body_create("A", BODY_KIND_ASTEROID, m_a, r_a, (Vec3d){-2.0, 0.0, 0.0},
        vec3d_add(boost, (Vec3d){6.0, 0.0, 0.0}), false);
    merge.bodies[1] = body_create("B", BODY_KIND_ASTEROID, m_b, r_b, (Vec3d){2.0, 0.0, 0.0},
        vec3d_add(boost, (Vec3d){-2.0, 0.0, 0.0}), false);
    double expected_loss = 0.5 * (m_a * m_b / (m_a + m_b)) * 64.0;
    assert(collision_resolve_pair(&merge, COLLISION_MERGE, &loss));
    assert(merge.body_count == 1);
    ASSERT_REL_CLOSE(loss, expected_loss, 1e-14);
    ASSERT_CLOSE(merge.bodies[0].radius_m, cbrt(r_a * r_a * r_a + r_b * r_b * r_b), 1e-12);
    ASSERT_VEC3_CLOSE(merge.bodies[0].velocity_mps, boost, 1e-9);

    /* Exact overlap (distance == 0): merge succeeds (even with kinetic_loss_j == NULL);
     * bounce succeeds using relative-velocity fallback normal and rejects zero rel_v. */
    SolarSystem overlap = {.body_count = 2};
    overlap.bodies[0] = body_create("A", BODY_KIND_ASTEROID, 10.0, 5.0, vec3d_zero(), (Vec3d){10.0, 0.0, 0.0}, false);
    overlap.bodies[1] = body_create("B", BODY_KIND_ASTEROID, 10.0, 5.0, vec3d_zero(), (Vec3d){-10.0, 0.0, 0.0}, false);
    SolarSystem overlap_b = overlap;
    assert(collision_resolve_pair(&overlap, COLLISION_MERGE, NULL));
    assert(overlap.body_count == 1);
    assert(collision_resolve_pair(&overlap_b, COLLISION_BOUNCE, &loss));
    assert(overlap_b.bodies[0].velocity_mps.x < 0.0 && overlap_b.bodies[1].velocity_mps.x > 0.0);
    overlap_b.bodies[0].position_m = overlap_b.bodies[1].position_m = vec3d_zero();
    overlap_b.bodies[0].velocity_mps = overlap_b.bodies[1].velocity_mps = vec3d_zero();
    assert(!collision_resolve_pair(&overlap_b, COLLISION_BOUNCE, &loss));
    assert(!collision_resolve_pair(NULL, COLLISION_MERGE, &loss));

    /* Unknown-radius body counts as a point even if radius_m is nonzero. */
    SolarSystem unknown_rad = {.body_count = 2};
    unknown_rad.bodies[0] = body_create("A", BODY_KIND_ASTEROID, 10.0, 50.0, vec3d_zero(), vec3d_zero(), false);
    unknown_rad.bodies[1] = body_create("B", BODY_KIND_ASTEROID, 10.0, 50.0, (Vec3d){-100.0, 10.0, 0.0}, vec3d_zero(), false);
    unknown_rad.bodies[0].radius_quality = PHYSICAL_UNKNOWN;
    unknown_rad.bodies[1].radius_quality = PHYSICAL_UNKNOWN;
    Vec3d before_pos[2] = {unknown_rad.bodies[0].position_m, unknown_rad.bodies[1].position_m};
    unknown_rad.bodies[1].position_m = (Vec3d){100.0, 10.0, 0.0};
    assert(!collision_contact_during_step(before_pos, &unknown_rad));
    assert(!collision_contact_during_step(NULL, &unknown_rad));
    assert(!collision_contact_during_step(before_pos, NULL));
}

static void test_diagnostics_nan_sort_bounds_and_reference_edge_cases(void)
{
    /* NULL and out-of-bounds guards in diagnostics. */
    ForceContribution out[4];
    assert(physics_force_breakdown(NULL, 0, out, 4) == 0);
    SolarSystem core = solar_system_create_current();
    assert(physics_force_breakdown(&core, core.body_count, out, 4) == 0);
    assert(physics_force_breakdown(&core, 3, NULL, 4) == 0);
    assert(physics_force_breakdown(&core, 3, out, 0) == 0);
    /* Capacity truncation and oblate-primary J2 reaction (Earth index 3). */
    assert(physics_force_breakdown(&core, 3, out, 2) == 2);
    assert(out[0].magnitude_mps2 >= out[1].magnitude_mps2);
    /* Oversized body_count is rejected safely. */
    SolarSystem bad_count = core;
    bad_count.body_count = SOLAR_SYSTEM_BODY_CAPACITY + 1;
    assert(physics_force_breakdown(&bad_count, 0, out, 4) == 0);
    assert(physics_diagnostics(&bad_count).total_mass_kg == 0.0);
    assert(physics_diagnostics(NULL).total_mass_kg == 0.0);

    /* NaN magnitude in force breakdown sorts deterministically last (no qsort UB). */
    SolarSystem nan_sys = core;
    nan_sys.bodies[1].position_m.x = NAN;
    ForceContribution all[SOLAR_SYSTEM_BODY_CAPACITY];
    size_t n = physics_force_breakdown(&nan_sys, 3, all, SOLAR_SYSTEM_BODY_CAPACITY);
    assert(n > 2);
    assert(isnan(all[n - 1].magnitude_mps2));
    for (size_t i = 0; i + 2 < n; ++i) {
        assert(isfinite(all[i].magnitude_mps2));
        assert(all[i].magnitude_mps2 >= all[i + 1].magnitude_mps2);
    }

    /* lesson_reference_position edge cases: apoapsis start (ratio < 1), escape,
     * non-apsis rejection, zero velocity/distance/mass, oblate primary/body, NULL. */
    SolarSystem ell;
    assert(lesson_create(LESSON_CIRCULAR, 0.8, &ell));
    Vec3d ref;
    assert(lesson_reference_position(&ell, 1, 86400.0, &ref));
    assert(isfinite(ref.x) && isfinite(ref.y) && isfinite(ref.z));

    SolarSystem esc;
    assert(lesson_create(LESSON_ESCAPE, 1.2, &esc));
    assert(lesson_reference_position(&esc, 1, 86400.0, &ref));
    assert(vec3d_length(ref) > SOLAR_AU_METERS);

    SolarSystem non_apsis = ell;
    non_apsis.bodies[1].velocity_mps.x += 1000.0;
    assert(!lesson_reference_position(&non_apsis, 1, 3600.0, &ref));

    SolarSystem zero_v = ell;
    zero_v.bodies[1].velocity_mps = vec3d_zero();
    assert(!lesson_reference_position(&zero_v, 1, 3600.0, &ref));

    SolarSystem zero_d = ell;
    zero_d.bodies[1].position_m = zero_d.bodies[0].position_m;
    assert(!lesson_reference_position(&zero_d, 1, 3600.0, &ref));

    SolarSystem zero_m = ell;
    zero_m.bodies[0].mass_kg = 0.0;
    assert(!lesson_reference_position(&zero_m, 1, 3600.0, &ref));

    SolarSystem oblate_body = ell;
    oblate_body.bodies[1].j2 = 0.001;
    assert(!lesson_reference_position(&oblate_body, 1, 3600.0, &ref));

    assert(!lesson_reference_position(NULL, 1, 3600.0, &ref));
    assert(!lesson_reference_position(&ell, 1, 3600.0, NULL));
    assert(!lesson_reference_position(&ell, 1, NAN, &ref));

    /* lesson_resonant_angle_degrees guards NULL, zero mass, and zero distance. */
    assert(isnan(lesson_resonant_angle_degrees(NULL)));
    SolarSystem res;
    assert(lesson_create(LESSON_RESONANCE, 1.0, &res));
    SolarSystem res_bad = res;
    res_bad.bodies[0].mass_kg = 0.0;
    assert(isnan(lesson_resonant_angle_degrees(&res_bad)));
    res_bad = res;
    res_bad.bodies[2].position_m = res_bad.bodies[0].position_m;
    assert(isnan(lesson_resonant_angle_degrees(&res_bad)));

    /* LESSON_GR_PRECESSION with Verlet + relativistic_1pn lifecycle on lesson switch. */
    SimulationSession sess = simulation_session_create();
    assert(simulation_session_start_lesson(&sess, LESSON_GR_PRECESSION, 1.0, PHYSICS_VERLET, 300.0));
    assert(sess.clock.relativistic_1pn);
    simulation_session_advance_tick(&sess, false);
    simulation_session_reset(&sess);
    assert(sess.clock.relativistic_1pn);
    assert(simulation_session_start_lesson(&sess, LESSON_CIRCULAR, 1.0, PHYSICS_VERLET, 300.0));
    assert(!sess.clock.relativistic_1pn);
    simulation_session_destroy(&sess);
}

int main(void)
{
    test_lessons_refuse_speeds_whose_orbit_enters_the_parent();
    test_dart_lesson_reproduces_the_period_change();
    test_pluto_charon_lesson_orbits_a_point_outside_pluto();
    test_contact_is_detected_along_each_step();
    test_barycentric_translation_and_force_decomposition();
    test_resonance_and_encounter_states_are_explicit_experiments();
    test_head_on_collision_conservation_and_reset();
    test_collisions_unequal_mass_zero_distance_and_moving_frame();
    test_diagnostics_nan_sort_bounds_and_reference_edge_cases();
    test_new_lesson_metadata_and_bounds();
    test_j2_precession_lesson_matches_secular_nodal_rate();
    test_lagrange_l4_trojan_librates_around_l4();
    test_transfer_lesson_hits_mars_at_hohmann_speed_and_misses_otherwise();
    test_gr_precession_lesson_matches_schwarzschild_rate();
    puts("test_advanced_lessons passed");
    return 0;
}
