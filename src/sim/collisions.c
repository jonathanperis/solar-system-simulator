#include "collisions.h"
#include <math.h>

const char *collision_mode_name(CollisionMode mode)
{
    return mode == COLLISION_BOUNCE ? "bounce" : mode == COLLISION_MERGE ? "merge" : "none";
}

bool collision_contact_during_step(const Vec3d *before, const SolarSystem *system)
{
    if (!before || !system || system->body_count > SOLAR_SYSTEM_BODY_CAPACITY) return false;
    for (size_t i = 0; i < system->body_count; ++i) {
        const Body *a = &system->bodies[i];
        double ra = a->radius_quality != PHYSICAL_UNKNOWN && a->radius_m > 0.0 ? a->radius_m : 0.0;
        for (size_t j = i + 1; j < system->body_count; ++j) {
            const Body *b = &system->bodies[j];
            /* Unknown-radius bodies are treated as points (contact radius 0). */
            double rb = b->radius_quality != PHYSICAL_UNKNOWN && b->radius_m > 0.0 ? b->radius_m : 0.0;
            double contact = ra + rb;
            if (contact <= 0.0) continue;
            /* Exact AABB rejection: if both endpoints stay strictly outside
             * [-contact, +contact] on the same side of any axis, the linear
             * sweep cannot enter the contact sphere (avoids sqrt for >99.9% of pairs). */
            Vec3d d0 = vec3d_sub(before[j], before[i]);
            Vec3d d1 = vec3d_sub(b->position_m, a->position_m);
            if ((d0.x > contact && d1.x > contact) || (d0.x < -contact && d1.x < -contact)) continue;
            if ((d0.y > contact && d1.y > contact) || (d0.y < -contact && d1.y < -contact)) continue;
            if ((d0.z > contact && d1.z > contact) || (d0.z < -contact && d1.z < -contact)) continue;
            /* Relative separation moves linearly from d0 to d1 over the step;
             * its closest point is at s = -d0.(d1-d0)/|d1-d0|^2, clamped to [0, 1]. */
            Vec3d sweep = vec3d_sub(d1, d0);
            double length_squared = vec3d_length_squared(sweep);
            double s = length_squared > 0 ? -vec3d_dot(d0, sweep) / length_squared : 0;
            s = fmin(1.0, fmax(0.0, s));
            if (vec3d_length(vec3d_add(d0, vec3d_scale(sweep, s))) < contact) return true;
        }
    }
    return false;
}

bool collision_resolve_pair(SolarSystem *system, CollisionMode mode, double *kinetic_loss_j)
{
    if (kinetic_loss_j) *kinetic_loss_j = 0.0;
    if (!system || mode == COLLISION_NONE || system->body_count != 2) return false;
    Body *a = &system->bodies[0], *b = &system->bodies[1];
    Vec3d displacement = vec3d_sub(b->position_m, a->position_m);
    double distance = vec3d_length(displacement);
    double ra = a->radius_quality != PHYSICAL_UNKNOWN && a->radius_m > 0.0 ? a->radius_m : 0.0;
    double rb = b->radius_quality != PHYSICAL_UNKNOWN && b->radius_m > 0.0 ? b->radius_m : 0.0;
    double contact = ra + rb;
    if (a->fixed || b->fixed || !(a->mass_kg > 0.0) || !(b->mass_kg > 0.0) ||
        !(contact > 0.0) || !(distance <= contact)) return false;

    Vec3d rel_v = vec3d_sub(b->velocity_mps, a->velocity_mps);
    Vec3d normal = vec3d_zero();
    double closing_speed = 0.0;
    if (distance > 0.0) {
        normal = vec3d_scale(displacement, 1.0 / distance);
        closing_speed = vec3d_dot(rel_v, normal);
        if (closing_speed >= 0.0) return false;
    } else if (mode != COLLISION_MERGE) {
        /* Exact-overlap elastic bounce: recover the collision axis from the
         * relative velocity vector (opposite v_b - v_a, matching approaching spheres). */
        double rel_speed = vec3d_length(rel_v);
        if (!(rel_speed > 0.0)) return false;
        normal = vec3d_scale(rel_v, -1.0 / rel_speed);
        closing_speed = -rel_speed;
    }

    double total_mass = a->mass_kg + b->mass_kg;
    if (mode == COLLISION_MERGE) {
        /* Galilean-invariant kinetic energy dissipated in a perfectly inelastic
         * merger: dK = (1/2) * mu_reduced * |v_b - v_a|^2 >= 0, avoiding
         * catastrophic cancellation in fast-moving inertial frames. */
        double reduced_mass = (a->mass_kg * b->mass_kg) / total_mass;
        double loss = 0.5 * reduced_mass * vec3d_length_squared(rel_v);
        a->position_m = vec3d_scale(vec3d_add(vec3d_scale(a->position_m, a->mass_kg), vec3d_scale(b->position_m, b->mass_kg)), 1.0 / total_mass);
        a->velocity_mps = vec3d_scale(vec3d_add(vec3d_scale(a->velocity_mps, a->mass_kg), vec3d_scale(b->velocity_mps, b->mass_kg)), 1.0 / total_mass);
        a->radius_m = cbrt(ra * ra * ra + rb * rb * rb);
        a->mass_kg = total_mass;
        a->name = "Merged colliders";
        system->body_count = 1;
        if (kinetic_loss_j) *kinetic_loss_j = loss;
    } else {
        /* Frictionless elastic impulse: equal/opposite momentum changes. The
         * small separation correction keeps the pair's center of mass fixed. */
        double impulse = -2.0 * closing_speed / (1.0 / a->mass_kg + 1.0 / b->mass_kg);
        a->velocity_mps = vec3d_sub(a->velocity_mps, vec3d_scale(normal, impulse / a->mass_kg));
        b->velocity_mps = vec3d_add(b->velocity_mps, vec3d_scale(normal, impulse / b->mass_kg));
        a->position_m = vec3d_sub(a->position_m, vec3d_scale(normal, (contact - distance) * b->mass_kg / total_mass));
        b->position_m = vec3d_add(b->position_m, vec3d_scale(normal, (contact - distance) * a->mass_kg / total_mass));
    }
    return true;
}
