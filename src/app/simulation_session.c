#include "simulation_session.h"

#include <ctype.h>
#include <math.h>
#include <stdio.h>
#include <string.h>

#include "../sim/constants.h"

static void run_until_end(SimulationSession *session);

SimulationSession simulation_session_create(void)
{
    SimulationSession session = {.trails = body_trails_create(), .speed_preset = 1, .velocity_factor = 1.0,
        .run_return_speed = -1};
    session.initial_system = solar_system_create_current();
    simulation_session_reset(&session);
    return session;
}

void simulation_session_destroy(SimulationSession *session)
{
    body_trails_destroy(&session->trails);
}

void simulation_session_reset(SimulationSession *session)
{
    /* Reset the physical experiment, retaining the observer's control settings. */
    body_trails_destroy(&session->trails);
    session->system = session->initial_system;
    session->clock = (SimulationClock){.step_seconds = simulation_clock_step_seconds(&session->clock),
        .integrator = session->clock.integrator, .collision_mode = session->clock.collision_mode,
        .monitor_contact = lesson_monitors_contact(session->lesson),
        .relativistic_1pn = session->lesson == LESSON_GR_PRECESSION};
    /* Lesson steps need not divide 300 seconds. Align the initial cadence to
     * whole ticks, so later compaction doubles both actual and reported spacing.
     * Subtract a small epsilon before ceil so binary64 ratios like 300 / 0.3 do
     * not overshoot by one tick. */
    session->trails.sample_interval_seconds = fmax(1.0,
        ceil(SOLAR_TRAIL_INITIAL_INTERVAL_SECONDS / session->clock.step_seconds - 1e-9))
        * session->clock.step_seconds;
    if (session->lesson == LESSON_COLLISION) session->trails.sample_interval_seconds = session->clock.step_seconds;
    physics_compute_accelerations(session->system.bodies, session->system.body_count);
    if (session->clock.relativistic_1pn) physics_add_1pn_schwarzschild(session->system.bodies, session->system.body_count);
    PhysicsDiagnostics initial = physics_diagnostics(&session->system);
    session->initial_energy_j = initial.total_energy_j;
    session->energy_scale_j = initial.kinetic_energy_j + fabs(initial.potential_energy_j);
    session->achieved_time_scale = 0;
    run_until_end(session);
    session->rate_real_seconds = 0;
    session->rate_sim_seconds = 0;
    body_trails_record_system(&session->trails, &session->system);
}

bool simulation_session_start_lesson(SimulationSession *session, LessonPreset lesson, double velocity_factor,
    PhysicsIntegrator integrator, double step_seconds)
{
    return simulation_session_start_configured_lesson(session, lesson, velocity_factor, integrator, step_seconds,
        lesson == LESSON_COLLISION ? COLLISION_BOUNCE : COLLISION_NONE);
}

bool lesson_configuration_valid(LessonPreset lesson, double velocity_factor, PhysicsIntegrator integrator,
    double step_seconds, CollisionMode collision_mode)
{
    if (lesson < 0 || lesson >= LESSON_COUNT) return false;
    /* The lower factor bound is lesson-specific: slower starts would carry the
     * subject's orbit through its parent. Core and barycentric-core report a
     * minimum of 1 and must keep their sourced speeds unchanged. */
    bool fixed_speed = lesson_is_scene(lesson) || lesson == LESSON_BARYCENTRIC_CORE;
    double maximum_factor = fixed_speed ? 1.0 : 2.0;
    if (!isfinite(velocity_factor) || !(velocity_factor >= lesson_minimum_velocity_factor(lesson)) ||
        velocity_factor > maximum_factor) return false;
    if (!isfinite(step_seconds) || step_seconds < .01 || step_seconds > 3600) return false;
    if (integrator != PHYSICS_VERLET && integrator != PHYSICS_EULER && integrator != PHYSICS_YOSHIDA4) return false;
    bool core_policy = integrator == PHYSICS_VERLET && step_seconds == SOLAR_APP_MAX_PHYSICS_STEP_SECONDS;
    /* The main and family scenes always run the 15-second Verlet policy. */
    if (lesson_is_scene(lesson) && !core_policy) return false;
    if (lesson != LESSON_COLLISION) return collision_mode == COLLISION_NONE;
    /* At the largest allowed speed, a .25 s drift is only 10 m: smaller than
     * the 20 m contact separation. These head-on spheres cannot tunnel. */
    return step_seconds <= .25 && (collision_mode == COLLISION_BOUNCE || collision_mode == COLLISION_MERGE);
}

bool simulation_session_start_configured_lesson(SimulationSession *session, LessonPreset lesson, double velocity_factor,
    PhysicsIntegrator integrator, double step_seconds, CollisionMode collision_mode)
{
    if (!lesson_configuration_valid(lesson, velocity_factor, integrator, step_seconds, collision_mode)) return false;
    SolarSystem initial;
    if (!lesson_create(lesson, velocity_factor, &initial)) return false;
    session->initial_system = initial;
    session->catalog_experiment = false;
    session->lesson = lesson;
    session->velocity_factor = velocity_factor;
    session->selected_body_index = lesson_subject_index(lesson);
    session->clock.step_seconds = step_seconds;
    session->clock.integrator = integrator;
    session->clock.collision_mode = collision_mode;
    simulation_session_reset(session);
    return true;
}

void simulation_session_set_background(SimulationSession *session, bool hidden)
{
    if (session->background && !hidden) session->discard_resumed_frame = true;
    session->background = hidden;
}

double simulation_session_energy_change(const SimulationSession *session, const PhysicsDiagnostics *diagnostics)
{
    /* K0 + |U0| stays well-conditioned at the escape threshold where E0 is zero. */
    return session->energy_scale_j > 0 ? (diagnostics->total_energy_j - session->initial_energy_j) / session->energy_scale_j : 0;
}

bool simulation_session_start_experiment(SimulationSession *session, const char *text)
{
    if (!session || !text) return false;
    SolarSystem trial;
    char names[SOLAR_EXPERIMENT_CAPACITY][SOLAR_EXPERIMENT_NAME_BYTES];
    if (!experiment_parse(text, &trial, names)) return false;
    /* Commit only after every row succeeds. Names belong to the session, not
     * the temporary parser or the browser's short-lived UTF-8 input buffer. */
    for (size_t i = 9; i < trial.body_count; ++i) {
        snprintf(session->imported_names[i-9], sizeof(session->imported_names[i-9]), "%s", names[i-9]);
        trial.bodies[i].name = session->imported_names[i-9];
    }
    session->initial_system = trial;
    session->catalog_experiment = true;
    session->lesson = LESSON_CATALOG;
    session->velocity_factor = 1.0;
    session->clock = (SimulationClock){.step_seconds = SOLAR_APP_MAX_PHYSICS_STEP_SECONDS};
    session->selected_body_index = 9;
    simulation_session_reset(session);
    return true;
}

void simulation_session_demo(SimulationSession *session)
{
    simulation_session_start_lesson(session, LESSON_CORE, 1, PHYSICS_VERLET, SOLAR_APP_MAX_PHYSICS_STEP_SECONDS);
}

double simulation_session_time_scale(const SimulationSession *session)
{
    const double contact_rates[SOLAR_SPEED_PRESET_COUNT] = {1, 5, 10, 25, 50};
    if (session->lesson == LESSON_COLLISION) return contact_rates[session->speed_preset];
    const double rates[SOLAR_SPEED_PRESET_COUNT] = {3600.0, SOLAR_DAY_SECONDS, 5.0 * SOLAR_DAY_SECONDS,
        10.0 * SOLAR_DAY_SECONDS, 15.0 * SOLAR_DAY_SECONDS};
    return rates[session->speed_preset];
}

/* Ends a run (A153): no target, and the speed it found comes back, so Resume
 * does not continue at the run's top speed. */
static void run_until_end(SimulationSession *session)
{
    session->run_until_seconds = -1;
    if (session->run_return_speed >= 0) session->speed_preset = session->run_return_speed;
    session->run_return_speed = -1;
}

void simulation_session_update(SimulationSession *session, double real_seconds)
{
    if (session->background) return;
    /* A stalled frame is treated like the first frame after a hidden tab: it
     * contains wall time nobody watched, so it neither advances physics nor
     * counts toward the achieved-speed measurement. */
    if (session->discard_resumed_frame || simulation_frame_is_stall(real_seconds)) {
        session->discard_resumed_frame = false;
        return;
    }
    if (session->paused && session->run_until_seconds >= 0) run_until_end(session); /* pausing cancels a run */
    if (!session->paused) {
        double before = session->system.elapsed_seconds;
        double advance = real_seconds * simulation_session_time_scale(session);
        if (session->run_until_seconds >= 0) {
            /* Queue at most the time left before the target, counting what
             * the clock already holds, so no tick lands past it. Once less
             * than one tick remains, the run pauses within a tick of it. */
            double step = simulation_clock_step_seconds(&session->clock);
            double left = session->run_until_seconds - session->system.elapsed_seconds;
            double remaining = left - session->clock.pending_seconds;
            if (left < step) {
                session->clock.pending_seconds = 0.0;
                session->paused = true;
                run_until_end(session);
                return;
            }
            if (remaining < 0) {
                /* A slow frame left more queued time than the run has left
                 * (the per-update step cap): keep only the part before the
                 * target. The run stops there, so nothing it shows is skipped. */
                session->clock.pending_seconds = left;
                remaining = 0;
            }
            if (advance > remaining) advance = remaining;
        }
        solar_app_step_system_with_trails(&session->system, &session->trails, &session->clock,
            advance, SOLAR_APP_MAX_STEPS_PER_UPDATE);
        if (session->selected_body_index >= session->system.body_count) session->selected_body_index = 0;
        session->rate_sim_seconds += session->system.elapsed_seconds - before;
        session->rate_real_seconds += real_seconds;
        if (session->rate_real_seconds >= 0.5) {
            session->achieved_time_scale = session->rate_sim_seconds / session->rate_real_seconds;
            session->rate_real_seconds = 0;
            session->rate_sim_seconds = 0;
        }
        if (session->run_until_seconds >= 0) {
            double left = session->run_until_seconds - session->system.elapsed_seconds;
            if (left < simulation_clock_step_seconds(&session->clock)) {
                /* Zero leftover sub-step remainder and pause immediately on the
                 * arrival frame so callers do not see a 1-frame stale run. */
                session->clock.pending_seconds = 0.0;
                session->paused = true;
                run_until_end(session);
            }
        }
    }
}

void simulation_session_set_paused(SimulationSession *session, bool paused)
{
    session->paused = paused;
    if (paused && session->run_until_seconds >= 0) run_until_end(session);
}

void simulation_session_run_until(SimulationSession *session, double target_seconds)
{
    if (!isfinite(target_seconds) || !(target_seconds > session->system.elapsed_seconds)) {
        session->paused = true;
        run_until_end(session);
        return;
    }
    /* A run started mid-run keeps the speed the first one found. */
    if (session->run_return_speed < 0) session->run_return_speed = session->speed_preset;
    session->speed_preset = SOLAR_SPEED_PRESET_COUNT - 1;
    session->run_until_seconds = target_seconds;
    session->paused = false;
}

void simulation_session_single_step(SimulationSession *session)
{
    if (session->paused) {
        /* A manual step leaves the fractional playback remainder untouched. */
        physics_compute_accelerations(session->system.bodies, session->system.body_count);
        if (session->clock.relativistic_1pn) physics_add_1pn_schwarzschild(session->system.bodies, session->system.body_count);
        simulation_session_advance_tick(session, true);
    }
}

void simulation_session_advance_tick(SimulationSession *session, bool record_history)
{
    simulation_clock_tick(&session->system, record_history ? &session->trails : NULL, &session->clock);
    if (session->selected_body_index >= session->system.body_count) session->selected_body_index = 0;
}

void simulation_session_set_speed(SimulationSession *session, int preset)
{
    if (preset >= 0 && preset < SOLAR_SPEED_PRESET_COUNT) {
        session->speed_preset = preset;
        /* A manual speed change overrides any saved pre-run speed. */
        session->run_return_speed = -1;
    }
}

void simulation_session_select_body(SimulationSession *session, int index)
{
    if (index >= 0 && (size_t)index < session->system.body_count) session->selected_body_index = (size_t)index;
}

static bool contains_query(const char *name, const char *query)
{
    for (; *name; ++name) {
        size_t i = 0;
        while (query[i] && name[i] && tolower((unsigned char)query[i]) == tolower((unsigned char)name[i])) ++i;
        if (!query[i]) return true;
    }
    return false;
}

int simulation_session_find_body(const SimulationSession *session, const char *query, size_t start)
{
    for (size_t offset = 0; offset < session->system.body_count; ++offset) {
        size_t index = (start + offset) % session->system.body_count;
        const Body *body = &session->system.bodies[index];
        if (contains_query(body->name, query) || (body->group && contains_query(body->group, query))) return (int)index;
    }
    return -1;
}

bool simulation_session_state_is_finite(const SimulationSession *session)
{
    for (size_t i = 0; i < session->system.body_count; ++i) {
        const Body *body = &session->system.bodies[i];
        /* A length is finite only if every component is, so one test per vector. */
        if (!isfinite(vec3d_length(body->position_m)) || !isfinite(vec3d_length(body->velocity_mps))) return false;
    }
    return true;
}

bool simulation_session_is_dated(const SimulationSession *session)
{
    return session->catalog_experiment || lesson_starts_at_epoch(session->lesson);
}

BodyInspection simulation_session_inspect(const SimulationSession *session)
{
    return simulation_session_inspect_body(session, session->selected_body_index);
}

BodyInspection simulation_session_inspect_body(const SimulationSession *session, size_t index)
{
    const Body *body = &session->system.bodies[index];
    int parent_index = solar_system_parent_index(&session->system, index);
    BodyInspection result = {.name = body->name, .parent_name = "None", .has_parent = parent_index >= 0,
        .mass_kg = body->mass_kg, .radius_m = body->radius_m, .orbital_period_s = NAN, .earth_distance_m = NAN,
        .angular_diameter_arcsec = NAN, .elongation_deg = NAN, .illuminated_fraction = NAN,
        .mass_quality = body->mass_quality, .radius_quality = body->radius_quality};
    const double degrees = 180.0 / acos(-1.0);
    for (size_t i = 0; i < session->system.body_count; ++i) {
        if (session->system.bodies[i].id != BODY_ID_EARTH || i == index) continue;
        const Body *earth = &session->system.bodies[i];
        Vec3d to_body = vec3d_sub(body->position_m, earth->position_m);
        result.earth_distance_m = vec3d_length(to_body);
        if (body->radius_quality != PHYSICAL_UNKNOWN && result.earth_distance_m > body->radius_m)
            result.angular_diameter_arcsec = 2.0 * asin(body->radius_m / result.earth_distance_m) * degrees * 3600.0;
        for (size_t k = 0; k < session->system.body_count; ++k) {
            if (session->system.bodies[k].kind != BODY_KIND_STAR || k == index) continue;
            Vec3d to_star = vec3d_sub(session->system.bodies[k].position_m, earth->position_m);
            double c = vec3d_dot(to_body, to_star) / (vec3d_length(to_body) * vec3d_length(to_star));
            if (isfinite(c)) result.elongation_deg = acos(fmax(-1.0, fmin(1.0, c))) * degrees;
            /* Phase angle at the body, between the directions to the star
             * and to Earth. */
            Vec3d body_to_star = vec3d_sub(session->system.bodies[k].position_m, body->position_m);
            Vec3d body_to_earth = vec3d_scale(to_body, -1.0);
            double ci = vec3d_dot(body_to_star, body_to_earth) / (vec3d_length(body_to_star) * vec3d_length(body_to_earth));
            if (isfinite(ci)) result.illuminated_fraction = (1.0 + fmax(-1.0, fmin(1.0, ci))) / 2.0;
            break;
        }
        break;
    }
    if (result.has_parent) {
        const Body *parent = &session->system.bodies[parent_index];
        result.parent_name = parent->name;
        /* Subtract both absolute states: a moon's heliocentric speed is not its
         * speed around the parent. Rendering scale never enters this calculation. */
        result.relative_position_m = vec3d_sub(body->position_m, parent->position_m);
        result.relative_velocity_mps = vec3d_sub(body->velocity_mps, parent->velocity_mps);
        result.relative_acceleration_mps2 = vec3d_sub(body->acceleration_mps2,
            parent->fixed ? vec3d_zero() : parent->acceleration_mps2);
        result.distance_m = vec3d_length(result.relative_position_m);
        result.speed_mps = vec3d_length(result.relative_velocity_mps);
        result.acceleration_mps2 = vec3d_length(result.relative_acceleration_mps2);
        double mu = SOLAR_G * (parent->mass_kg + (parent->fixed ? 0 : body->mass_kg));
        if (result.distance_m > 0) result.specific_energy_jpkg = 0.5 * result.speed_mps * result.speed_mps - mu / result.distance_m;
        if (result.distance_m > 0 && result.specific_energy_jpkg < 0) {
            double a = -mu / (2.0 * result.specific_energy_jpkg);
            result.orbital_period_s = 2.0 * acos(-1.0) * sqrt(a * a * a / mu);
        }
    }
    return result;
}
