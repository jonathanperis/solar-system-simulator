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
/* Persistent SoA Verlet batch stepper for uninterrupted Newtonian runs with
 * body_count <= PHYSICS_TARGET_BLOCK. When slow_mask != NULL and subcycle_active
 * is true, runs PHYSICS_SUBCYCLE_RATIO r-RESPA subcycling for marked bodies. */
void physics_verlet_batch_begin(const Body *bodies, size_t body_count, const uint8_t *slow_mask);
void physics_verlet_batch_step(double dt_seconds, uint64_t ticks_before, size_t step_count, bool subcycle_active);
void physics_verlet_batch_sync_positions(Body *bodies, size_t body_count);
void physics_verlet_batch_end(Body *bodies, size_t body_count);
void physics_step(Body *bodies, size_t body_count, double dt_seconds);
/* Requires acceleration at the current positions; leaves acceleration valid
 * at the new positions. Use only within an uninterrupted integration batch. */
void physics_step_from_accelerations(Body *bodies, size_t body_count, double dt_seconds);

#endif
