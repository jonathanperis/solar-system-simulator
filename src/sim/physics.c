#include "physics.h"

#include <math.h>
#include <stdlib.h>

#include "constants.h"

Vec3d gravitational_acceleration_from(const Body *target, const Body *source)
{
    if (target == source) {
        return vec3d_zero();
    }

    Vec3d displacement = vec3d_sub(source->position_m, target->position_m);
    double distance_squared = vec3d_length_squared(displacement);
    if (distance_squared == 0.0) {
        return vec3d_zero();
    }

    double distance = sqrt(distance_squared);
    /* Newtonian point-mass gravity: a = G*M*r_hat/r^2. Multiplying the
     * displacement vector by 1/r^3 preserves the direction toward the source
     * while producing acceleration in SI units (m/s^2). */
    double scale = SOLAR_G * source->mass_kg / (distance_squared * distance);
    return vec3d_scale(displacement, scale);
}

/* J2 oblateness (SPEC A94). An oblate primary's potential adds
 *   a = -(3/2) J2 GM R^2 / r^5 [(1 - 5 z^2/r^2) r + 2 z k]
 * to a body at offset r from it, where k is the unit spin axis, z = r.k and R
 * the reference radius. Only the primary's own moons feel it (bodies outside
 * a family see the planet as a point mass, where the term is negligible), and
 * the primary takes the equal and opposite force, so momentum is conserved. */
/* A body contributes J2 only when it has positive J2, positive mass (so the
 * Newton's-third-law reaction share moon_mass / primary_mass is finite), and a
 * real catalog ID that moons can reference via parent_id. */
static bool is_valid_oblate_primary(const Body *body)
{
    return body->j2 > 0.0 && body->mass_kg > 0.0 &&
        body->id != BODY_ID_NONE && body->id != BODY_ID_UNKNOWN;
}

Vec3d physics_oblateness_acceleration(const Body *primary, const Body *moon)
{
    if (!is_valid_oblate_primary(primary) || moon->parent_id != primary->id || moon == primary) return vec3d_zero();
    double x = moon->position_m.x - primary->position_m.x;
    double y = moon->position_m.y - primary->position_m.y;
    double z_axis = moon->position_m.z - primary->position_m.z;
    double r2 = x * x + y * y + z_axis * z_axis;
    if (r2 == 0.0) return vec3d_zero();
    const Vec3d pole = primary->pole;
    const double radius = primary->j2_radius_m;
    const double k = 1.5 * primary->j2 * SOLAR_G * primary->mass_kg * radius * radius;
    double z = x * pole.x + y * pole.y + z_axis * pole.z;
    double scale = -k / (r2 * r2 * sqrt(r2));
    double radial = scale * (1.0 - 5.0 * z * z / r2), axial = scale * 2.0 * z;
    return (Vec3d){x * radial + pole.x * axial, y * radial + pole.y * axial, z_axis * radial + pole.z * axial};
}

double physics_oblateness_potential_j(const Body *primary, const Body *moon)
{
    if (!is_valid_oblate_primary(primary) || moon->parent_id != primary->id || moon == primary) return 0.0;
    Vec3d r = vec3d_sub(moon->position_m, primary->position_m);
    double distance = vec3d_length(r);
    if (distance == 0.0) return 0.0;
    /* U = G M m J2 R^2 P2(sin latitude) / r^3, with P2(s) = (3 s^2 - 1) / 2. */
    double s = vec3d_dot(r, primary->pole) / distance;
    return SOLAR_G * primary->mass_kg * moon->mass_kg * primary->j2 * primary->j2_radius_m * primary->j2_radius_m
        * 0.5 * (3.0 * s * s - 1.0) / (distance * distance * distance);
}

/* Targets are processed in blocks through structure-of-arrays scratch so the
 * inner loop reads and writes contiguous doubles: compilers vectorize it
 * (SSE2/NEON natively, f64x2 with -msimd128 in WebAssembly) without changing
 * any result, because every lane still performs the same IEEE operations in
 * the same source order. The scratch is static: the simulator is
 * single-threaded. */
#define PHYSICS_TARGET_BLOCK 512
#define PHYSICS_OBLATE_BATCH 64
static double block_x[PHYSICS_TARGET_BLOCK], block_y[PHYSICS_TARGET_BLOCK], block_z[PHYSICS_TARGET_BLOCK];
static double block_ax[PHYSICS_TARGET_BLOCK], block_ay[PHYSICS_TARGET_BLOCK], block_az[PHYSICS_TARGET_BLOCK];
static double j2_x[PHYSICS_TARGET_BLOCK], j2_y[PHYSICS_TARGET_BLOCK], j2_z[PHYSICS_TARGET_BLOCK];
static double j2_ax[PHYSICS_TARGET_BLOCK], j2_ay[PHYSICS_TARGET_BLOCK], j2_az[PHYSICS_TARGET_BLOCK];
static double block_mass[PHYSICS_TARGET_BLOCK];
static BodyId block_pid[PHYSICS_TARGET_BLOCK];
static size_t massive_indices[PHYSICS_TARGET_BLOCK];
static size_t oblate_moon_indices[PHYSICS_TARGET_BLOCK];
static Vec3d pn_vhalf_scratch[PHYSICS_TARGET_BLOCK];
static Vec3d pn_anewton_scratch[PHYSICS_TARGET_BLOCK];

/* Branchless SoA J2 evaluation: identical IEEE operations in the same order as
 * physics_oblateness_acceleration, zeroing coincident bodies (r2 == 0) while
 * propagating NaN identically (r2 != 0 is true for NaN) and staying SIMD-clean. */
static void compute_j2_block(const double *mx, const double *my, const double *mz, size_t count,
    double px, double py, double pz, Vec3d pole, double j2_coeff,
    double *out_ax, double *out_ay, double *out_az)
{
    for (size_t j = 0; j < count; ++j) {
        double x = mx[j] - px;
        double y = my[j] - py;
        double z_axis = mz[j] - pz;
        double r2 = x * x + y * y + z_axis * z_axis;
        bool nonzero = r2 != 0.0;
        double safe_r2 = nonzero ? r2 : 1.0;
        double z = x * pole.x + y * pole.y + z_axis * pole.z;
        double scale = nonzero ? -j2_coeff / (safe_r2 * safe_r2 * sqrt(safe_r2)) : 0.0;
        double radial = scale * (1.0 - 5.0 * z * z / safe_r2);
        double axial = scale * 2.0 * z;
        out_ax[j] = nonzero ? x * radial + pole.x * axial : 0.0;
        out_ay[j] = nonzero ? y * radial + pole.y * axial : 0.0;
        out_az[j] = nonzero ? z_axis * radial + pole.z * axial : 0.0;
    }
}

/* Pre-scan which oblate primaries in [0, p_count) actually own at least one
 * moon so moonless primaries (5 of 6 in saturn-system) are skipped at once.
 * Reads contiguous `pids_by_body` when available or `bodies[i].parent_id`. */
static void prescan_oblate_moons(const Body *bodies, const BodyId *pids_by_body, size_t body_count,
    const size_t *primaries, const BodyId *primary_ids, size_t p_count,
    bool *has_moon, size_t *first_moon, size_t *last_moon, size_t *moon_count)
{
    for (size_t k = 0; k < p_count; ++k) {
        has_moon[k] = false;
        first_moon[k] = body_count;
        last_moon[k] = 0;
        moon_count[k] = 0;
    }
    size_t last_k = 0;
    for (size_t i = 0; i < body_count; ++i) {
        const BodyId pid = pids_by_body ? pids_by_body[i] : bodies[i].parent_id;
        if (pid == BODY_ID_NONE || pid == BODY_ID_UNKNOWN) continue;
        if (pid == primary_ids[last_k] && i != primaries[last_k]) {
            has_moon[last_k] = true;
            if (i < first_moon[last_k]) first_moon[last_k] = i;
            last_moon[last_k] = i;
            ++moon_count[last_k];
            continue;
        }
        for (size_t k = 0; k < p_count; ++k) {
            if (pid == primary_ids[k] && i != primaries[k]) {
                has_moon[k] = true;
                if (i < first_moon[k]) first_moon[k] = i;
                last_moon[k] = i;
                ++moon_count[k];
                last_k = k;
                break;
            }
        }
    }
}

/* Accumulates computed J2 accelerations (j2_ax/y/z) into block_ax/y/z and
 * applies Newton's 3rd law reaction on the primary in ascending moon order. */
static void accumulate_j2_into_block(size_t p, size_t first, const size_t *indices, size_t count)
{
    const double mp = block_mass[p];
    for (size_t j = 0; j < count; ++j) {
        const size_t idx = indices ? indices[j] : first + j;
        const double ax = j2_ax[j], ay = j2_ay[j], az = j2_az[j];
        block_ax[idx] += ax;
        block_ay[idx] += ay;
        block_az[idx] += az;
        /* Newton's third law: a massless tracer's share is zero, so skip it to
         * leave finite accelerations bit-identical without serial dependency. */
        if (block_mass[idx] == 0.0) continue;
        const double share = block_mass[idx] / mp;
        block_ax[p] -= ax * share;
        block_ay[p] -= ay * share;
        block_az[p] -= az * share;
    }
}

static void add_oblateness_into_block(const Body *bodies, size_t body_count,
    const size_t *primaries, const BodyId *primary_ids, size_t p_count)
{
    bool has_moon[PHYSICS_OBLATE_BATCH];
    size_t first_moon[PHYSICS_OBLATE_BATCH], last_moon[PHYSICS_OBLATE_BATCH], moon_count[PHYSICS_OBLATE_BATCH];
    prescan_oblate_moons(bodies, block_pid, body_count, primaries, primary_ids, p_count,
        has_moon, first_moon, last_moon, moon_count);
    for (size_t k = 0; k < p_count; ++k) {
        if (!has_moon[k]) continue;
        const size_t p = primaries[k];
        const Body *primary = &bodies[p];
        const double j2_coeff = 1.5 * primary->j2 * SOLAR_G * block_mass[p] * primary->j2_radius_m * primary->j2_radius_m;
        const double px = block_x[p], py = block_y[p], pz = block_z[p];
        const size_t first = first_moon[k], last = last_moon[k];
        if (moon_count[k] == last - first + 1 && (p < first || p > last)) {
            const size_t m = moon_count[k];
            compute_j2_block(block_x + first, block_y + first, block_z + first, m,
                px, py, pz, primary->pole, j2_coeff, j2_ax, j2_ay, j2_az);
            accumulate_j2_into_block(p, first, NULL, m);
        } else {
            size_t m = 0;
            for (size_t i = first; i <= last; ++i) {
                if (i == p || block_pid[i] != primary_ids[k]) continue;
                oblate_moon_indices[m] = i;
                j2_x[m] = block_x[i];
                j2_y[m] = block_y[i];
                j2_z[m] = block_z[i];
                ++m;
            }
            compute_j2_block(j2_x, j2_y, j2_z, m, px, py, pz, primary->pole, j2_coeff, j2_ax, j2_ay, j2_az);
            accumulate_j2_into_block(p, 0, oblate_moon_indices, m);
        }
    }
}

/* General fallback for arrays exceeding PHYSICS_TARGET_BLOCK or PHYSICS_OBLATE_BATCH. */
static void add_oblateness_general(Body *bodies, size_t body_count)
{
    if (body_count < 2) return;
    for (size_t p_cursor = 0; p_cursor < body_count; ) {
        size_t primaries[PHYSICS_OBLATE_BATCH];
        BodyId primary_ids[PHYSICS_OBLATE_BATCH];
        bool has_moon[PHYSICS_OBLATE_BATCH];
        size_t first_moon[PHYSICS_OBLATE_BATCH], last_moon[PHYSICS_OBLATE_BATCH], moon_count[PHYSICS_OBLATE_BATCH];
        size_t p_count = 0;
        while (p_cursor < body_count && p_count < PHYSICS_OBLATE_BATCH) {
            if (is_valid_oblate_primary(&bodies[p_cursor])) {
                primary_ids[p_count] = bodies[p_cursor].id;
                primaries[p_count++] = p_cursor;
            }
            ++p_cursor;
        }
        if (p_count == 0) break;

        prescan_oblate_moons(bodies, NULL, body_count, primaries, primary_ids, p_count,
            has_moon, first_moon, last_moon, moon_count);

        for (size_t k = 0; k < p_count; ++k) {
            if (!has_moon[k]) continue;
            const size_t p = primaries[k];
            Body *primary = &bodies[p];
            const BodyId primary_id = primary_ids[k];
            const Vec3d pole = primary->pole;
            const double radius = primary->j2_radius_m;
            const double j2_coeff = 1.5 * primary->j2 * SOLAR_G * primary->mass_kg * radius * radius;
            const double px = primary->position_m.x, py = primary->position_m.y, pz = primary->position_m.z;
            const size_t end = last_moon[k] + 1;
            for (size_t i = first_moon[k]; i < end; ) {
                size_t m = 0;
                for (; i < end && m < PHYSICS_TARGET_BLOCK; ++i) {
                    if (i == p || bodies[i].parent_id != primary_id) continue;
                    oblate_moon_indices[m] = i;
                    j2_x[m] = bodies[i].position_m.x;
                    j2_y[m] = bodies[i].position_m.y;
                    j2_z[m] = bodies[i].position_m.z;
                    ++m;
                }
                compute_j2_block(j2_x, j2_y, j2_z, m, px, py, pz, pole, j2_coeff, j2_ax, j2_ay, j2_az);
                for (size_t j = 0; j < m; ++j) {
                    Body *moon = &bodies[oblate_moon_indices[j]];
                    double ax = j2_ax[j], ay = j2_ay[j], az = j2_az[j];
                    moon->acceleration_mps2.x += ax;
                    moon->acceleration_mps2.y += ay;
                    moon->acceleration_mps2.z += az;
                    if (moon->mass_kg == 0.0) continue;
                    double share = moon->mass_kg / primary->mass_kg;
                    primary->acceleration_mps2.x -= ax * share;
                    primary->acceleration_mps2.y -= ay * share;
                    primary->acceleration_mps2.z -= az * share;
                }
            }
        }
    }
}

void physics_compute_accelerations(Body *bodies, size_t body_count)
{
    if (body_count <= PHYSICS_TARGET_BLOCK) {
        size_t primaries[PHYSICS_OBLATE_BATCH];
        BodyId primary_ids[PHYSICS_OBLATE_BATCH];
        size_t p_count = 0, massive_count = 0;
        bool oblate_overflow = false;
        for (size_t i = 0; i < body_count; ++i) {
            block_x[i] = bodies[i].position_m.x;
            block_y[i] = bodies[i].position_m.y;
            block_z[i] = bodies[i].position_m.z;
            block_ax[i] = block_ay[i] = block_az[i] = 0.0;
            block_pid[i] = bodies[i].parent_id;
            double mass = bodies[i].mass_kg;
            block_mass[i] = mass;
            if (mass != 0.0) massive_indices[massive_count++] = i;
            if (is_valid_oblate_primary(&bodies[i])) {
                if (p_count < PHYSICS_OBLATE_BATCH) {
                    primary_ids[p_count] = bodies[i].id;
                    primaries[p_count++] = i;
                } else {
                    oblate_overflow = true;
                }
            }
        }
        for (size_t m = 0; m < massive_count; ++m) {
            const size_t j = massive_indices[m];
            const double sx = block_x[j], sy = block_y[j], sz = block_z[j];
            const double gm = SOLAR_G * block_mass[j];
            for (size_t i = 0; i < body_count; ++i) {
                double x = sx - block_x[i];
                double y = sy - block_y[i];
                double z = sz - block_z[i];
                double r2 = x * x + y * y + z * z;
                double scale = r2 > 0.0 ? gm / (r2 * sqrt(r2)) : 0.0;
                block_ax[i] += x * scale;
                block_ay[i] += y * scale;
                block_az[i] += z * scale;
            }
        }
        if (p_count > 0 && !oblate_overflow)
            add_oblateness_into_block(bodies, body_count, primaries, primary_ids, p_count);
        for (size_t i = 0; i < body_count; ++i)
            bodies[i].acceleration_mps2 = (Vec3d){block_ax[i], block_ay[i], block_az[i]};
        if (oblate_overflow) add_oblateness_general(bodies, body_count);
        return;
    }

    /* Pre-collect massive sources once so massless tracers are not re-scanned
     * for every 512-body target block while preserving exact summation order. */
    size_t *large_massive = malloc(body_count * sizeof(*large_massive));
    size_t large_massive_count = 0;
    if (large_massive) {
        for (size_t j = 0; j < body_count; ++j) {
            if (bodies[j].mass_kg != 0.0) large_massive[large_massive_count++] = j;
        }
    }

    for (size_t start = 0; start < body_count; start += PHYSICS_TARGET_BLOCK) {
        const size_t count = body_count - start < PHYSICS_TARGET_BLOCK ? body_count - start : PHYSICS_TARGET_BLOCK;
        for (size_t i = 0; i < count; ++i) {
            block_x[i] = bodies[start + i].position_m.x;
            block_y[i] = bodies[start + i].position_m.y;
            block_z[i] = bodies[start + i].position_m.z;
            block_ax[i] = block_ay[i] = block_az[i] = 0.0;
        }
        /* Most satellites are explicitly massless tracers. Iterate sources
         * first to skip their entire zero-contribution columns, while
         * preserving the original source summation order for every target. */
        const size_t source_limit = large_massive ? large_massive_count : body_count;
        for (size_t m = 0; m < source_limit; ++m) {
            const size_t j = large_massive ? large_massive[m] : m;
            if (!large_massive && bodies[j].mass_kg == 0.0) continue;
            const double sx = bodies[j].position_m.x, sy = bodies[j].position_m.y, sz = bodies[j].position_m.z;
            const double gm = SOLAR_G * bodies[j].mass_kg;
            for (size_t i = 0; i < count; ++i) {
                double x = sx - block_x[i];
                double y = sy - block_y[i];
                double z = sz - block_z[i];
                double r2 = x * x + y * y + z * z;
                /* a = G*M*r_vec/r^3. The source itself (and any coincident
                 * body) has r2 == 0 and contributes nothing; a select rather
                 * than a branch keeps the loop vectorizable. */
                double scale = r2 > 0.0 ? gm / (r2 * sqrt(r2)) : 0.0;
                block_ax[i] += x * scale;
                block_ay[i] += y * scale;
                block_az[i] += z * scale;
            }
        }
        for (size_t i = 0; i < count; ++i)
            bodies[start + i].acceleration_mps2 = (Vec3d){block_ax[i], block_ay[i], block_az[i]};
    }
    free(large_massive);
    add_oblateness_general(bodies, body_count);
}

const char *physics_integrator_name(PhysicsIntegrator method)
{
    switch (method) {
        case PHYSICS_VERLET: return "verlet";
        case PHYSICS_EULER: return "euler";
        case PHYSICS_YOSHIDA4: return "yoshida4";
        default: return "unknown";
    }
}

void physics_add_1pn_schwarzschild(Body *bodies, size_t body_count)
{
    const double inv_c2 = 1.0 / (SOLAR_C_MPS * SOLAR_C_MPS);
    for (size_t s = 0; s < body_count; ++s) {
        if (bodies[s].kind != BODY_KIND_STAR || bodies[s].mass_kg <= 0.0) continue;
        const Body *star = &bodies[s];
        const double gm = SOLAR_G * star->mass_kg;
        for (size_t i = 0; i < body_count; ++i) {
            if (i == s || bodies[i].fixed) continue;
            Body *body = &bodies[i];
            const double rx = body->position_m.x - star->position_m.x;
            const double ry = body->position_m.y - star->position_m.y;
            const double rz = body->position_m.z - star->position_m.z;
            const double r2 = rx * rx + ry * ry + rz * rz;
            if (!(r2 > 0.0)) continue;
            const double r = sqrt(r2);
            const double vx = body->velocity_mps.x - star->velocity_mps.x;
            const double vy = body->velocity_mps.y - star->velocity_mps.y;
            const double vz = body->velocity_mps.z - star->velocity_mps.z;
            const double v2 = vx * vx + vy * vy + vz * vz;
            const double rv = rx * vx + ry * vy + rz * vz;
            const double factor = gm * inv_c2 / (r2 * r);
            const double radial = 4.0 * gm / r - v2;
            const double tangential = 4.0 * rv;
            body->acceleration_mps2.x += factor * (radial * rx + tangential * vx);
            body->acceleration_mps2.y += factor * (radial * ry + tangential * vy);
            body->acceleration_mps2.z += factor * (radial * rz + tangential * vz);
        }
    }
}

static void euler_step_from_accelerations(Body *bodies, size_t body_count, double dt_seconds, bool relativistic_1pn)
{
    /* Explicit Euler is an intentionally less accurate classroom comparison:
     * drift with the old velocity, then kick with the old acceleration. */
    for (size_t i = 0; i < body_count; ++i) {
        if (bodies[i].fixed) continue;
        bodies[i].position_m = vec3d_add(bodies[i].position_m, vec3d_scale(bodies[i].velocity_mps, dt_seconds));
        bodies[i].velocity_mps = vec3d_add(bodies[i].velocity_mps, vec3d_scale(bodies[i].acceleration_mps2, dt_seconds));
    }
    physics_compute_accelerations(bodies, body_count);
    if (relativistic_1pn) physics_add_1pn_schwarzschild(bodies, body_count);
}

static void verlet_step_from_accelerations(Body *bodies, size_t body_count, double dt_seconds, bool relativistic_1pn)
{
    /* Velocity-Verlet: half-kick velocities, drift positions, recompute
     * acceleration from the new positions, then finish the second half-kick.
     * Component arithmetic matches vec3d_add/vec3d_scale operation for
     * operation (same results) without cross-file calls in this hot loop. */
    const double half = 0.5 * dt_seconds;
    for (size_t i = 0; i < body_count; ++i) {
        Body *b = &bodies[i];
        if (b->fixed) continue;
        b->velocity_mps.x += b->acceleration_mps2.x * half;
        b->velocity_mps.y += b->acceleration_mps2.y * half;
        b->velocity_mps.z += b->acceleration_mps2.z * half;
        b->position_m.x += b->velocity_mps.x * dt_seconds;
        b->position_m.y += b->velocity_mps.y * dt_seconds;
        b->position_m.z += b->velocity_mps.z * dt_seconds;
    }

    physics_compute_accelerations(bodies, body_count);
    if (!relativistic_1pn) {
        for (size_t i = 0; i < body_count; ++i) {
            Body *b = &bodies[i];
            if (b->fixed) continue;
            b->velocity_mps.x += b->acceleration_mps2.x * half;
            b->velocity_mps.y += b->acceleration_mps2.y * half;
            b->velocity_mps.z += b->acceleration_mps2.z * half;
        }
        return;
    }

    /* 1PN Schwarzschild acceleration depends on velocity (v^2 and r.v).
     * Evaluating it at v_{1/2} would break time-reversibility and introduce
     * O(dt) secular energy drift. Keeping Newtonian a_N(r_{n+1}) fixed and
     * running 2 fixed-point iterations for the implicit second half-kick
     *   v_{n+1}^{(k+1)} = v_{1/2} + (dt/2) * (a_N + a_1PN(r_{n+1}, v_{n+1}^{(k)}))
     * converges to 53-bit precision (contraction factor ~ (v/c)^2 * omega * dt),
     * restoring exact time-reversibility, O(dt^2) Verlet, and O(dt^4) Yoshida-4. */
    Vec3d *v_half = pn_vhalf_scratch;
    Vec3d *a_newton = pn_anewton_scratch;
    Vec3d *heap_buf = NULL;
    if (body_count > PHYSICS_TARGET_BLOCK) {
        heap_buf = malloc(2 * body_count * sizeof(*heap_buf));
        if (heap_buf) {
            v_half = heap_buf;
            a_newton = heap_buf + body_count;
        }
    }
    if (body_count <= PHYSICS_TARGET_BLOCK || heap_buf) {
        for (size_t i = 0; i < body_count; ++i) {
            v_half[i] = bodies[i].velocity_mps;
            a_newton[i] = bodies[i].acceleration_mps2;
        }
        for (int iter = 0; iter < 2; ++iter) {
            if (iter > 0) {
                for (size_t i = 0; i < body_count; ++i) bodies[i].acceleration_mps2 = a_newton[i];
            }
            physics_add_1pn_schwarzschild(bodies, body_count);
            for (size_t i = 0; i < body_count; ++i) {
                Body *b = &bodies[i];
                if (b->fixed) continue;
                b->velocity_mps.x = v_half[i].x + b->acceleration_mps2.x * half;
                b->velocity_mps.y = v_half[i].y + b->acceleration_mps2.y * half;
                b->velocity_mps.z = v_half[i].z + b->acceleration_mps2.z * half;
            }
        }
        /* Store consistent exit acceleration a_N(r_{n+1}) + a_1PN(r_{n+1}, v_{n+1}). */
        for (size_t i = 0; i < body_count; ++i) bodies[i].acceleration_mps2 = a_newton[i];
        physics_add_1pn_schwarzschild(bodies, body_count);
        free(heap_buf);
    } else {
        /* OOM fallback for >512 bodies. */
        physics_add_1pn_schwarzschild(bodies, body_count);
        for (size_t i = 0; i < body_count; ++i) {
            Body *b = &bodies[i];
            if (b->fixed) continue;
            b->velocity_mps.x += b->acceleration_mps2.x * half;
            b->velocity_mps.y += b->acceleration_mps2.y * half;
            b->velocity_mps.z += b->acceleration_mps2.z * half;
        }
    }
}

static void yoshida4_step_from_accelerations(Body *bodies, size_t body_count, double dt_seconds, bool relativistic_1pn)
{
    /* 3-stage 4th-order symplectic Yoshida composition:
     * S_4(dt) = S_2(w1*dt) o S_2(w0*dt) o S_2(w1*dt), where S_2 is
     * velocity-Verlet and 2*w1 + w0 = 1, 2*w1^3 + w0^3 = 0.
     * w1 = 1 / (2 - 2^(1/3)), w0 = 1 - 2*w1 = -2^(1/3) / (2 - 2^(1/3)). */
    static const double YOSHIDA_W1 = 1.35120719195965777182;
    static const double YOSHIDA_W0 = -1.70241438391931554364;
    if (relativistic_1pn) {
        /* 1PN velocity-dependent implicit kicks must stay distinct per stage. */
        verlet_step_from_accelerations(bodies, body_count, YOSHIDA_W1 * dt_seconds, true);
        verlet_step_from_accelerations(bodies, body_count, YOSHIDA_W0 * dt_seconds, true);
        verlet_step_from_accelerations(bodies, body_count, YOSHIDA_W1 * dt_seconds, true);
        return;
    }

    /* For velocity-independent forces, fuse adjacent interior half-kicks
     * (0.5*w1 + 0.5*w0 = 0.5*(w1 + w0)) to cut 6 velocity loops to 4 while
     * preserving exact 4th-order symplectic composition and time-reversibility. */
    const double c1 = 0.5 * YOSHIDA_W1 * dt_seconds;
    const double c2 = 0.5 * (YOSHIDA_W1 + YOSHIDA_W0) * dt_seconds;
    const double d1 = YOSHIDA_W1 * dt_seconds;
    const double d2 = YOSHIDA_W0 * dt_seconds;

    for (size_t i = 0; i < body_count; ++i) {
        Body *b = &bodies[i];
        if (b->fixed) continue;
        b->velocity_mps.x += b->acceleration_mps2.x * c1;
        b->velocity_mps.y += b->acceleration_mps2.y * c1;
        b->velocity_mps.z += b->acceleration_mps2.z * c1;
        b->position_m.x += b->velocity_mps.x * d1;
        b->position_m.y += b->velocity_mps.y * d1;
        b->position_m.z += b->velocity_mps.z * d1;
    }
    physics_compute_accelerations(bodies, body_count);

    for (size_t i = 0; i < body_count; ++i) {
        Body *b = &bodies[i];
        if (b->fixed) continue;
        b->velocity_mps.x += b->acceleration_mps2.x * c2;
        b->velocity_mps.y += b->acceleration_mps2.y * c2;
        b->velocity_mps.z += b->acceleration_mps2.z * c2;
        b->position_m.x += b->velocity_mps.x * d2;
        b->position_m.y += b->velocity_mps.y * d2;
        b->position_m.z += b->velocity_mps.z * d2;
    }
    physics_compute_accelerations(bodies, body_count);

    for (size_t i = 0; i < body_count; ++i) {
        Body *b = &bodies[i];
        if (b->fixed) continue;
        b->velocity_mps.x += b->acceleration_mps2.x * c2;
        b->velocity_mps.y += b->acceleration_mps2.y * c2;
        b->velocity_mps.z += b->acceleration_mps2.z * c2;
        b->position_m.x += b->velocity_mps.x * d1;
        b->position_m.y += b->velocity_mps.y * d1;
        b->position_m.z += b->velocity_mps.z * d1;
    }
    physics_compute_accelerations(bodies, body_count);

    for (size_t i = 0; i < body_count; ++i) {
        Body *b = &bodies[i];
        if (b->fixed) continue;
        b->velocity_mps.x += b->acceleration_mps2.x * c1;
        b->velocity_mps.y += b->acceleration_mps2.y * c1;
        b->velocity_mps.z += b->acceleration_mps2.z * c1;
    }
}

void physics_step(Body *bodies, size_t body_count, double dt_seconds)
{
    physics_compute_accelerations(bodies, body_count);
    verlet_step_from_accelerations(bodies, body_count, dt_seconds, false);
}

void physics_step_clock_from_accelerations(Body *bodies, size_t body_count, double dt_seconds,
    PhysicsIntegrator method, bool relativistic_1pn)
{
    if (method == PHYSICS_EULER) euler_step_from_accelerations(bodies, body_count, dt_seconds, relativistic_1pn);
    else if (method == PHYSICS_YOSHIDA4) yoshida4_step_from_accelerations(bodies, body_count, dt_seconds, relativistic_1pn);
    else verlet_step_from_accelerations(bodies, body_count, dt_seconds, relativistic_1pn);
}

void physics_step_with_integrator(Body *bodies, size_t body_count, double dt_seconds, PhysicsIntegrator method)
{
    physics_compute_accelerations(bodies, body_count);
    physics_step_clock_from_accelerations(bodies, body_count, dt_seconds, method, false);
}

void physics_step_euler_from_accelerations(Body *bodies, size_t body_count, double dt_seconds)
{
    euler_step_from_accelerations(bodies, body_count, dt_seconds, false);
}

void physics_step_yoshida4_from_accelerations(Body *bodies, size_t body_count, double dt_seconds)
{
    yoshida4_step_from_accelerations(bodies, body_count, dt_seconds, false);
}

void physics_step_from_accelerations(Body *bodies, size_t body_count, double dt_seconds)
{
    verlet_step_from_accelerations(bodies, body_count, dt_seconds, false);
}
