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
 * (SSE2/AVX2/AVX-512F on x86-64 via runtime dispatch, NEON on arm64, f64x2
 * with -msimd128 in WebAssembly) without changing any result, because every
 * lane still performs the same IEEE operations in the same source order and
 * -ffp-contract=off disables FMA everywhere. Static scratch is single-threaded. */
#define PHYSICS_OBLATE_BATCH 64

#if !defined(PLATFORM_WEB) && !defined(__wasm__) && (defined(__x86_64__) || defined(_M_X64)) && (defined(__GNUC__) || defined(__clang__))
#define SOLAR_HAVE_X86_SIMD_DISPATCH 1
#endif

static _Alignas(64) double block_x[PHYSICS_TARGET_BLOCK], block_y[PHYSICS_TARGET_BLOCK], block_z[PHYSICS_TARGET_BLOCK];
static _Alignas(64) double block_ax[PHYSICS_TARGET_BLOCK], block_ay[PHYSICS_TARGET_BLOCK], block_az[PHYSICS_TARGET_BLOCK];
static _Alignas(64) double j2_x[PHYSICS_TARGET_BLOCK], j2_y[PHYSICS_TARGET_BLOCK], j2_z[PHYSICS_TARGET_BLOCK];
static _Alignas(64) double j2_ax[PHYSICS_TARGET_BLOCK], j2_ay[PHYSICS_TARGET_BLOCK], j2_az[PHYSICS_TARGET_BLOCK];
static _Alignas(64) double src_x[PHYSICS_TARGET_BLOCK], src_y[PHYSICS_TARGET_BLOCK], src_z[PHYSICS_TARGET_BLOCK];
static _Alignas(64) double src_gm[PHYSICS_TARGET_BLOCK];
static double block_mass[PHYSICS_TARGET_BLOCK];
static BodyId block_pid[PHYSICS_TARGET_BLOCK];
static size_t massive_indices[PHYSICS_TARGET_BLOCK];
static size_t oblate_moon_indices[PHYSICS_TARGET_BLOCK];
static size_t target_orig_indices[PHYSICS_TARGET_BLOCK];
static size_t orig_to_target_slot[PHYSICS_TARGET_BLOCK];
static Vec3d pn_vhalf_scratch[PHYSICS_TARGET_BLOCK];
static Vec3d pn_anewton_scratch[PHYSICS_TARGET_BLOCK];

/* Persistent SoA state for uninterrupted Verlet batches (<= 512 bodies). Fast
 * bodies are packed in [0, batch_fast_count) and slow subcycled bodies in
 * [batch_fast_count, batch_body_count), both in ascending original order so all
 * massive gravity sources and massive J2 moons keep exact summation order. */
static size_t batch_body_count = 0;
static size_t batch_fast_count = 0;
static size_t batch_massive_count = 0;
static size_t batch_oblate_count = 0;
static _Alignas(64) double batch_x[PHYSICS_TARGET_BLOCK], batch_y[PHYSICS_TARGET_BLOCK], batch_z[PHYSICS_TARGET_BLOCK];
static _Alignas(64) double batch_vx[PHYSICS_TARGET_BLOCK], batch_vy[PHYSICS_TARGET_BLOCK], batch_vz[PHYSICS_TARGET_BLOCK];
static _Alignas(64) double batch_ax[PHYSICS_TARGET_BLOCK], batch_ay[PHYSICS_TARGET_BLOCK], batch_az[PHYSICS_TARGET_BLOCK];
static double batch_mass[PHYSICS_TARGET_BLOCK];
static double batch_gm[PHYSICS_TARGET_BLOCK];
static uint8_t batch_fixed[PHYSICS_TARGET_BLOCK];
static size_t batch_soa_to_orig[PHYSICS_TARGET_BLOCK];
static size_t batch_massive_soa[PHYSICS_TARGET_BLOCK];
static size_t batch_p_soa[PHYSICS_TARGET_BLOCK];
static double batch_p_j2_coeff[PHYSICS_TARGET_BLOCK];
static Vec3d batch_p_pole[PHYSICS_TARGET_BLOCK];
static size_t batch_fast_moon_start[PHYSICS_TARGET_BLOCK];
static size_t batch_fast_moon_count[PHYSICS_TARGET_BLOCK];
static bool batch_fast_moon_contig[PHYSICS_TARGET_BLOCK];
static size_t batch_slow_moon_start[PHYSICS_TARGET_BLOCK];
static size_t batch_slow_moon_count[PHYSICS_TARGET_BLOCK];
static bool batch_slow_moon_contig[PHYSICS_TARGET_BLOCK];
static size_t batch_fast_moons_soa[PHYSICS_TARGET_BLOCK];
static size_t batch_slow_moons_soa[PHYSICS_TARGET_BLOCK];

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

/* Parameterized SoA kernels so portable base, x86-64 AVX2, and x86-64 AVX-512F
 * variants compile the exact same C11 IEEE math with no code duplication. */
#define DEFINE_SOLAR_PHYSICS_KERNELS(SFX, ATTR) \
static inline ATTR void accumulate_gravity_one_source_##SFX( \
    const double * restrict tx, const double * restrict ty, const double * restrict tz, \
    double * restrict tax, double * restrict tay, double * restrict taz, size_t target_count, \
    double sx, double sy, double sz, double gm) \
{ \
    for (size_t i = 0; i < target_count; ++i) { \
        double x = sx - tx[i]; \
        double y = sy - ty[i]; \
        double z = sz - tz[i]; \
        double r2 = x * x + y * y + z * z; \
        /* Unconditional sqrt/div on safe_r2 lets SIMD lanes vectorize cleanly \
         * without trapping or branching while preserving exact 0.0 for \
         * coincident bodies (r2 == 0) and NaN behavior identically to scalar. */ \
        bool positive = r2 > 0.0; \
        double safe_r2 = positive ? r2 : 1.0; \
        double raw_scale = gm / (safe_r2 * sqrt(safe_r2)); \
        double scale = positive ? raw_scale : 0.0; \
        tax[i] += x * scale; \
        tay[i] += y * scale; \
        taz[i] += z * scale; \
    } \
} \
\
static ATTR void compute_j2_block_##SFX( \
    const double * restrict mx, const double * restrict my, const double * restrict mz, size_t count, \
    double px, double py, double pz, Vec3d pole, double j2_coeff, \
    double * restrict out_ax, double * restrict out_ay, double * restrict out_az) \
{ \
    for (size_t j = 0; j < count; ++j) { \
        double x = mx[j] - px; \
        double y = my[j] - py; \
        double z_axis = mz[j] - pz; \
        double r2 = x * x + y * y + z_axis * z_axis; \
        bool nonzero = r2 != 0.0; \
        double safe_r2 = nonzero ? r2 : 1.0; \
        double z = x * pole.x + y * pole.y + z_axis * pole.z; \
        double raw_scale = -j2_coeff / (safe_r2 * safe_r2 * sqrt(safe_r2)); \
        double scale = nonzero ? raw_scale : 0.0; \
        double radial = scale * (1.0 - 5.0 * z * z / safe_r2); \
        double axial = scale * 2.0 * z; \
        out_ax[j] = nonzero ? x * radial + pole.x * axial : 0.0; \
        out_ay[j] = nonzero ? y * radial + pole.y * axial : 0.0; \
        out_az[j] = nonzero ? z_axis * radial + pole.z * axial : 0.0; \
    } \
} \
\
static inline ATTR void accumulate_j2_into_slots_##SFX( \
    double * restrict ax_arr, double * restrict ay_arr, double * restrict az_arr, \
    const double * restrict mass_arr, size_t p_slot, \
    size_t first, const size_t *indices, size_t count) \
{ \
    const bool write_primary = p_slot != (size_t)-1; \
    const double mp = write_primary ? mass_arr[p_slot] : 1.0; \
    for (size_t j = 0; j < count; ++j) { \
        const size_t slot = indices ? indices[j] : first + j; \
        const double ax = j2_ax[j], ay = j2_ay[j], az = j2_az[j]; \
        ax_arr[slot] += ax; \
        ay_arr[slot] += ay; \
        az_arr[slot] += az; \
        if (!write_primary || mass_arr[slot] == 0.0) continue; \
        const double share = mass_arr[slot] / mp; \
        ax_arr[p_slot] -= ax * share; \
        ay_arr[p_slot] -= ay * share; \
        az_arr[p_slot] -= az * share; \
    } \
} \
\
static ATTR void add_oblateness_into_block_##SFX(const Body *bodies, size_t body_count, \
    const size_t *primaries, const BodyId *primary_ids, size_t p_count, const uint8_t *skip_targets) \
{ \
    bool has_moon[PHYSICS_OBLATE_BATCH]; \
    size_t first_moon[PHYSICS_OBLATE_BATCH], last_moon[PHYSICS_OBLATE_BATCH], moon_count[PHYSICS_OBLATE_BATCH]; \
    prescan_oblate_moons(bodies, skip_targets ? NULL : block_pid, body_count, primaries, primary_ids, p_count, \
        has_moon, first_moon, last_moon, moon_count); \
    for (size_t k = 0; k < p_count; ++k) { \
        if (!has_moon[k]) continue; \
        const size_t p = primaries[k]; \
        const Body *primary = &bodies[p]; \
        const double j2_coeff = 1.5 * primary->j2 * SOLAR_G * primary->mass_kg * primary->j2_radius_m * primary->j2_radius_m; \
        const double px = skip_targets ? primary->position_m.x : block_x[p]; \
        const double py = skip_targets ? primary->position_m.y : block_y[p]; \
        const double pz = skip_targets ? primary->position_m.z : block_z[p]; \
        const size_t first = first_moon[k], last = last_moon[k]; \
        if (!skip_targets && moon_count[k] == last - first + 1 && (p < first || p > last)) { \
            const size_t m = moon_count[k]; \
            compute_j2_block_##SFX(block_x + first, block_y + first, block_z + first, m, \
                px, py, pz, primary->pole, j2_coeff, j2_ax, j2_ay, j2_az); \
            accumulate_j2_into_slots_##SFX(block_ax, block_ay, block_az, block_mass, p, first, NULL, m); \
        } else if (!skip_targets) { \
            size_t m = 0; \
            for (size_t i = first; i <= last; ++i) { \
                if (i == p || block_pid[i] != primary_ids[k]) continue; \
                oblate_moon_indices[m] = i; \
                j2_x[m] = block_x[i]; \
                j2_y[m] = block_y[i]; \
                j2_z[m] = block_z[i]; \
                ++m; \
            } \
            compute_j2_block_##SFX(j2_x, j2_y, j2_z, m, px, py, pz, primary->pole, j2_coeff, j2_ax, j2_ay, j2_az); \
            accumulate_j2_into_slots_##SFX(block_ax, block_ay, block_az, block_mass, p, 0, oblate_moon_indices, m); \
        } else { \
            const size_t p_slot = orig_to_target_slot[p]; \
            const bool write_p = p_slot != (size_t)-1; \
            size_t m = 0; \
            for (size_t i = first; i <= last; ++i) { \
                if (i == p || bodies[i].parent_id != primary_ids[k]) continue; \
                if (skip_targets[i] && (!write_p || bodies[i].mass_kg == 0.0)) continue; \
                oblate_moon_indices[m] = i; \
                j2_x[m] = bodies[i].position_m.x; \
                j2_y[m] = bodies[i].position_m.y; \
                j2_z[m] = bodies[i].position_m.z; \
                ++m; \
            } \
            if (m == 0) continue; \
            compute_j2_block_##SFX(j2_x, j2_y, j2_z, m, px, py, pz, primary->pole, j2_coeff, j2_ax, j2_ay, j2_az); \
            for (size_t j = 0; j < m; ++j) { \
                const size_t idx = oblate_moon_indices[j]; \
                const double ax = j2_ax[j], ay = j2_ay[j], az = j2_az[j]; \
                const size_t m_slot = orig_to_target_slot[idx]; \
                if (m_slot != (size_t)-1) { \
                    block_ax[m_slot] += ax; \
                    block_ay[m_slot] += ay; \
                    block_az[m_slot] += az; \
                } \
                if (!write_p || bodies[idx].mass_kg == 0.0) continue; \
                const double share = bodies[idx].mass_kg / primary->mass_kg; \
                block_ax[p_slot] -= ax * share; \
                block_ay[p_slot] -= ay * share; \
                block_az[p_slot] -= az * share; \
            } \
        } \
    } \
} \
\
static ATTR void add_oblateness_general_##SFX(Body *bodies, size_t body_count, const uint8_t *skip_targets) \
{ \
    if (body_count < 2) return; \
    for (size_t p_cursor = 0; p_cursor < body_count; ) { \
        size_t primaries[PHYSICS_OBLATE_BATCH]; \
        BodyId primary_ids[PHYSICS_OBLATE_BATCH]; \
        bool has_moon[PHYSICS_OBLATE_BATCH]; \
        size_t first_moon[PHYSICS_OBLATE_BATCH], last_moon[PHYSICS_OBLATE_BATCH], moon_count[PHYSICS_OBLATE_BATCH]; \
        size_t p_count = 0; \
        while (p_cursor < body_count && p_count < PHYSICS_OBLATE_BATCH) { \
            if (is_valid_oblate_primary(&bodies[p_cursor])) { \
                primary_ids[p_count] = bodies[p_cursor].id; \
                primaries[p_count++] = p_cursor; \
            } \
            ++p_cursor; \
        } \
        if (p_count == 0) break; \
        prescan_oblate_moons(bodies, NULL, body_count, primaries, primary_ids, p_count, \
            has_moon, first_moon, last_moon, moon_count); \
        for (size_t k = 0; k < p_count; ++k) { \
            if (!has_moon[k]) continue; \
            const size_t p = primaries[k]; \
            Body *primary = &bodies[p]; \
            const BodyId primary_id = primary_ids[k]; \
            const bool write_p = !skip_targets || !skip_targets[p]; \
            const Vec3d pole = primary->pole; \
            const double radius = primary->j2_radius_m; \
            const double j2_coeff = 1.5 * primary->j2 * SOLAR_G * primary->mass_kg * radius * radius; \
            const double px = primary->position_m.x, py = primary->position_m.y, pz = primary->position_m.z; \
            const size_t end = last_moon[k] + 1; \
            for (size_t i = first_moon[k]; i < end; ) { \
                size_t m = 0; \
                for (; i < end && m < PHYSICS_TARGET_BLOCK; ++i) { \
                    if (i == p || bodies[i].parent_id != primary_id) continue; \
                    if (skip_targets && skip_targets[i] && (!write_p || bodies[i].mass_kg == 0.0)) continue; \
                    oblate_moon_indices[m] = i; \
                    j2_x[m] = bodies[i].position_m.x; \
                    j2_y[m] = bodies[i].position_m.y; \
                    j2_z[m] = bodies[i].position_m.z; \
                    ++m; \
                } \
                compute_j2_block_##SFX(j2_x, j2_y, j2_z, m, px, py, pz, pole, j2_coeff, j2_ax, j2_ay, j2_az); \
                for (size_t j = 0; j < m; ++j) { \
                    const size_t midx = oblate_moon_indices[j]; \
                    Body *moon = &bodies[midx]; \
                    double ax = j2_ax[j], ay = j2_ay[j], az = j2_az[j]; \
                    if (!skip_targets || !skip_targets[midx]) { \
                        moon->acceleration_mps2.x += ax; \
                        moon->acceleration_mps2.y += ay; \
                        moon->acceleration_mps2.z += az; \
                    } \
                    if (!write_p || moon->mass_kg == 0.0) continue; \
                    double share = moon->mass_kg / primary->mass_kg; \
                    primary->acceleration_mps2.x -= ax * share; \
                    primary->acceleration_mps2.y -= ay * share; \
                    primary->acceleration_mps2.z -= az * share; \
                } \
            } \
        } \
    } \
} \
\
static ATTR void compute_accelerations_masked_##SFX(Body *bodies, size_t body_count, const uint8_t *skip_targets) \
{ \
    if (body_count <= PHYSICS_TARGET_BLOCK) { \
        size_t primaries[PHYSICS_OBLATE_BATCH]; \
        BodyId primary_ids[PHYSICS_OBLATE_BATCH]; \
        size_t p_count = 0, massive_count = 0, target_count = 0; \
        bool oblate_overflow = false; \
        if (!skip_targets) { \
            target_count = body_count; \
            for (size_t i = 0; i < body_count; ++i) { \
                block_x[i] = bodies[i].position_m.x; \
                block_y[i] = bodies[i].position_m.y; \
                block_z[i] = bodies[i].position_m.z; \
                block_ax[i] = block_ay[i] = block_az[i] = 0.0; \
                block_pid[i] = bodies[i].parent_id; \
                double mass = bodies[i].mass_kg; \
                block_mass[i] = mass; \
                if (mass != 0.0) massive_indices[massive_count++] = i; \
                if (is_valid_oblate_primary(&bodies[i])) { \
                    if (p_count < PHYSICS_OBLATE_BATCH) { \
                        primary_ids[p_count] = bodies[i].id; \
                        primaries[p_count++] = i; \
                    } else { \
                        oblate_overflow = true; \
                    } \
                } \
            } \
            for (size_t m = 0; m < massive_count; ++m) { \
                const size_t j = massive_indices[m]; \
                accumulate_gravity_one_source_##SFX(block_x, block_y, block_z, \
                    block_ax, block_ay, block_az, body_count, \
                    block_x[j], block_y[j], block_z[j], SOLAR_G * block_mass[j]); \
            } \
            if (p_count > 0 && !oblate_overflow) \
                add_oblateness_into_block_##SFX(bodies, body_count, primaries, primary_ids, p_count, NULL); \
            for (size_t i = 0; i < body_count; ++i) \
                bodies[i].acceleration_mps2 = (Vec3d){block_ax[i], block_ay[i], block_az[i]}; \
            if (oblate_overflow) add_oblateness_general_##SFX(bodies, body_count, NULL); \
            return; \
        } \
        for (size_t i = 0; i < body_count; ++i) { \
            if (!skip_targets[i]) { \
                orig_to_target_slot[i] = target_count; \
                target_orig_indices[target_count] = i; \
                block_x[target_count] = bodies[i].position_m.x; \
                block_y[target_count] = bodies[i].position_m.y; \
                block_z[target_count] = bodies[i].position_m.z; \
                block_ax[target_count] = block_ay[target_count] = block_az[target_count] = 0.0; \
                ++target_count; \
            } else { \
                orig_to_target_slot[i] = (size_t)-1; \
            } \
            double mass = bodies[i].mass_kg; \
            if (mass != 0.0) { \
                src_x[massive_count] = bodies[i].position_m.x; \
                src_y[massive_count] = bodies[i].position_m.y; \
                src_z[massive_count] = bodies[i].position_m.z; \
                src_gm[massive_count] = SOLAR_G * mass; \
                ++massive_count; \
            } \
            if (is_valid_oblate_primary(&bodies[i])) { \
                if (p_count < PHYSICS_OBLATE_BATCH) { \
                    primary_ids[p_count] = bodies[i].id; \
                    primaries[p_count++] = i; \
                } else { \
                    oblate_overflow = true; \
                } \
            } \
        } \
        if (target_count == 0) return; \
        for (size_t m = 0; m < massive_count; ++m) { \
            accumulate_gravity_one_source_##SFX(block_x, block_y, block_z, \
                block_ax, block_ay, block_az, target_count, \
                src_x[m], src_y[m], src_z[m], src_gm[m]); \
        } \
        if (p_count > 0 && !oblate_overflow) \
            add_oblateness_into_block_##SFX(bodies, body_count, primaries, primary_ids, p_count, skip_targets); \
        for (size_t t = 0; t < target_count; ++t) { \
            bodies[target_orig_indices[t]].acceleration_mps2 = (Vec3d){block_ax[t], block_ay[t], block_az[t]}; \
        } \
        if (oblate_overflow) add_oblateness_general_##SFX(bodies, body_count, skip_targets); \
        return; \
    } \
\
    size_t *large_massive = malloc(body_count * sizeof(*large_massive)); \
    size_t large_massive_count = 0; \
    if (large_massive) { \
        for (size_t j = 0; j < body_count; ++j) { \
            if (bodies[j].mass_kg != 0.0) large_massive[large_massive_count++] = j; \
        } \
    } \
    for (size_t start = 0; start < body_count; start += PHYSICS_TARGET_BLOCK) { \
        const size_t raw_count = body_count - start < PHYSICS_TARGET_BLOCK ? body_count - start : PHYSICS_TARGET_BLOCK; \
        size_t count = 0; \
        for (size_t i = 0; i < raw_count; ++i) { \
            if (skip_targets && skip_targets[start + i]) continue; \
            target_orig_indices[count] = start + i; \
            block_x[count] = bodies[start + i].position_m.x; \
            block_y[count] = bodies[start + i].position_m.y; \
            block_z[count] = bodies[start + i].position_m.z; \
            block_ax[count] = block_ay[count] = block_az[count] = 0.0; \
            ++count; \
        } \
        if (count == 0) continue; \
        const size_t source_limit = large_massive ? large_massive_count : body_count; \
        for (size_t m = 0; m < source_limit; ++m) { \
            const size_t j = large_massive ? large_massive[m] : m; \
            if (!large_massive && bodies[j].mass_kg == 0.0) continue; \
            accumulate_gravity_one_source_##SFX(block_x, block_y, block_z, \
                block_ax, block_ay, block_az, count, \
                bodies[j].position_m.x, bodies[j].position_m.y, bodies[j].position_m.z, \
                SOLAR_G * bodies[j].mass_kg); \
        } \
        for (size_t t = 0; t < count; ++t) { \
            size_t orig = skip_targets ? target_orig_indices[t] : start + t; \
            bodies[orig].acceleration_mps2 = (Vec3d){block_ax[t], block_ay[t], block_az[t]}; \
        } \
    } \
    free(large_massive); \
    add_oblateness_general_##SFX(bodies, body_count, skip_targets); \
} \
\
static ATTR void verlet_batch_step_##SFX(double dt_seconds, uint64_t ticks_before, size_t step_count, bool subcycle_active) \
{ \
    const double half_dt = 0.5 * dt_seconds; \
    const double half_H = 0.5 * ((double)PHYSICS_SUBCYCLE_RATIO * dt_seconds); \
    const size_t n_total = batch_body_count; \
    const size_t n_fast = batch_fast_count; \
    const size_t fast_limit = subcycle_active ? n_fast : n_total; \
    for (size_t s = 0; s < step_count; ++s) { \
        const uint64_t rem = subcycle_active ? ((ticks_before + s) % PHYSICS_SUBCYCLE_RATIO) : 0; \
        if (subcycle_active && rem == 0) { \
            for (size_t i = n_fast; i < n_total; ++i) { \
                if (batch_fixed[i]) continue; \
                batch_vx[i] += batch_ax[i] * half_H; \
                batch_vy[i] += batch_ay[i] * half_H; \
                batch_vz[i] += batch_az[i] * half_H; \
            } \
        } \
        for (size_t i = 0; i < fast_limit; ++i) { \
            if (batch_fixed[i]) continue; \
            batch_vx[i] += batch_ax[i] * half_dt; \
            batch_vy[i] += batch_ay[i] * half_dt; \
            batch_vz[i] += batch_az[i] * half_dt; \
            batch_x[i] += batch_vx[i] * dt_seconds; \
            batch_y[i] += batch_vy[i] * dt_seconds; \
            batch_z[i] += batch_vz[i] * dt_seconds; \
        } \
        if (subcycle_active) { \
            for (size_t i = n_fast; i < n_total; ++i) { \
                if (batch_fixed[i]) continue; \
                batch_x[i] += batch_vx[i] * dt_seconds; \
                batch_y[i] += batch_vy[i] * dt_seconds; \
                batch_z[i] += batch_vz[i] * dt_seconds; \
            } \
        } \
        const bool eval_slow = !subcycle_active || (rem + 1 == PHYSICS_SUBCYCLE_RATIO); \
        const size_t accel_targets = eval_slow ? n_total : n_fast; \
        for (size_t i = 0; i < accel_targets; ++i) { \
            batch_ax[i] = 0.0; \
            batch_ay[i] = 0.0; \
            batch_az[i] = 0.0; \
        } \
        for (size_t m = 0; m < batch_massive_count; ++m) { \
            const size_t j = batch_massive_soa[m]; \
            accumulate_gravity_one_source_##SFX(batch_x, batch_y, batch_z, \
                batch_ax, batch_ay, batch_az, accel_targets, \
                batch_x[j], batch_y[j], batch_z[j], batch_gm[j]); \
        } \
        for (size_t k = 0; k < batch_oblate_count; ++k) { \
            const size_t fm_count = batch_fast_moon_count[k]; \
            const size_t sm_count = eval_slow ? batch_slow_moon_count[k] : 0; \
            if (fm_count == 0 && sm_count == 0) continue; \
            const size_t p_soa = batch_p_soa[k]; \
            const double px = batch_x[p_soa], py = batch_y[p_soa], pz = batch_z[p_soa]; \
            const Vec3d pole = batch_p_pole[k]; \
            const double j2_coeff = batch_p_j2_coeff[k]; \
            if (fm_count > 0) { \
                const size_t start = batch_fast_moon_start[k]; \
                if (batch_fast_moon_contig[k]) { \
                    const size_t first = batch_fast_moons_soa[start]; \
                    compute_j2_block_##SFX(batch_x + first, batch_y + first, batch_z + first, fm_count, \
                        px, py, pz, pole, j2_coeff, j2_ax, j2_ay, j2_az); \
                    accumulate_j2_into_slots_##SFX(batch_ax, batch_ay, batch_az, batch_mass, p_soa, first, NULL, fm_count); \
                } else { \
                    const size_t *indices = batch_fast_moons_soa + start; \
                    for (size_t j = 0; j < fm_count; ++j) { \
                        size_t slot = indices[j]; \
                        j2_x[j] = batch_x[slot]; \
                        j2_y[j] = batch_y[slot]; \
                        j2_z[j] = batch_z[slot]; \
                    } \
                    compute_j2_block_##SFX(j2_x, j2_y, j2_z, fm_count, \
                        px, py, pz, pole, j2_coeff, j2_ax, j2_ay, j2_az); \
                    accumulate_j2_into_slots_##SFX(batch_ax, batch_ay, batch_az, batch_mass, p_soa, 0, indices, fm_count); \
                } \
            } \
            if (sm_count > 0) { \
                const size_t start = batch_slow_moon_start[k]; \
                if (batch_slow_moon_contig[k]) { \
                    const size_t first = batch_slow_moons_soa[start]; \
                    compute_j2_block_##SFX(batch_x + first, batch_y + first, batch_z + first, sm_count, \
                        px, py, pz, pole, j2_coeff, j2_ax, j2_ay, j2_az); \
                    accumulate_j2_into_slots_##SFX(batch_ax, batch_ay, batch_az, batch_mass, p_soa, first, NULL, sm_count); \
                } else { \
                    const size_t *indices = batch_slow_moons_soa + start; \
                    for (size_t j = 0; j < sm_count; ++j) { \
                        size_t slot = indices[j]; \
                        j2_x[j] = batch_x[slot]; \
                        j2_y[j] = batch_y[slot]; \
                        j2_z[j] = batch_z[slot]; \
                    } \
                    compute_j2_block_##SFX(j2_x, j2_y, j2_z, sm_count, \
                        px, py, pz, pole, j2_coeff, j2_ax, j2_ay, j2_az); \
                    accumulate_j2_into_slots_##SFX(batch_ax, batch_ay, batch_az, batch_mass, p_soa, 0, indices, sm_count); \
                } \
            } \
        } \
        for (size_t i = 0; i < fast_limit; ++i) { \
            if (batch_fixed[i]) continue; \
            batch_vx[i] += batch_ax[i] * half_dt; \
            batch_vy[i] += batch_ay[i] * half_dt; \
            batch_vz[i] += batch_az[i] * half_dt; \
        } \
        if (subcycle_active && rem + 1 == PHYSICS_SUBCYCLE_RATIO) { \
            for (size_t i = n_fast; i < n_total; ++i) { \
                if (batch_fixed[i]) continue; \
                batch_vx[i] += batch_ax[i] * half_H; \
                batch_vy[i] += batch_ay[i] * half_H; \
                batch_vz[i] += batch_az[i] * half_H; \
            } \
        } \
    } \
}

DEFINE_SOLAR_PHYSICS_KERNELS(base, )
#if defined(SOLAR_HAVE_X86_SIMD_DISPATCH)
DEFINE_SOLAR_PHYSICS_KERNELS(avx2, __attribute__((target("avx2"))))
DEFINE_SOLAR_PHYSICS_KERNELS(avx512f, __attribute__((target("avx512f"))))
#endif

typedef void (*SolarComputeAccelFn)(Body *bodies, size_t body_count, const uint8_t *skip_targets);
typedef void (*SolarVerletBatchStepFn)(double dt_seconds, uint64_t ticks_before, size_t step_count, bool subcycle_active);

static SolarComputeAccelFn active_compute_accel = NULL;
static SolarVerletBatchStepFn active_batch_step = NULL;

static void init_simd_dispatch(void)
{
#if defined(SOLAR_HAVE_X86_SIMD_DISPATCH)
    if (__builtin_cpu_supports("avx512f")) {
        active_compute_accel = compute_accelerations_masked_avx512f;
        active_batch_step = verlet_batch_step_avx512f;
        return;
    }
    if (__builtin_cpu_supports("avx2")) {
        active_compute_accel = compute_accelerations_masked_avx2;
        active_batch_step = verlet_batch_step_avx2;
        return;
    }
#endif
    active_compute_accel = compute_accelerations_masked_base;
    active_batch_step = verlet_batch_step_base;
}

void physics_compute_accelerations_masked(Body *bodies, size_t body_count, const uint8_t *skip_targets)
{
    if (!active_compute_accel) init_simd_dispatch();
    active_compute_accel(bodies, body_count, skip_targets);
}

void physics_compute_accelerations(Body *bodies, size_t body_count)
{
    physics_compute_accelerations_masked(bodies, body_count, NULL);
}

void physics_verlet_batch_begin(const Body *bodies, size_t body_count, const uint8_t *slow_mask)
{
    if (body_count > PHYSICS_TARGET_BLOCK) {
        batch_body_count = 0;
        return;
    }

    size_t fast_n = 0;
    for (size_t i = 0; i < body_count; ++i) {
        if (!slow_mask || !slow_mask[i]) ++fast_n;
    }
    batch_body_count = body_count;
    batch_fast_count = fast_n;
    batch_massive_count = 0;
    batch_oblate_count = 0;

    size_t fast_slot = 0;
    size_t slow_slot = fast_n;
    size_t orig_to_soa[PHYSICS_TARGET_BLOCK];
    BodyId p_ids[PHYSICS_TARGET_BLOCK];
    size_t p_orig[PHYSICS_TARGET_BLOCK];

    for (size_t i = 0; i < body_count; ++i) {
        const size_t slot = (!slow_mask || !slow_mask[i]) ? fast_slot++ : slow_slot++;
        orig_to_soa[i] = slot;
        batch_soa_to_orig[slot] = i;
        batch_x[slot] = bodies[i].position_m.x;
        batch_y[slot] = bodies[i].position_m.y;
        batch_z[slot] = bodies[i].position_m.z;
        batch_vx[slot] = bodies[i].velocity_mps.x;
        batch_vy[slot] = bodies[i].velocity_mps.y;
        batch_vz[slot] = bodies[i].velocity_mps.z;
        batch_ax[slot] = bodies[i].acceleration_mps2.x;
        batch_ay[slot] = bodies[i].acceleration_mps2.y;
        batch_az[slot] = bodies[i].acceleration_mps2.z;
        batch_mass[slot] = bodies[i].mass_kg;
        batch_gm[slot] = SOLAR_G * bodies[i].mass_kg;
        batch_fixed[slot] = bodies[i].fixed ? 1 : 0;
        if (bodies[i].mass_kg != 0.0) {
            batch_massive_soa[batch_massive_count++] = slot;
        }
        if (is_valid_oblate_primary(&bodies[i])) {
            size_t k = batch_oblate_count++;
            batch_p_soa[k] = slot;
            p_orig[k] = i;
            p_ids[k] = bodies[i].id;
            batch_p_pole[k] = bodies[i].pole;
            batch_p_j2_coeff[k] = 1.5 * bodies[i].j2 * SOLAR_G * bodies[i].mass_kg *
                bodies[i].j2_radius_m * bodies[i].j2_radius_m;
        }
    }

    size_t fm_cursor = 0;
    size_t sm_cursor = 0;
    for (size_t k = 0; k < batch_oblate_count; ++k) {
        const size_t po = p_orig[k];
        const BodyId pid = p_ids[k];
        batch_fast_moon_start[k] = fm_cursor;
        batch_fast_moon_count[k] = 0;
        batch_fast_moon_contig[k] = true;
        batch_slow_moon_start[k] = sm_cursor;
        batch_slow_moon_count[k] = 0;
        batch_slow_moon_contig[k] = true;
        for (size_t i = 0; i < body_count; ++i) {
            if (i == po || bodies[i].parent_id != pid) continue;
            const size_t slot = orig_to_soa[i];
            if (slot < fast_n) {
                if (batch_fast_moon_count[k] > 0 && slot != batch_fast_moons_soa[fm_cursor - 1] + 1) {
                    batch_fast_moon_contig[k] = false;
                }
                batch_fast_moons_soa[fm_cursor++] = slot;
                ++batch_fast_moon_count[k];
            } else {
                if (batch_slow_moon_count[k] > 0 && slot != batch_slow_moons_soa[sm_cursor - 1] + 1) {
                    batch_slow_moon_contig[k] = false;
                }
                batch_slow_moons_soa[sm_cursor++] = slot;
                ++batch_slow_moon_count[k];
            }
        }
    }
}

void physics_verlet_batch_step(double dt_seconds, uint64_t ticks_before, size_t step_count, bool subcycle_active)
{
    if (batch_body_count == 0 || step_count == 0) return;
    if (!active_batch_step) init_simd_dispatch();
    active_batch_step(dt_seconds, ticks_before, step_count, subcycle_active);
}

void physics_verlet_batch_sync_positions(Body *bodies, size_t body_count)
{
    size_t limit = body_count < batch_body_count ? body_count : batch_body_count;
    for (size_t i = 0; i < batch_body_count; ++i) {
        size_t orig = batch_soa_to_orig[i];
        if (orig < limit) {
            bodies[orig].position_m = (Vec3d){batch_x[i], batch_y[i], batch_z[i]};
        }
    }
}

void physics_verlet_batch_end(Body *bodies, size_t body_count)
{
    size_t limit = body_count < batch_body_count ? body_count : batch_body_count;
    for (size_t i = 0; i < batch_body_count; ++i) {
        size_t orig = batch_soa_to_orig[i];
        if (orig < limit) {
            bodies[orig].position_m = (Vec3d){batch_x[i], batch_y[i], batch_z[i]};
            bodies[orig].velocity_mps = (Vec3d){batch_vx[i], batch_vy[i], batch_vz[i]};
            bodies[orig].acceleration_mps2 = (Vec3d){batch_ax[i], batch_ay[i], batch_az[i]};
        }
    }
    batch_body_count = 0;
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
