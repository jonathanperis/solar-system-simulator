#include "simulation_step.h"
#include "../sim/physics.h"
#include <math.h>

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
    if (clock->monitor_contact && clock->contact_tick == 0) {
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
    if (max_steps && clock->pending_seconds >= step) {
        physics_compute_accelerations(system->bodies, system->body_count);
        if (clock->relativistic_1pn) physics_add_1pn_schwarzschild(system->bodies, system->body_count);
    }
    /* A bounded batch returns control to the renderer/input loop even when
     * hardware cannot keep up. Zero new time may drain existing pending work. */
    for (size_t steps = 0; steps < max_steps && clock->pending_seconds >= step; ++steps) {
        simulation_clock_tick(system, trails, clock);
        clock->pending_seconds -= step;
    }
}
