#include "simulation_step.h"
#include "../sim/constants.h"
#include "../sim/physics.h"
#include <float.h>
#include <math.h>
#include <string.h>

double simulation_clock_step_seconds(const SimulationClock *clock)
{
    return isfinite(clock->step_seconds) && clock->step_seconds > 0.0
        ? clock->step_seconds : SOLAR_APP_MAX_PHYSICS_STEP_SECONDS;
}

bool simulation_frame_is_stall(double real_seconds)
{
    /* Written as a negated range test so NaN, which fails every comparison,
     * is classified as a stall too. */
    return !(real_seconds >= 0.0 && real_seconds <= SOLAR_APP_STALL_FRAME_SECONDS);
}

static bool subcycling_eligible(const SimulationClock *clock, double step)
{
    return step == SOLAR_APP_MAX_PHYSICS_STEP_SECONDS &&
        clock->integrator == PHYSICS_VERLET &&
        !clock->relativistic_1pn &&
        clock->collision_mode == COLLISION_NONE &&
        !clock->monitor_contact;
}

/* Distant massless irregular moons (Keplerian period >= 60 days around a
 * massive non-star parent, away from pericentre singularity) change orbital
 * force slowly enough for 64-tick (H = 960s) r-RESPA without perturbing
 * massive or inner moons by even a single ULP (slow bodies have mass 0). */
static void classify_subcycle_bodies(const SolarSystem *system, SimulationClock *clock)
{
    memset(clock->subcycle_mask, 0, sizeof(clock->subcycle_mask));
    const size_t n = system->body_count < SOLAR_SYSTEM_BODY_CAPACITY ? system->body_count : SOLAR_SYSTEM_BODY_CAPACITY;
    const double min_period_s = 60.0 * SOLAR_DAY_SECONDS;
    for (size_t i = 0; i < n; ++i) {
        const Body *b = &system->bodies[i];
        if (b->mass_kg != 0.0 || b->fixed || b->kind != BODY_KIND_MOON) continue;
        int p = solar_system_parent_index(system, i);
        if (p < 0 || (size_t)p == i) continue;
        const Body *parent = &system->bodies[p];
        if (!(parent->mass_kg > 0.0) || parent->kind == BODY_KIND_STAR) continue;
        Vec3d dr = vec3d_sub(b->position_m, parent->position_m);
        Vec3d dv = vec3d_sub(b->velocity_mps, parent->velocity_mps);
        double r2 = vec3d_length_squared(dr);
        double v2 = vec3d_length_squared(dv);
        if (!(r2 > 0.0) || !isfinite(v2)) continue;
        double r_rel = sqrt(r2);
        double mu = SOLAR_G * parent->mass_kg;
        double eps = 0.5 * v2 - mu / r_rel;
        if (!(eps < 0.0)) continue;
        double a = -mu / (2.0 * eps);
        if (!(a > 0.0) || !(r_rel > 0.1 * a)) continue;
        double period_s = 2.0 * SOLAR_PI * sqrt((a * a * a) / mu);
        if (isfinite(period_s) && period_s >= min_period_s) {
            clock->subcycle_mask[i] = 1;
        }
    }
    clock->subcycle_ready = true;
    clock->subcycle_mid_valid = false;
}

static bool ensure_subcycle_state(const SolarSystem *system, SimulationClock *clock, double step)
{
    if (!subcycling_eligible(clock, step)) return false;
    if (!clock->subcycle_ready || clock->ticks == 0) {
        classify_subcycle_bodies(system, clock);
    }
    for (size_t i = 0; i < system->body_count && i < SOLAR_SYSTEM_BODY_CAPACITY; ++i) {
        if (clock->subcycle_mask[i]) return true;
    }
    return false;
}

static void restore_subcycle_mid_state(SolarSystem *system, const SimulationClock *clock)
{
    if ((clock->ticks % PHYSICS_SUBCYCLE_RATIO) == 0 || !clock->subcycle_mid_valid) return;
    const size_t count = system->body_count < SOLAR_SYSTEM_BODY_CAPACITY
        ? system->body_count : SOLAR_SYSTEM_BODY_CAPACITY;
    for (size_t i = 0; i < count; ++i) {
        if (!clock->subcycle_mask[i] || system->bodies[i].fixed) continue;
        system->bodies[i].velocity_mps = clock->subcycle_drift_v[i];
        system->bodies[i].acceleration_mps2 = clock->subcycle_start_a[i];
    }
}

static void sync_subcycle_observable_state(SolarSystem *system, SimulationClock *clock, double step)
{
    const uint64_t rem = clock->ticks % PHYSICS_SUBCYCLE_RATIO;
    if (rem == 0) {
        clock->subcycle_mid_valid = false;
        return;
    }
    Body *bodies = system->bodies;
    const size_t count = system->body_count < SOLAR_SYSTEM_BODY_CAPACITY
        ? system->body_count : SOLAR_SYSTEM_BODY_CAPACITY;
    uint8_t skip_fast[SOLAR_SYSTEM_BODY_CAPACITY] = {0};
    for (size_t i = 0; i < count; ++i) {
        if (clock->subcycle_mask[i]) {
            skip_fast[i] = 0;
            clock->subcycle_drift_v[i] = bodies[i].velocity_mps;
            clock->subcycle_start_a[i] = bodies[i].acceleration_mps2;
        } else {
            skip_fast[i] = 1;
        }
    }
    clock->subcycle_mid_valid = true;
    physics_compute_accelerations_masked(bodies, count, skip_fast);
    /* Reconstruct C0 trapezoidal velocity from v(t0) = drift - a(t0) * (H/2):
     * v(t0 + t_rem) = v(t0) + 0.5 * t_rem * (a(t0) + a(t_now)). */
    const double half_H = 0.5 * ((double)PHYSICS_SUBCYCLE_RATIO * step);
    const double t_rem = (double)rem * step;
    const double c_start = 0.5 * t_rem - half_H;
    const double c_now = 0.5 * t_rem;
    for (size_t i = 0; i < count; ++i) {
        if (!clock->subcycle_mask[i] || bodies[i].fixed) continue;
        const Vec3d drift = clock->subcycle_drift_v[i];
        const Vec3d a0 = clock->subcycle_start_a[i];
        const Vec3d a1 = bodies[i].acceleration_mps2;
        bodies[i].velocity_mps.x = drift.x + a0.x * c_start + a1.x * c_now;
        bodies[i].velocity_mps.y = drift.y + a0.y * c_start + a1.y * c_now;
        bodies[i].velocity_mps.z = drift.z + a0.z * c_start + a1.z * c_now;
    }
}

static void advance_rrespa_step(SolarSystem *system, SimulationClock *clock, double step)
{
    Body *bodies = system->bodies;
    const size_t count = system->body_count;
    const double half_dt = 0.5 * step;
    const double half_H = 0.5 * ((double)PHYSICS_SUBCYCLE_RATIO * step);
    const uint64_t rem = clock->ticks % PHYSICS_SUBCYCLE_RATIO;

    restore_subcycle_mid_state(system, clock);

    if (rem == 0) {
        for (size_t i = 0; i < count; ++i) {
            if (!clock->subcycle_mask[i] || bodies[i].fixed) continue;
            bodies[i].velocity_mps.x += bodies[i].acceleration_mps2.x * half_H;
            bodies[i].velocity_mps.y += bodies[i].acceleration_mps2.y * half_H;
            bodies[i].velocity_mps.z += bodies[i].acceleration_mps2.z * half_H;
        }
    }
    for (size_t i = 0; i < count; ++i) {
        if (bodies[i].fixed || clock->subcycle_mask[i]) continue;
        bodies[i].velocity_mps.x += bodies[i].acceleration_mps2.x * half_dt;
        bodies[i].velocity_mps.y += bodies[i].acceleration_mps2.y * half_dt;
        bodies[i].velocity_mps.z += bodies[i].acceleration_mps2.z * half_dt;
        bodies[i].position_m.x += bodies[i].velocity_mps.x * step;
        bodies[i].position_m.y += bodies[i].velocity_mps.y * step;
        bodies[i].position_m.z += bodies[i].velocity_mps.z * step;
    }
    for (size_t i = 0; i < count; ++i) {
        if (bodies[i].fixed || !clock->subcycle_mask[i]) continue;
        bodies[i].position_m.x += bodies[i].velocity_mps.x * step;
        bodies[i].position_m.y += bodies[i].velocity_mps.y * step;
        bodies[i].position_m.z += bodies[i].velocity_mps.z * step;
    }
    const bool eval_slow = (rem + 1 == PHYSICS_SUBCYCLE_RATIO);
    physics_compute_accelerations_masked(bodies, count, eval_slow ? NULL : clock->subcycle_mask);
    for (size_t i = 0; i < count; ++i) {
        if (bodies[i].fixed || clock->subcycle_mask[i]) continue;
        bodies[i].velocity_mps.x += bodies[i].acceleration_mps2.x * half_dt;
        bodies[i].velocity_mps.y += bodies[i].acceleration_mps2.y * half_dt;
        bodies[i].velocity_mps.z += bodies[i].acceleration_mps2.z * half_dt;
    }
    if (eval_slow) {
        for (size_t i = 0; i < count; ++i) {
            if (bodies[i].fixed || !clock->subcycle_mask[i]) continue;
            bodies[i].velocity_mps.x += bodies[i].acceleration_mps2.x * half_H;
            bodies[i].velocity_mps.y += bodies[i].acceleration_mps2.y * half_H;
            bodies[i].velocity_mps.z += bodies[i].acceleration_mps2.z * half_H;
        }
    }
    ++clock->ticks;
    sync_subcycle_observable_state(system, clock, step);
}

static size_t ticks_until_trail_sample(const BodyTrails *trails, uint64_t current_ticks, double step, size_t max_chunk)
{
    if (!trails || trails->recording_failed || max_chunk <= 1) {
        return max_chunk;
    }
    double next_t = trails->next_sample_seconds;
    double roundoff = 8.0 * DBL_EPSILON * next_t;
    double threshold = next_t - roundoff;
    if ((double)(current_ticks + 1) * step >= threshold) {
        return 1;
    }
    if ((double)(current_ticks + max_chunk) * step < threshold) {
        return max_chunk;
    }
    double ratio = threshold / step;
    uint64_t hit_tick = ratio > (double)(current_ticks + 1) ? (uint64_t)ceil(ratio) : (current_ticks + 1);
    while (hit_tick > current_ticks + 1 && (double)(hit_tick - 1) * step >= threshold) {
        --hit_tick;
    }
    while (hit_tick < current_ticks + max_chunk && (double)hit_tick * step < threshold) {
        ++hit_tick;
    }
    return (size_t)(hit_tick - current_ticks);
}

static void advance_step_and_resolve(SolarSystem *system, BodyTrails *trails, SimulationClock *clock, double step)
{
    physics_step_clock_from_accelerations(system->bodies, system->body_count, step,
        clock->integrator, clock->relativistic_1pn);
    size_t count = system->body_count;
    double loss;
    if (collision_resolve_pair(system, clock->collision_mode, &loss)) {
        ++clock->collision_count;
        clock->dissipated_energy_j += loss;
        physics_compute_accelerations(system->bodies, system->body_count);
        if (clock->relativistic_1pn) physics_add_1pn_schwarzschild(system->bodies, system->body_count);
        if (trails && count != system->body_count) {
            double interval = trails->sample_interval_seconds;
            body_trails_destroy(trails);
            trails->sample_interval_seconds = interval;
        }
    }
    ++clock->ticks;
}

void simulation_clock_tick(SolarSystem *system, BodyTrails *trails, SimulationClock *clock)
{
    double step = simulation_clock_step_seconds(clock);
    if (ensure_subcycle_state(system, clock, step)) {
        advance_rrespa_step(system, clock, step);
    } else if (clock->monitor_contact && clock->contact_tick == 0) {
        Vec3d before[SOLAR_SYSTEM_BODY_CAPACITY];
        for (size_t i = 0; i < system->body_count; ++i) before[i] = system->bodies[i].position_m;
        advance_step_and_resolve(system, trails, clock, step);
        if (collision_contact_during_step(before, system)) clock->contact_tick = clock->ticks;
    } else {
        advance_step_and_resolve(system, trails, clock, step);
    }
    system->elapsed_seconds = (double)clock->ticks * step;
    if (trails) body_trails_record_system(trails, system);
}

void solar_app_step_system_with_trails(
    SolarSystem *system,
    BodyTrails *trails,
    SimulationClock *clock,
    double dt_seconds,
    size_t max_steps
)
{
    if (!isfinite(dt_seconds) || dt_seconds < 0.0) {
        return;
    }

    /* Never integrate a short remainder just because a render frame ended.
     * Keep it for the next frame so trajectories do not depend on frame rate. */
    clock->pending_seconds += dt_seconds;
    /* The final acceleration of one Verlet step is the initial acceleration
     * of the next. Prime once per batch, never cache across external edits. */
    double step = simulation_clock_step_seconds(clock);
    if (max_steps == 0 || clock->pending_seconds < step) {
        return;
    }

    /* A bounded batch returns control to the renderer/input loop even when
     * hardware cannot keep up. Zero new time may drain existing pending work. */
    if (clock->integrator == PHYSICS_VERLET && !clock->relativistic_1pn &&
        clock->collision_mode == COLLISION_NONE && !clock->monitor_contact &&
        system->body_count <= PHYSICS_TARGET_BLOCK) {
        size_t ticks_to_run = 0;
        double rem_pending = clock->pending_seconds;
        while (ticks_to_run < max_steps && rem_pending >= step) {
            rem_pending -= step;
            ++ticks_to_run;
        }
        bool subcycle_active = ensure_subcycle_state(system, clock, step);
        if (subcycle_active) {
            restore_subcycle_mid_state(system, clock);
        }
        const uint8_t *skip_init = (subcycle_active && (clock->ticks % PHYSICS_SUBCYCLE_RATIO) != 0)
            ? clock->subcycle_mask : NULL;
        physics_compute_accelerations_masked(system->bodies, system->body_count, skip_init);
        physics_verlet_batch_begin(system->bodies, system->body_count,
            subcycle_active ? clock->subcycle_mask : NULL);

        size_t done = 0;
        bool latest_synced = false;
        while (done < ticks_to_run) {
            size_t chunk = ticks_until_trail_sample(trails, clock->ticks, step, ticks_to_run - done);
            physics_verlet_batch_step(step, clock->ticks, chunk, subcycle_active);
            clock->ticks += chunk;
            done += chunk;
            system->elapsed_seconds = (double)clock->ticks * step;
            if (trails && body_trails_sample_due(trails, system->elapsed_seconds)) {
                physics_verlet_batch_sync_positions(system->bodies, system->body_count);
                body_trails_record_system(trails, system);
                latest_synced = (done == ticks_to_run);
            }
        }
        physics_verlet_batch_end(system->bodies, system->body_count);
        if (subcycle_active) {
            sync_subcycle_observable_state(system, clock, step);
        }
        if (trails && !latest_synced) {
            body_trails_sync_latest(trails, system);
        }
        clock->pending_seconds = rem_pending;
        return;
    }

    physics_compute_accelerations(system->bodies, system->body_count);
    if (clock->relativistic_1pn) physics_add_1pn_schwarzschild(system->bodies, system->body_count);
    for (size_t steps = 0; steps < max_steps && clock->pending_seconds >= step; ++steps) {
        simulation_clock_tick(system, trails, clock);
        clock->pending_seconds -= step;
    }
}
