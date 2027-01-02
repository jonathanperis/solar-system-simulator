#ifndef SOLAR_PHYSICS_H
#define SOLAR_PHYSICS_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "body.h"
#include "vec3d.h"

#define PHYSICS_TARGET_BLOCK 512
#define PHYSICS_SUBCYCLE_RATIO 64

typedef enum PhysicsIntegrator { PHYSICS_VERLET, PHYSICS_EULER, PHYSICS_YOSHIDA4 = 2 } PhysicsIntegrator;

const char *physics_integrator_name(PhysicsIntegrator method);
void physics_step_with_integrator(Body *bodies, size_t body_count, double dt_seconds, PhysicsIntegrator method);
void physics_step_euler_from_accelerations(Body *bodies, size_t body_count, double dt_seconds);
/* 3-stage 4th-order symplectic Yoshida composition (S_2(w1*dt) o S_2(w0*dt) o
 * S_2(w1*dt)); requires valid entry accelerations and leaves them current. */
void physics_step_yoshida4_from_accelerations(Body *bodies, size_t body_count, double dt_seconds);
/* Lesson-only 1PN Schwarzschild correction (V3/A93): default Newtonian
 * physics_compute_accelerations stays unmodified; callers add this only when
 * SimulationClock.relativistic_1pn is explicitly enabled. */
void physics_add_1pn_schwarzschild(Body *bodies, size_t body_count);
void physics_step_clock_from_accelerations(Body *bodies, size_t body_count, double dt_seconds,
    PhysicsIntegrator method, bool relativistic_1pn);

Vec3d gravitational_acceleration_from(const Body *target, const Body *source);
/* Extra acceleration of `moon` from `primary`'s J2 oblateness (zero unless the
 * moon's parent is that primary and the primary has J2), and the matching
 * potential energy of the pair (J). SPEC A94. */
Vec3d physics_oblateness_acceleration(const Body *primary, const Body *moon);
double physics_oblateness_potential_j(const Body *primary, const Body *moon);
void physics_compute_accelerations(Body *bodies, size_t body_count);
/* Evaluates Newtonian gravity and J2 oblateness into acceleration_mps2,
 * skipping target computation and acceleration writes for bodies where
 * skip_targets != NULL && skip_targets[i] != 0. */
void physics_compute_accelerations_masked(Body *bodies, size_t body_count, const uint8_t *skip_targets);
/* Optional per-tick tracking inside persistent SoA batches so comparisons and
 * monitored lessons avoid AoS round-trips, linear ID scans, and per-tick sqrt. */
typedef struct PhysicsBatchTrack {
    int subject_orig;     /* original index for min-distance tracking, or -1 */
    int parent_orig;      /* original index of subject's parent, or -1 (origin) */
    double min_dist_sq;   /* running minimum squared distance; init to +INFINITY */
    bool monitor_contact; /* check swept contact sphere each tick while contact_tick == 0 */
    uint64_t contact_tick;/* 0 = none; set to 1-based tick of first swept contact */
} PhysicsBatchTrack;

/* Persistent SoA Verlet/Yoshida-4 batch stepper for uninterrupted Newtonian
 * runs with body_count <= PHYSICS_TARGET_BLOCK. Returns false (falling back
 * cleanly) if body_count is out of range, a slow body has non-zero mass, or
 * adversarial duplicate oblate primary IDs would exceed moon-index storage. */
bool physics_verlet_batch_begin(const Body *bodies, size_t body_count, const uint8_t *slow_mask);
/* Computes initial accelerations directly in the packed SoA arrays (avoiding a
 * separate AoS->SoA->AoS pass before batch stepping). */
void physics_verlet_batch_prime_accelerations(bool skip_slow);
void physics_verlet_batch_step(double dt_seconds, uint64_t ticks_before, size_t step_count, bool subcycle_active);
void physics_verlet_batch_step_tracked(double dt_seconds, uint64_t ticks_before, size_t step_count,
    bool subcycle_active, PhysicsBatchTrack *track);
void physics_yoshida4_batch_step_tracked(double dt_seconds, uint64_t ticks_before, size_t step_count,
    PhysicsBatchTrack *track);
/* Computes gravity + J2 for slow subcycled bodies directly in the packed SoA
 * arrays and writes their accelerations back to `bodies` (for mid-cycle sync),
 * saving each slow body's pre-sync drift velocity and start acceleration first. */
void physics_verlet_batch_sync_slow_accelerations(Body *bodies, size_t body_count,
    Vec3d *drift_v_out, Vec3d *start_a_out);
void physics_verlet_batch_sync_positions(Body *bodies, size_t body_count);
void physics_verlet_batch_end(Body *bodies, size_t body_count);
void physics_step(Body *bodies, size_t body_count, double dt_seconds);
/* Requires acceleration at the current positions; leaves acceleration valid
 * at the new positions. Use only within an uninterrupted integration batch. */
void physics_step_from_accelerations(Body *bodies, size_t body_count, double dt_seconds);

#endif
