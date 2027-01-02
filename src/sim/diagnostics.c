#include "diagnostics.h"
#include "constants.h"
#include "physics.h"
#include <math.h>
#include <stdlib.h>

static int descending_force(const void *left, const void *right)
{
    const ForceContribution *a = left, *b = right;
    /* Strict weak ordering required by qsort: place NaN magnitudes last so
     * comparisons remain irreflexive, antisymmetric, and transitive. */
    bool a_nan = isnan(a->magnitude_mps2);
    bool b_nan = isnan(b->magnitude_mps2);
    if (a_nan != b_nan) return a_nan ? 1 : -1;
    if (!a_nan && a->magnitude_mps2 != b->magnitude_mps2) return a->magnitude_mps2 < b->magnitude_mps2 ? 1 : -1;
    return a->source_index > b->source_index ? 1 : a->source_index < b->source_index ? -1 : 0;
}

size_t physics_force_breakdown(const SolarSystem *system, size_t target, ForceContribution *out, size_t capacity)
{
    if (!system || system->body_count > SOLAR_SYSTEM_BODY_CAPACITY || target >= system->body_count) return 0;
    if (capacity == 0 || !out) return 0;
    ForceContribution all[SOLAR_SYSTEM_BODY_CAPACITY];
    size_t count = 0; double sum = 0;
    for (size_t i = 0; i < system->body_count; ++i) {
        if (i == target || system->bodies[i].mass_kg == 0) continue;
        Vec3d acceleration = gravitational_acceleration_from(&system->bodies[target], &system->bodies[i]);
        /* An oblate parent's J2 belongs to its own contribution, and so does
         * the reaction a moon exerts back on an oblate planet. */
        const Body *t = &system->bodies[target], *source = &system->bodies[i];
        acceleration = vec3d_add(acceleration, physics_oblateness_acceleration(source, t));
        if (t->mass_kg > 0)
            acceleration = vec3d_sub(acceleration, vec3d_scale(physics_oblateness_acceleration(t, source), source->mass_kg / t->mass_kg));
        double magnitude = vec3d_length(acceleration);
        all[count++] = (ForceContribution){i, acceleration, magnitude, 0};
        sum += magnitude;
    }
    qsort(all, count, sizeof(*all), descending_force);
    size_t written = count < capacity ? count : capacity;
    for (size_t i = 0; i < written; ++i) {
        out[i] = all[i];
        out[i].magnitude_fraction = sum > 0 ? all[i].magnitude_mps2 / sum : 0;
    }
    return written;
}

PhysicsDiagnostics physics_diagnostics(const SolarSystem *system)
{
    PhysicsDiagnostics result = {.isolated = true};
    if (!system || system->body_count > SOLAR_SYSTEM_BODY_CAPACITY) return result;
    size_t massive[SOLAR_SYSTEM_BODY_CAPACITY];
    size_t massive_count = 0;
    for (size_t i = 0; i < system->body_count; ++i) {
        const Body *body = &system->bodies[i];
        if (body->fixed) result.isolated = false;
        if (body->mass_kg == 0.0) continue;
        Vec3d momentum = vec3d_scale(body->velocity_mps, body->mass_kg);
        result.total_mass_kg += body->mass_kg;
        result.kinetic_energy_j += 0.5 * body->mass_kg * vec3d_length_squared(body->velocity_mps);
        result.momentum_kg_mps = vec3d_add(result.momentum_kg_mps, momentum);
        result.angular_momentum_kg_m2ps = vec3d_add(result.angular_momentum_kg_m2ps,
            vec3d_cross(body->position_m, momentum));
        result.center_of_mass_m = vec3d_add(result.center_of_mass_m, vec3d_scale(body->position_m, body->mass_kg));
        /* Each massive pair contributes once in exact ascending index order.
         * Visiting only prior massive bodies turns O(N_massive * N_total) into
         * O(N_massive^2 / 2) on 300-body moon family scenes. */
        const bool body_oblate = body->j2 > 0.0;
        for (size_t k = 0; k < massive_count; ++k) {
            const Body *other = &system->bodies[massive[k]];
            double distance = vec3d_length(vec3d_sub(body->position_m, other->position_m));
            if (distance > 0.0) result.potential_energy_j -= SOLAR_G * body->mass_kg * other->mass_kg / distance;
            if (other->j2 > 0.0 || body_oblate) {
                result.potential_energy_j += physics_oblateness_potential_j(other, body) +
                    physics_oblateness_potential_j(body, other);
            }
        }
        massive[massive_count++] = i;
    }
    if (result.total_mass_kg > 0) result.center_of_mass_m = vec3d_scale(result.center_of_mass_m, 1.0 / result.total_mass_kg);
    result.total_energy_j = result.kinetic_energy_j + result.potential_energy_j;
    return result;
}
