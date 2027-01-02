#include "physics.h"

#include <math.h>
#include <stdlib.h>

#include "constants.h"

#if !defined(PLATFORM_WEB) && !defined(__wasm__) && (defined(__x86_64__) || defined(_M_X64)) && (defined(__GNUC__) || defined(__clang__))
#define SOLAR_HAVE_X86_SIMD_DISPATCH 1
#include <immintrin.h>
#endif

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
#define PHYSICS_BATCH_CAP (PHYSICS_TARGET_BLOCK + 16)

static _Alignas(64) double block_x[PHYSICS_BATCH_CAP], block_y[PHYSICS_BATCH_CAP], block_z[PHYSICS_BATCH_CAP];
static _Alignas(64) double block_ax[PHYSICS_BATCH_CAP], block_ay[PHYSICS_BATCH_CAP], block_az[PHYSICS_BATCH_CAP];
static _Alignas(64) double j2_x[PHYSICS_TARGET_BLOCK], j2_y[PHYSICS_TARGET_BLOCK], j2_z[PHYSICS_TARGET_BLOCK];
static _Alignas(64) double j2_ax[PHYSICS_TARGET_BLOCK], j2_ay[PHYSICS_TARGET_BLOCK], j2_az[PHYSICS_TARGET_BLOCK];
static _Alignas(64) double src_x[PHYSICS_TARGET_BLOCK], src_y[PHYSICS_TARGET_BLOCK], src_z[PHYSICS_TARGET_BLOCK];
static _Alignas(64) double src_gm[PHYSICS_TARGET_BLOCK];
static double block_mass[PHYSICS_TARGET_BLOCK];
static BodyId block_pid[PHYSICS_TARGET_BLOCK];
static size_t oblate_moon_indices[PHYSICS_TARGET_BLOCK];
static size_t target_orig_indices[PHYSICS_TARGET_BLOCK];
static size_t orig_to_target_slot[PHYSICS_TARGET_BLOCK];
static Vec3d pn_vhalf_scratch[PHYSICS_TARGET_BLOCK];
static Vec3d pn_anewton_scratch[PHYSICS_TARGET_BLOCK];

/* Persistent SoA state for uninterrupted Verlet/Yoshida-4 batches (<= 512
 * bodies). Massive bodies are packed contiguously in [0, batch_massive_count)
 * in ascending original order (zero source indirection, exact summation order),
 * massless fast bodies in [batch_massive_count, batch_fast_count), 8-aligned
 * padding in [batch_fast_count, batch_slow_start), slow subcycled bodies in
 * [batch_slow_start, batch_slow_end), and trailing 8-aligned padding to
 * batch_slow_padded. Every SIMD gravity loop runs over multiples of 8 with no
 * scalar tail and keeps target positions/accelerations in registers. */
static size_t batch_body_count = 0;
static size_t batch_massive_count = 0;
static size_t batch_fast_count = 0;
static size_t batch_fast_padded = 0;
static size_t batch_slow_start = 0;
static size_t batch_slow_end = 0;
static size_t batch_slow_padded = 0;
static size_t batch_oblate_count = 0;
static size_t batch_fast_move_start = 0;
static bool batch_fast_has_mid_fixed = false;
static bool batch_slow_has_fixed = false;
static _Alignas(64) double batch_x[PHYSICS_BATCH_CAP], batch_y[PHYSICS_BATCH_CAP], batch_z[PHYSICS_BATCH_CAP];
static _Alignas(64) double batch_vx[PHYSICS_BATCH_CAP], batch_vy[PHYSICS_BATCH_CAP], batch_vz[PHYSICS_BATCH_CAP];
static _Alignas(64) double batch_ax[PHYSICS_BATCH_CAP], batch_ay[PHYSICS_BATCH_CAP], batch_az[PHYSICS_BATCH_CAP];
static _Alignas(64) double batch_prev_x[PHYSICS_BATCH_CAP], batch_prev_y[PHYSICS_BATCH_CAP], batch_prev_z[PHYSICS_BATCH_CAP];
static double batch_mass[PHYSICS_BATCH_CAP];
static double batch_gm[PHYSICS_BATCH_CAP];
static double batch_radius[PHYSICS_BATCH_CAP];
static uint8_t batch_fixed[PHYSICS_BATCH_CAP];
static size_t batch_soa_to_orig[PHYSICS_BATCH_CAP];
static size_t batch_orig_to_soa[PHYSICS_TARGET_BLOCK];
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

static inline bool batch_pair_contact(size_t i, size_t j)
{
    const double contact = batch_radius[i] + batch_radius[j];
    if (!(contact > 0.0)) return false;
    const double d0x = batch_prev_x[j] - batch_prev_x[i], d1x = batch_x[j] - batch_x[i];
    if ((d0x > contact && d1x > contact) || (d0x < -contact && d1x < -contact)) return false;
    const double d0y = batch_prev_y[j] - batch_prev_y[i], d1y = batch_y[j] - batch_y[i];
    if ((d0y > contact && d1y > contact) || (d0y < -contact && d1y < -contact)) return false;
    const double d0z = batch_prev_z[j] - batch_prev_z[i], d1z = batch_z[j] - batch_z[i];
    if ((d0z > contact && d1z > contact) || (d0z < -contact && d1z < -contact)) return false;
    Vec3d d0 = {d0x, d0y, d0z};
    Vec3d sweep = {d1x - d0x, d1y - d0y, d1z - d0z};
    double len2 = vec3d_length_squared(sweep);
    double s = len2 > 0.0 ? -vec3d_dot(d0, sweep) / len2 : 0.0;
    s = fmin(1.0, fmax(0.0, s));
    return vec3d_length(vec3d_add(d0, vec3d_scale(sweep, s))) < contact;
}

/* Exact swept-sphere contact test in SoA layout with AABB early rejection.
 * Matches collision_contact_during_step() down to the exact boundary formula. */
static bool batch_check_swept_contact(size_t n_fast, size_t slow_start, size_t slow_end)
{
    for (size_t i = 0; i < n_fast; ++i) {
        for (size_t j = i + 1; j < n_fast; ++j) {
            if (batch_pair_contact(i, j)) return true;
        }
        for (size_t j = slow_start; j < slow_end; ++j) {
            if (batch_pair_contact(i, j)) return true;
        }
    }
    for (size_t i = slow_start; i < slow_end; ++i) {
        for (size_t j = i + 1; j < slow_end; ++j) {
            if (batch_pair_contact(i, j)) return true;
        }
    }
    return false;
}

static inline void batch_update_track_after_step(PhysicsBatchTrack *track, uint64_t completed_tick,
    bool check_contact, size_t n_fast, size_t slow_start, size_t slow_end,
    size_t sub_soa, size_t par_soa)
{
    if (check_contact && batch_check_swept_contact(n_fast, slow_start, slow_end)) {
        track->contact_tick = completed_tick;
    }
    if (sub_soa != (size_t)-1) {
        double dx = par_soa != (size_t)-1 ? batch_x[sub_soa] - batch_x[par_soa] : batch_x[sub_soa];
        double dy = par_soa != (size_t)-1 ? batch_y[sub_soa] - batch_y[par_soa] : batch_y[sub_soa];
        double dz = par_soa != (size_t)-1 ? batch_z[sub_soa] - batch_z[par_soa] : batch_z[sub_soa];
        double d2 = dx * dx + dy * dy + dz * dz;
        if (d2 < track->min_dist_sq) track->min_dist_sq = d2;
    }
}

/* Pre-scan which oblate primaries in [0, p_count) actually own at least one
 * moon so moonless primaries (5 of 6 in saturn-system) are skipped at once.
 * Reads contiguous `pids_by_body` when available or `bodies[i].parent_id`. */
static void prescan_oblate_moons(const Body *bodies, const BodyId *pids_by_body, size_t body_count,
    const size_t *primaries, const BodyId *primary_ids, size_t p_count,
    bool *has_moon, size_t *first_moon, size_t *last_moon, size_t *moon_count)
{
    bool has_dup_id = false;
    for (size_t k = 0; k < p_count; ++k) {
        has_moon[k] = false;
        first_moon[k] = body_count;
        last_moon[k] = 0;
        moon_count[k] = 0;
        for (size_t j = 0; j < k && !has_dup_id; ++j) {
            if (primary_ids[j] == primary_ids[k]) has_dup_id = true;
        }
    }
    size_t last_k = 0;
    for (size_t i = 0; i < body_count; ++i) {
        const BodyId pid = pids_by_body ? pids_by_body[i] : bodies[i].parent_id;
        if (pid == BODY_ID_NONE || pid == BODY_ID_UNKNOWN) continue;
        if (!has_dup_id && pid == primary_ids[last_k] && i != primaries[last_k]) {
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
                if (!has_dup_id) break;
            }
        }
    }
}

/* Portable 4-source-unrolled contiguous gravity kernel for 2-wide SIMD
 * (WASM -msimd128, ARM64 NEON, x86-64 SSE2): target_begin and target_end_padded
 * are multiples of 2 so vectorizers emit zero scalar tail loops without wasting
 * padded lanes on small 2-to-4 body lessons, while keeping 4x lower ax/ay/az
 * memory traffic and pipelined independent sqrt/div chains. */
static inline void compute_gravity_strips_base(
    const double *tx, const double *ty, const double *tz,
    double * restrict tax, double * restrict tay, double * restrict taz,
    size_t target_begin, size_t target_end_padded,
    const double *sx_arr, const double *sy_arr, const double *sz_arr,
    const double *sgm_arr, size_t source_count)
{
    const size_t n = (target_end_padded - target_begin) & ~(size_t)1u;
    const double *bx = tx + target_begin, *by = ty + target_begin, *bz = tz + target_begin;
    double * restrict bax = tax + target_begin, * restrict bay = tay + target_begin, * restrict baz = taz + target_begin;
    for (size_t i = 0; i < n; ++i) {
        bax[i] = 0.0; bay[i] = 0.0; baz[i] = 0.0;
    }
    size_t m = 0;
    for (; m + 4 <= source_count; m += 4) {
        const double sx0 = sx_arr[m], sy0 = sy_arr[m], sz0 = sz_arr[m], gm0 = sgm_arr[m];
        const double sx1 = sx_arr[m + 1], sy1 = sy_arr[m + 1], sz1 = sz_arr[m + 1], gm1 = sgm_arr[m + 1];
        const double sx2 = sx_arr[m + 2], sy2 = sy_arr[m + 2], sz2 = sz_arr[m + 2], gm2 = sgm_arr[m + 2];
        const double sx3 = sx_arr[m + 3], sy3 = sy_arr[m + 3], sz3 = sz_arr[m + 3], gm3 = sgm_arr[m + 3];
        for (size_t i = 0; i < n; ++i) {
            const double lx = bx[i], ly = by[i], lz = bz[i];
            double ax = bax[i], ay = bay[i], az = baz[i];
            {
                double x = sx0 - lx, y = sy0 - ly, z = sz0 - lz;
                double r2 = x * x + y * y + z * z;
                bool pos = r2 > 0.0;
                double s2 = pos ? r2 : 1.0;
                double sc = pos ? gm0 / (s2 * sqrt(s2)) : 0.0;
                ax += x * sc; ay += y * sc; az += z * sc;
            }
            {
                double x = sx1 - lx, y = sy1 - ly, z = sz1 - lz;
                double r2 = x * x + y * y + z * z;
                bool pos = r2 > 0.0;
                double s2 = pos ? r2 : 1.0;
                double sc = pos ? gm1 / (s2 * sqrt(s2)) : 0.0;
                ax += x * sc; ay += y * sc; az += z * sc;
            }
            {
                double x = sx2 - lx, y = sy2 - ly, z = sz2 - lz;
                double r2 = x * x + y * y + z * z;
                bool pos = r2 > 0.0;
                double s2 = pos ? r2 : 1.0;
                double sc = pos ? gm2 / (s2 * sqrt(s2)) : 0.0;
                ax += x * sc; ay += y * sc; az += z * sc;
            }
            {
                double x = sx3 - lx, y = sy3 - ly, z = sz3 - lz;
                double r2 = x * x + y * y + z * z;
                bool pos = r2 > 0.0;
                double s2 = pos ? r2 : 1.0;
                double sc = pos ? gm3 / (s2 * sqrt(s2)) : 0.0;
                ax += x * sc; ay += y * sc; az += z * sc;
            }
            bax[i] = ax; bay[i] = ay; baz[i] = az;
        }
    }
    for (; m < source_count; ++m) {
        const double sx = sx_arr[m], sy = sy_arr[m], sz = sz_arr[m], gm = sgm_arr[m];
        for (size_t i = 0; i < n; ++i) {
            double x = sx - bx[i], y = sy - by[i], z = sz - bz[i];
            double r2 = x * x + y * y + z * z;
            bool pos = r2 > 0.0;
            double s2 = pos ? r2 : 1.0;
            double sc = pos ? gm / (s2 * sqrt(s2)) : 0.0;
            bax[i] += x * sc; bay[i] += y * sc; baz[i] += z * sc;
        }
    }
}

#if defined(SOLAR_HAVE_X86_SIMD_DISPATCH)
/* Register-blocked AVX2 kernel (4 doubles per strip): target positions and
 * accumulators live in 6 YMM registers for the entire source loop (zero
 * inner-loop ax/ay/az memory traffic, zero scalar tail, exact IEEE order). */
static inline __attribute__((target("avx2"))) void compute_gravity_strips_avx2(
    const double *tx, const double *ty, const double *tz,
    double * restrict tax, double * restrict tay, double * restrict taz,
    size_t target_begin, size_t target_end_padded,
    const double *sx_arr, const double *sy_arr, const double *sz_arr,
    const double *sgm_arr, size_t source_count)
{
    const __m256d zero = _mm256_setzero_pd();
    const __m256d one = _mm256_set1_pd(1.0);
    for (size_t i = target_begin; i < target_end_padded; i += 4) {
        const __m256d lx = _mm256_load_pd(tx + i);
        const __m256d ly = _mm256_load_pd(ty + i);
        const __m256d lz = _mm256_load_pd(tz + i);
        __m256d lax = zero, lay = zero, laz = zero;
        for (size_t m = 0; m < source_count; ++m) {
            const __m256d sx = _mm256_set1_pd(sx_arr[m]);
            const __m256d sy = _mm256_set1_pd(sy_arr[m]);
            const __m256d sz = _mm256_set1_pd(sz_arr[m]);
            const __m256d gm = _mm256_set1_pd(sgm_arr[m]);
            const __m256d x = _mm256_sub_pd(sx, lx);
            const __m256d y = _mm256_sub_pd(sy, ly);
            const __m256d z = _mm256_sub_pd(sz, lz);
            const __m256d r2 = _mm256_add_pd(_mm256_add_pd(_mm256_mul_pd(x, x), _mm256_mul_pd(y, y)),
                _mm256_mul_pd(z, z));
            const __m256d pos = _mm256_cmp_pd(r2, zero, _CMP_GT_OQ);
            const __m256d safe_r2 = _mm256_blendv_pd(one, r2, pos);
            const __m256d r3 = _mm256_mul_pd(safe_r2, _mm256_sqrt_pd(safe_r2));
            const __m256d scale = _mm256_and_pd(pos, _mm256_div_pd(gm, r3));
            lax = _mm256_add_pd(lax, _mm256_mul_pd(x, scale));
            lay = _mm256_add_pd(lay, _mm256_mul_pd(y, scale));
            laz = _mm256_add_pd(laz, _mm256_mul_pd(z, scale));
        }
        _mm256_store_pd(tax + i, lax);
        _mm256_store_pd(tay + i, lay);
        _mm256_store_pd(taz + i, laz);
    }
}

/* Register-blocked AVX-512F kernel (2x8 = 16 targets in flight per source to
 * hide vsqrtpd/vdivpd latency across 12 live ZMM registers, plus 1x8 tail):
 * zero inner-loop ax/ay/az memory ops, zero target reloads, zero scalar tail,
 * exact IEEE ascending source summation order. */
static inline __attribute__((target("avx512f"))) void compute_gravity_strips_avx512f(
    const double *tx, const double *ty, const double *tz,
    double * restrict tax, double * restrict tay, double * restrict taz,
    size_t target_begin, size_t target_end_padded,
    const double *sx_arr, const double *sy_arr, const double *sz_arr,
    const double *sgm_arr, size_t source_count)
{
    const __m512d zero = _mm512_setzero_pd();
    const __m512d one = _mm512_set1_pd(1.0);
    size_t i = target_begin;
    for (; i + 16 <= target_end_padded; i += 16) {
        const __m512d lx0 = _mm512_load_pd(tx + i);
        const __m512d ly0 = _mm512_load_pd(ty + i);
        const __m512d lz0 = _mm512_load_pd(tz + i);
        const __m512d lx1 = _mm512_load_pd(tx + i + 8);
        const __m512d ly1 = _mm512_load_pd(ty + i + 8);
        const __m512d lz1 = _mm512_load_pd(tz + i + 8);
        __m512d lax0 = zero, lay0 = zero, laz0 = zero;
        __m512d lax1 = zero, lay1 = zero, laz1 = zero;
        for (size_t m = 0; m < source_count; ++m) {
            const __m512d sx = _mm512_set1_pd(sx_arr[m]);
            const __m512d sy = _mm512_set1_pd(sy_arr[m]);
            const __m512d sz = _mm512_set1_pd(sz_arr[m]);
            const __m512d gm = _mm512_set1_pd(sgm_arr[m]);

            const __m512d x0 = _mm512_sub_pd(sx, lx0);
            const __m512d y0 = _mm512_sub_pd(sy, ly0);
            const __m512d z0 = _mm512_sub_pd(sz, lz0);
            const __m512d x1 = _mm512_sub_pd(sx, lx1);
            const __m512d y1 = _mm512_sub_pd(sy, ly1);
            const __m512d z1 = _mm512_sub_pd(sz, lz1);

            const __m512d r20 = _mm512_add_pd(_mm512_add_pd(_mm512_mul_pd(x0, x0), _mm512_mul_pd(y0, y0)),
                _mm512_mul_pd(z0, z0));
            const __m512d r21 = _mm512_add_pd(_mm512_add_pd(_mm512_mul_pd(x1, x1), _mm512_mul_pd(y1, y1)),
                _mm512_mul_pd(z1, z1));

            const __mmask8 pos0 = _mm512_cmp_pd_mask(r20, zero, _CMP_GT_OQ);
            const __mmask8 pos1 = _mm512_cmp_pd_mask(r21, zero, _CMP_GT_OQ);

            const __m512d safe0 = _mm512_mask_mov_pd(one, pos0, r20);
            const __m512d safe1 = _mm512_mask_mov_pd(one, pos1, r21);

            const __m512d r30 = _mm512_mul_pd(safe0, _mm512_sqrt_pd(safe0));
            const __m512d r31 = _mm512_mul_pd(safe1, _mm512_sqrt_pd(safe1));

            const __m512d sc0 = _mm512_maskz_div_pd(pos0, gm, r30);
            const __m512d sc1 = _mm512_maskz_div_pd(pos1, gm, r31);

            lax0 = _mm512_add_pd(lax0, _mm512_mul_pd(x0, sc0));
            lay0 = _mm512_add_pd(lay0, _mm512_mul_pd(y0, sc0));
            laz0 = _mm512_add_pd(laz0, _mm512_mul_pd(z0, sc0));
            lax1 = _mm512_add_pd(lax1, _mm512_mul_pd(x1, sc1));
            lay1 = _mm512_add_pd(lay1, _mm512_mul_pd(y1, sc1));
            laz1 = _mm512_add_pd(laz1, _mm512_mul_pd(z1, sc1));
        }
        _mm512_store_pd(tax + i, lax0);
        _mm512_store_pd(tay + i, lay0);
        _mm512_store_pd(taz + i, laz0);
        _mm512_store_pd(tax + i + 8, lax1);
        _mm512_store_pd(tay + i + 8, lay1);
        _mm512_store_pd(taz + i + 8, laz1);
    }
    for (; i < target_end_padded; i += 8) {
        const __m512d lx = _mm512_load_pd(tx + i);
        const __m512d ly = _mm512_load_pd(ty + i);
        const __m512d lz = _mm512_load_pd(tz + i);
        __m512d lax = zero, lay = zero, laz = zero;
        for (size_t m = 0; m < source_count; ++m) {
            const __m512d sx = _mm512_set1_pd(sx_arr[m]);
            const __m512d sy = _mm512_set1_pd(sy_arr[m]);
            const __m512d sz = _mm512_set1_pd(sz_arr[m]);
            const __m512d gm = _mm512_set1_pd(sgm_arr[m]);
            const __m512d x = _mm512_sub_pd(sx, lx);
            const __m512d y = _mm512_sub_pd(sy, ly);
            const __m512d z = _mm512_sub_pd(sz, lz);
            const __m512d r2 = _mm512_add_pd(_mm512_add_pd(_mm512_mul_pd(x, x), _mm512_mul_pd(y, y)),
                _mm512_mul_pd(z, z));
            const __mmask8 pos = _mm512_cmp_pd_mask(r2, zero, _CMP_GT_OQ);
            const __m512d safe = _mm512_mask_mov_pd(one, pos, r2);
            const __m512d r3 = _mm512_mul_pd(safe, _mm512_sqrt_pd(safe));
            const __m512d sc = _mm512_maskz_div_pd(pos, gm, r3);
            lax = _mm512_add_pd(lax, _mm512_mul_pd(x, sc));
            lay = _mm512_add_pd(lay, _mm512_mul_pd(y, sc));
            laz = _mm512_add_pd(laz, _mm512_mul_pd(z, sc));
        }
        _mm512_store_pd(tax + i, lax);
        _mm512_store_pd(tay + i, lay);
        _mm512_store_pd(taz + i, laz);
    }
}
#endif

/* Parameterized SoA kernels so portable base, x86-64 AVX2, and x86-64 AVX-512F
 * variants compile the exact same C11 IEEE math with no code duplication. */
#define DEFINE_SOLAR_PHYSICS_KERNELS(SFX, ATTR, ALIGN) \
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
static inline ATTR void batch_eval_accelerations_##SFX(bool eval_fast, bool eval_slow) \
{ \
    const size_t t_begin = eval_fast ? 0 : batch_slow_start; \
    const size_t t_end = eval_slow ? batch_slow_padded : batch_fast_padded; \
    if (t_begin < t_end) { \
        compute_gravity_strips_##SFX(batch_x, batch_y, batch_z, \
            batch_ax, batch_ay, batch_az, t_begin, t_end, \
            batch_x, batch_y, batch_z, batch_gm, batch_massive_count); \
    } \
    for (size_t k = 0; k < batch_oblate_count; ++k) { \
        const size_t fm_count = eval_fast ? batch_fast_moon_count[k] : 0; \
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
            const size_t p_write = eval_fast ? p_soa : (size_t)-1; \
            if (batch_slow_moon_contig[k]) { \
                const size_t first = batch_slow_moons_soa[start]; \
                compute_j2_block_##SFX(batch_x + first, batch_y + first, batch_z + first, sm_count, \
                    px, py, pz, pole, j2_coeff, j2_ax, j2_ay, j2_az); \
                accumulate_j2_into_slots_##SFX(batch_ax, batch_ay, batch_az, batch_mass, p_write, first, NULL, sm_count); \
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
                accumulate_j2_into_slots_##SFX(batch_ax, batch_ay, batch_az, batch_mass, p_write, 0, indices, sm_count); \
            } \
        } \
    } \
} \
\
static ATTR void batch_prime_accel_##SFX(bool skip_slow) \
{ \
    batch_eval_accelerations_##SFX(true, !skip_slow); \
} \
\
static ATTR void batch_sync_slow_accel_##SFX(Body *bodies, size_t body_count, \
    Vec3d *drift_v_out, Vec3d *start_a_out) \
{ \
    if (batch_slow_start >= batch_slow_end) return; \
    const size_t limit = body_count < batch_body_count ? body_count : batch_body_count; \
    for (size_t i = batch_slow_start; i < batch_slow_end; ++i) { \
        size_t orig = batch_soa_to_orig[i]; \
        if (orig < limit) { \
            if (drift_v_out) drift_v_out[orig] = (Vec3d){batch_vx[i], batch_vy[i], batch_vz[i]}; \
            if (start_a_out) start_a_out[orig] = (Vec3d){batch_ax[i], batch_ay[i], batch_az[i]}; \
        } \
    } \
    batch_eval_accelerations_##SFX(false, true); \
    for (size_t i = batch_slow_start; i < batch_slow_end; ++i) { \
        size_t orig = batch_soa_to_orig[i]; \
        if (orig < limit) { \
            bodies[orig].acceleration_mps2 = (Vec3d){batch_ax[i], batch_ay[i], batch_az[i]}; \
        } \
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
                const double x = bodies[i].position_m.x; \
                const double y = bodies[i].position_m.y; \
                const double z = bodies[i].position_m.z; \
                block_x[i] = x; block_y[i] = y; block_z[i] = z; \
                block_pid[i] = bodies[i].parent_id; \
                double mass = bodies[i].mass_kg; \
                block_mass[i] = mass; \
                if (mass != 0.0) { \
                    src_x[massive_count] = x; \
                    src_y[massive_count] = y; \
                    src_z[massive_count] = z; \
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
            const size_t padded = (body_count + ((ALIGN) - 1u)) & ~((size_t)(ALIGN) - 1u); \
            for (size_t i = body_count; i < padded; ++i) { \
                block_x[i] = 0.0; block_y[i] = 0.0; block_z[i] = 0.0; \
            } \
            compute_gravity_strips_##SFX(block_x, block_y, block_z, \
                block_ax, block_ay, block_az, 0, padded, \
                src_x, src_y, src_z, src_gm, massive_count); \
            if (p_count > 0 && !oblate_overflow) \
                add_oblateness_into_block_##SFX(bodies, body_count, primaries, primary_ids, p_count, NULL); \
            for (size_t i = 0; i < body_count; ++i) \
                bodies[i].acceleration_mps2 = (Vec3d){block_ax[i], block_ay[i], block_az[i]}; \
            if (oblate_overflow) add_oblateness_general_##SFX(bodies, body_count, NULL); \
            return; \
        } \
        for (size_t i = 0; i < body_count; ++i) { \
            const double x = bodies[i].position_m.x; \
            const double y = bodies[i].position_m.y; \
            const double z = bodies[i].position_m.z; \
            if (!skip_targets[i]) { \
                orig_to_target_slot[i] = target_count; \
                target_orig_indices[target_count] = i; \
                block_x[target_count] = x; \
                block_y[target_count] = y; \
                block_z[target_count] = z; \
                ++target_count; \
            } else { \
                orig_to_target_slot[i] = (size_t)-1; \
            } \
            double mass = bodies[i].mass_kg; \
            if (mass != 0.0) { \
                src_x[massive_count] = x; \
                src_y[massive_count] = y; \
                src_z[massive_count] = z; \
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
        const size_t padded = (target_count + ((ALIGN) - 1u)) & ~((size_t)(ALIGN) - 1u); \
        for (size_t i = target_count; i < padded; ++i) { \
            block_x[i] = 0.0; block_y[i] = 0.0; block_z[i] = 0.0; \
        } \
        compute_gravity_strips_##SFX(block_x, block_y, block_z, \
            block_ax, block_ay, block_az, 0, padded, \
            src_x, src_y, src_z, src_gm, massive_count); \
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
static ATTR void verlet_batch_step_##SFX(double dt_seconds, uint64_t ticks_before, size_t step_count, \
    bool subcycle_active, PhysicsBatchTrack *track) \
{ \
    const double half_dt = 0.5 * dt_seconds; \
    const double half_H = 0.5 * ((double)PHYSICS_SUBCYCLE_RATIO * dt_seconds); \
    const size_t n_fast = batch_fast_count; \
    const size_t fast_start = batch_fast_move_start; \
    const bool fast_mid_fixed = batch_fast_has_mid_fixed; \
    const size_t slow_start = batch_slow_start; \
    const size_t slow_end = batch_slow_end; \
    const bool slow_has_fixed = batch_slow_has_fixed; \
    const size_t sub_soa = (track && track->subject_orig >= 0 && (size_t)track->subject_orig < batch_body_count) \
        ? batch_orig_to_soa[track->subject_orig] : (size_t)-1; \
    const size_t par_soa = (track && track->parent_orig >= 0 && (size_t)track->parent_orig < batch_body_count) \
        ? batch_orig_to_soa[track->parent_orig] : (size_t)-1; \
    for (size_t s = 0; s < step_count; ++s) { \
        const bool check_contact = track && track->monitor_contact && track->contact_tick == 0; \
        if (check_contact) { \
            for (size_t i = 0; i < n_fast; ++i) { \
                batch_prev_x[i] = batch_x[i]; batch_prev_y[i] = batch_y[i]; batch_prev_z[i] = batch_z[i]; \
            } \
            for (size_t i = slow_start; i < slow_end; ++i) { \
                batch_prev_x[i] = batch_x[i]; batch_prev_y[i] = batch_y[i]; batch_prev_z[i] = batch_z[i]; \
            } \
        } \
        const uint64_t rem = subcycle_active ? ((ticks_before + s) % PHYSICS_SUBCYCLE_RATIO) : 0; \
        if (subcycle_active && rem == 0) { \
            if (!slow_has_fixed) { \
                for (size_t i = slow_start; i < slow_end; ++i) { \
                    batch_vx[i] += batch_ax[i] * half_H; \
                    batch_vy[i] += batch_ay[i] * half_H; \
                    batch_vz[i] += batch_az[i] * half_H; \
                } \
            } else { \
                for (size_t i = slow_start; i < slow_end; ++i) { \
                    if (batch_fixed[i]) continue; \
                    batch_vx[i] += batch_ax[i] * half_H; \
                    batch_vy[i] += batch_ay[i] * half_H; \
                    batch_vz[i] += batch_az[i] * half_H; \
                } \
            } \
        } \
        if (!fast_mid_fixed) { \
            for (size_t i = fast_start; i < n_fast; ++i) { \
                batch_vx[i] += batch_ax[i] * half_dt; \
                batch_vy[i] += batch_ay[i] * half_dt; \
                batch_vz[i] += batch_az[i] * half_dt; \
                batch_x[i] += batch_vx[i] * dt_seconds; \
                batch_y[i] += batch_vy[i] * dt_seconds; \
                batch_z[i] += batch_vz[i] * dt_seconds; \
            } \
        } else { \
            for (size_t i = fast_start; i < n_fast; ++i) { \
                if (batch_fixed[i]) continue; \
                batch_vx[i] += batch_ax[i] * half_dt; \
                batch_vy[i] += batch_ay[i] * half_dt; \
                batch_vz[i] += batch_az[i] * half_dt; \
                batch_x[i] += batch_vx[i] * dt_seconds; \
                batch_y[i] += batch_vy[i] * dt_seconds; \
                batch_z[i] += batch_vz[i] * dt_seconds; \
            } \
        } \
        if (subcycle_active) { \
            if (!slow_has_fixed) { \
                for (size_t i = slow_start; i < slow_end; ++i) { \
                    batch_x[i] += batch_vx[i] * dt_seconds; \
                    batch_y[i] += batch_vy[i] * dt_seconds; \
                    batch_z[i] += batch_vz[i] * dt_seconds; \
                } \
            } else { \
                for (size_t i = slow_start; i < slow_end; ++i) { \
                    if (batch_fixed[i]) continue; \
                    batch_x[i] += batch_vx[i] * dt_seconds; \
                    batch_y[i] += batch_vy[i] * dt_seconds; \
                    batch_z[i] += batch_vz[i] * dt_seconds; \
                } \
            } \
        } else if (slow_start < slow_end) { \
            for (size_t i = slow_start; i < slow_end; ++i) { \
                if (batch_fixed[i]) continue; \
                batch_vx[i] += batch_ax[i] * half_dt; \
                batch_vy[i] += batch_ay[i] * half_dt; \
                batch_vz[i] += batch_az[i] * half_dt; \
                batch_x[i] += batch_vx[i] * dt_seconds; \
                batch_y[i] += batch_vy[i] * dt_seconds; \
                batch_z[i] += batch_vz[i] * dt_seconds; \
            } \
        } \
        const bool eval_slow = !subcycle_active || (rem + 1 == PHYSICS_SUBCYCLE_RATIO); \
        batch_eval_accelerations_##SFX(true, eval_slow); \
        if (!fast_mid_fixed) { \
            for (size_t i = fast_start; i < n_fast; ++i) { \
                batch_vx[i] += batch_ax[i] * half_dt; \
                batch_vy[i] += batch_ay[i] * half_dt; \
                batch_vz[i] += batch_az[i] * half_dt; \
            } \
        } else { \
            for (size_t i = fast_start; i < n_fast; ++i) { \
                if (batch_fixed[i]) continue; \
                batch_vx[i] += batch_ax[i] * half_dt; \
                batch_vy[i] += batch_ay[i] * half_dt; \
                batch_vz[i] += batch_az[i] * half_dt; \
            } \
        } \
        if (subcycle_active && rem + 1 == PHYSICS_SUBCYCLE_RATIO) { \
            if (!slow_has_fixed) { \
                for (size_t i = slow_start; i < slow_end; ++i) { \
                    batch_vx[i] += batch_ax[i] * half_H; \
                    batch_vy[i] += batch_ay[i] * half_H; \
                    batch_vz[i] += batch_az[i] * half_H; \
                } \
            } else { \
                for (size_t i = slow_start; i < slow_end; ++i) { \
                    if (batch_fixed[i]) continue; \
                    batch_vx[i] += batch_ax[i] * half_H; \
                    batch_vy[i] += batch_ay[i] * half_H; \
                    batch_vz[i] += batch_az[i] * half_H; \
                } \
            } \
        } else if (!subcycle_active && slow_start < slow_end) { \
            for (size_t i = slow_start; i < slow_end; ++i) { \
                if (batch_fixed[i]) continue; \
                batch_vx[i] += batch_ax[i] * half_dt; \
                batch_vy[i] += batch_ay[i] * half_dt; \
                batch_vz[i] += batch_az[i] * half_dt; \
            } \
        } \
        if (track) { \
            batch_update_track_after_step(track, ticks_before + s + 1, check_contact, \
                n_fast, slow_start, slow_end, sub_soa, par_soa); \
        } \
    } \
} \
\
static ATTR void yoshida4_batch_step_##SFX(double dt_seconds, uint64_t ticks_before, size_t step_count, \
    PhysicsBatchTrack *track) \
{ \
    static const double YOSHIDA_W1 = 1.35120719195965777182; \
    static const double YOSHIDA_W0 = -1.70241438391931554364; \
    const double c1 = 0.5 * YOSHIDA_W1 * dt_seconds; \
    const double c2 = 0.5 * (YOSHIDA_W1 + YOSHIDA_W0) * dt_seconds; \
    const double d1 = YOSHIDA_W1 * dt_seconds; \
    const double d2 = YOSHIDA_W0 * dt_seconds; \
    const size_t n_fast = batch_fast_count; \
    const size_t fast_start = batch_fast_move_start; \
    const bool fast_mid_fixed = batch_fast_has_mid_fixed; \
    const size_t slow_start = batch_slow_start; \
    const size_t slow_end = batch_slow_end; \
    const size_t sub_soa = (track && track->subject_orig >= 0 && (size_t)track->subject_orig < batch_body_count) \
        ? batch_orig_to_soa[track->subject_orig] : (size_t)-1; \
    const size_t par_soa = (track && track->parent_orig >= 0 && (size_t)track->parent_orig < batch_body_count) \
        ? batch_orig_to_soa[track->parent_orig] : (size_t)-1; \
    for (size_t s = 0; s < step_count; ++s) { \
        const bool check_contact = track && track->monitor_contact && track->contact_tick == 0; \
        if (check_contact) { \
            for (size_t i = 0; i < n_fast; ++i) { \
                batch_prev_x[i] = batch_x[i]; batch_prev_y[i] = batch_y[i]; batch_prev_z[i] = batch_z[i]; \
            } \
            for (size_t i = slow_start; i < slow_end; ++i) { \
                batch_prev_x[i] = batch_x[i]; batch_prev_y[i] = batch_y[i]; batch_prev_z[i] = batch_z[i]; \
            } \
        } \
        const double stage_c[3] = {c1, c2, c2}; \
        const double stage_d[3] = {d1, d2, d1}; \
        for (int st = 0; st < 3; ++st) { \
            const double ck = stage_c[st], dk = stage_d[st]; \
            if (!fast_mid_fixed) { \
                for (size_t i = fast_start; i < n_fast; ++i) { \
                    batch_vx[i] += batch_ax[i] * ck; \
                    batch_vy[i] += batch_ay[i] * ck; \
                    batch_vz[i] += batch_az[i] * ck; \
                    batch_x[i] += batch_vx[i] * dk; \
                    batch_y[i] += batch_vy[i] * dk; \
                    batch_z[i] += batch_vz[i] * dk; \
                } \
            } else { \
                for (size_t i = fast_start; i < n_fast; ++i) { \
                    if (batch_fixed[i]) continue; \
                    batch_vx[i] += batch_ax[i] * ck; \
                    batch_vy[i] += batch_ay[i] * ck; \
                    batch_vz[i] += batch_az[i] * ck; \
                    batch_x[i] += batch_vx[i] * dk; \
                    batch_y[i] += batch_vy[i] * dk; \
                    batch_z[i] += batch_vz[i] * dk; \
                } \
            } \
            for (size_t i = slow_start; i < slow_end; ++i) { \
                if (batch_fixed[i]) continue; \
                batch_vx[i] += batch_ax[i] * ck; \
                batch_vy[i] += batch_ay[i] * ck; \
                batch_vz[i] += batch_az[i] * ck; \
                batch_x[i] += batch_vx[i] * dk; \
                batch_y[i] += batch_vy[i] * dk; \
                batch_z[i] += batch_vz[i] * dk; \
            } \
            batch_eval_accelerations_##SFX(true, true); \
        } \
        if (!fast_mid_fixed) { \
            for (size_t i = fast_start; i < n_fast; ++i) { \
                batch_vx[i] += batch_ax[i] * c1; \
                batch_vy[i] += batch_ay[i] * c1; \
                batch_vz[i] += batch_az[i] * c1; \
            } \
        } else { \
            for (size_t i = fast_start; i < n_fast; ++i) { \
                if (batch_fixed[i]) continue; \
                batch_vx[i] += batch_ax[i] * c1; \
                batch_vy[i] += batch_ay[i] * c1; \
                batch_vz[i] += batch_az[i] * c1; \
            } \
        } \
        for (size_t i = slow_start; i < slow_end; ++i) { \
            if (batch_fixed[i]) continue; \
            batch_vx[i] += batch_ax[i] * c1; \
            batch_vy[i] += batch_ay[i] * c1; \
            batch_vz[i] += batch_az[i] * c1; \
        } \
        if (track) { \
            batch_update_track_after_step(track, ticks_before + s + 1, check_contact, \
                n_fast, slow_start, slow_end, sub_soa, par_soa); \
        } \
    } \
}

DEFINE_SOLAR_PHYSICS_KERNELS(base, , 2u)
#if defined(SOLAR_HAVE_X86_SIMD_DISPATCH)
DEFINE_SOLAR_PHYSICS_KERNELS(avx2, __attribute__((target("avx2"))), 4u)
DEFINE_SOLAR_PHYSICS_KERNELS(avx512f, __attribute__((target("avx512f"))), 8u)
#endif

typedef void (*SolarComputeAccelFn)(Body *bodies, size_t body_count, const uint8_t *skip_targets);
typedef void (*SolarBatchPrimeFn)(bool skip_slow);
typedef void (*SolarBatchSyncSlowFn)(Body *bodies, size_t body_count, Vec3d *drift_v_out, Vec3d *start_a_out);
typedef void (*SolarVerletBatchStepFn)(double dt_seconds, uint64_t ticks_before, size_t step_count,
    bool subcycle_active, PhysicsBatchTrack *track);
typedef void (*SolarYoshida4BatchStepFn)(double dt_seconds, uint64_t ticks_before, size_t step_count,
    PhysicsBatchTrack *track);

static SolarComputeAccelFn active_compute_accel = NULL;
static SolarBatchPrimeFn active_batch_prime = NULL;
static SolarBatchSyncSlowFn active_batch_sync_slow = NULL;
static SolarVerletBatchStepFn active_batch_step = NULL;
static SolarYoshida4BatchStepFn active_yoshida4_step = NULL;
static size_t active_simd_align = 2u;

static void init_simd_dispatch(void)
{
#if defined(SOLAR_HAVE_X86_SIMD_DISPATCH)
    if (__builtin_cpu_supports("avx512f")) {
        active_compute_accel = compute_accelerations_masked_avx512f;
        active_batch_prime = batch_prime_accel_avx512f;
        active_batch_sync_slow = batch_sync_slow_accel_avx512f;
        active_batch_step = verlet_batch_step_avx512f;
        active_yoshida4_step = yoshida4_batch_step_avx512f;
        active_simd_align = 8u;
        return;
    }
    if (__builtin_cpu_supports("avx2")) {
        active_compute_accel = compute_accelerations_masked_avx2;
        active_batch_prime = batch_prime_accel_avx2;
        active_batch_sync_slow = batch_sync_slow_accel_avx2;
        active_batch_step = verlet_batch_step_avx2;
        active_yoshida4_step = yoshida4_batch_step_avx2;
        active_simd_align = 4u;
        return;
    }
#endif
    active_compute_accel = compute_accelerations_masked_base;
    active_batch_prime = batch_prime_accel_base;
    active_batch_sync_slow = batch_sync_slow_accel_base;
    active_batch_step = verlet_batch_step_base;
    active_yoshida4_step = yoshida4_batch_step_base;
    active_simd_align = 2u;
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

static void init_padding_slot(size_t slot)
{
    batch_x[slot] = batch_y[slot] = batch_z[slot] = 0.0;
    batch_vx[slot] = batch_vy[slot] = batch_vz[slot] = 0.0;
    batch_ax[slot] = batch_ay[slot] = batch_az[slot] = 0.0;
    batch_mass[slot] = 0.0;
    batch_gm[slot] = 0.0;
    batch_radius[slot] = 0.0;
    batch_fixed[slot] = 1;
    batch_soa_to_orig[slot] = (size_t)-1;
}

bool physics_verlet_batch_begin(const Body *bodies, size_t body_count, const uint8_t *slow_mask)
{
    if (!bodies || body_count == 0 || body_count > PHYSICS_TARGET_BLOCK) {
        batch_body_count = 0;
        return false;
    }

    size_t massive_n = 0, fast_massless_n = 0, slow_n = 0;
    for (size_t i = 0; i < body_count; ++i) {
        const bool is_slow = slow_mask && slow_mask[i];
        if (is_slow) {
            /* Subcycled slow bodies must be massless so massive source order
             * stays strictly in [0, batch_massive_count). */
            if (bodies[i].mass_kg != 0.0) {
                batch_body_count = 0;
                return false;
            }
            ++slow_n;
        } else if (bodies[i].mass_kg != 0.0) {
            ++massive_n;
        } else {
            ++fast_massless_n;
        }
    }

    if (!active_compute_accel) init_simd_dispatch();
    const size_t align_mask = active_simd_align - 1u;
    const size_t fast_n = massive_n + fast_massless_n;
    const size_t fast_padded = (fast_n + align_mask) & ~align_mask;
    const size_t slow_start = fast_padded;
    const size_t slow_end = slow_start + slow_n;
    const size_t slow_padded = (slow_end + align_mask) & ~align_mask;

    batch_body_count = body_count;
    batch_massive_count = massive_n;
    batch_fast_count = fast_n;
    batch_fast_padded = fast_padded;
    batch_slow_start = slow_start;
    batch_slow_end = slow_end;
    batch_slow_padded = slow_padded;
    batch_oblate_count = 0;

    size_t massive_slot = 0;
    size_t fast_zero_slot = massive_n;
    size_t slow_slot = slow_start;
    BodyId p_ids[PHYSICS_TARGET_BLOCK];
    size_t p_orig[PHYSICS_TARGET_BLOCK];

    for (size_t i = 0; i < body_count; ++i) {
        const bool is_slow = slow_mask && slow_mask[i];
        const size_t slot = is_slow ? slow_slot++
            : (bodies[i].mass_kg != 0.0 ? massive_slot++ : fast_zero_slot++);
        batch_orig_to_soa[i] = slot;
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
        batch_radius[slot] = (bodies[i].radius_quality != PHYSICAL_UNKNOWN && bodies[i].radius_m > 0.0)
            ? bodies[i].radius_m : 0.0;
        batch_fixed[slot] = bodies[i].fixed ? 1 : 0;
        if (is_valid_oblate_primary(&bodies[i])) {
            /* Duplicate oblate primary IDs would let one moon belong to two
             * primaries and overflow the PHYSICS_TARGET_BLOCK moon index array;
             * reject cleanly so callers fall back to the general path. */
            for (size_t prev = 0; prev < batch_oblate_count; ++prev) {
                if (p_ids[prev] == bodies[i].id) {
                    batch_body_count = 0;
                    return false;
                }
            }
            size_t k = batch_oblate_count++;
            batch_p_soa[k] = slot;
            p_orig[k] = i;
            p_ids[k] = bodies[i].id;
            batch_p_pole[k] = bodies[i].pole;
            batch_p_j2_coeff[k] = 1.5 * bodies[i].j2 * SOLAR_G * bodies[i].mass_kg *
                bodies[i].j2_radius_m * bodies[i].j2_radius_m;
        }
    }
    for (size_t s = fast_n; s < fast_padded; ++s) init_padding_slot(s);
    for (size_t s = slow_end; s < slow_padded; ++s) init_padding_slot(s);

    batch_fast_move_start = 0;
    while (batch_fast_move_start < fast_n && batch_fixed[batch_fast_move_start]) ++batch_fast_move_start;
    batch_fast_has_mid_fixed = false;
    for (size_t s = batch_fast_move_start; s < fast_n; ++s) {
        if (batch_fixed[s]) { batch_fast_has_mid_fixed = true; break; }
    }
    batch_slow_has_fixed = false;
    for (size_t s = slow_start; s < slow_end; ++s) {
        if (batch_fixed[s]) { batch_slow_has_fixed = true; break; }
    }

    /* Single-pass O(N) moon-to-oblate-primary bucket count, then scatter in
     * ascending original order so massive moon J2 reaction order is exact. */
    if (batch_oblate_count > 0) {
        size_t f_counts[PHYSICS_TARGET_BLOCK];
        size_t s_counts[PHYSICS_TARGET_BLOCK];
        size_t f_write[PHYSICS_TARGET_BLOCK];
        size_t s_write[PHYSICS_TARGET_BLOCK];
        int moon_owner[PHYSICS_TARGET_BLOCK];
        for (size_t k = 0; k < batch_oblate_count; ++k) {
            f_counts[k] = 0;
            s_counts[k] = 0;
        }
        size_t last_k = 0;
        for (size_t i = 0; i < body_count; ++i) {
            moon_owner[i] = -1;
            const BodyId pid = bodies[i].parent_id;
            if (pid == BODY_ID_NONE || pid == BODY_ID_UNKNOWN) continue;
            size_t matched = batch_oblate_count;
            if (pid == p_ids[last_k] && i != p_orig[last_k]) {
                matched = last_k;
            } else {
                for (size_t k = 0; k < batch_oblate_count; ++k) {
                    if (pid == p_ids[k] && i != p_orig[k]) {
                        matched = k;
                        last_k = k;
                        break;
                    }
                }
            }
            if (matched < batch_oblate_count) {
                moon_owner[i] = (int)matched;
                if (batch_orig_to_soa[i] < fast_n) ++f_counts[matched];
                else ++s_counts[matched];
            }
        }
        size_t fm_cursor = 0, sm_cursor = 0;
        for (size_t k = 0; k < batch_oblate_count; ++k) {
            batch_fast_moon_start[k] = fm_cursor;
            batch_fast_moon_count[k] = f_counts[k];
            batch_fast_moon_contig[k] = true;
            f_write[k] = fm_cursor;
            fm_cursor += f_counts[k];

            batch_slow_moon_start[k] = sm_cursor;
            batch_slow_moon_count[k] = s_counts[k];
            batch_slow_moon_contig[k] = true;
            s_write[k] = sm_cursor;
            sm_cursor += s_counts[k];
        }
        if (fm_cursor > PHYSICS_TARGET_BLOCK || sm_cursor > PHYSICS_TARGET_BLOCK) {
            batch_body_count = 0;
            return false;
        }
        for (size_t i = 0; i < body_count; ++i) {
            int k = moon_owner[i];
            if (k < 0) continue;
            const size_t slot = batch_orig_to_soa[i];
            if (slot < fast_n) {
                size_t pos = f_write[k]++;
                if (pos > batch_fast_moon_start[k] && slot != batch_fast_moons_soa[pos - 1] + 1) {
                    batch_fast_moon_contig[k] = false;
                }
                batch_fast_moons_soa[pos] = slot;
            } else {
                size_t pos = s_write[k]++;
                if (pos > batch_slow_moon_start[k] && slot != batch_slow_moons_soa[pos - 1] + 1) {
                    batch_slow_moon_contig[k] = false;
                }
                batch_slow_moons_soa[pos] = slot;
            }
        }
    }
    return true;
}

void physics_verlet_batch_prime_accelerations(bool skip_slow)
{
    if (batch_body_count == 0) return;
    if (!active_batch_prime) init_simd_dispatch();
    active_batch_prime(skip_slow);
}

void physics_verlet_batch_sync_slow_accelerations(Body *bodies, size_t body_count,
    Vec3d *drift_v_out, Vec3d *start_a_out)
{
    if (batch_body_count == 0 || !bodies) return;
    if (!active_batch_sync_slow) init_simd_dispatch();
    active_batch_sync_slow(bodies, body_count, drift_v_out, start_a_out);
}

void physics_verlet_batch_step(double dt_seconds, uint64_t ticks_before, size_t step_count, bool subcycle_active)
{
    if (batch_body_count == 0 || step_count == 0) return;
    if (!active_batch_step) init_simd_dispatch();
    active_batch_step(dt_seconds, ticks_before, step_count, subcycle_active, NULL);
}

void physics_verlet_batch_step_tracked(double dt_seconds, uint64_t ticks_before, size_t step_count,
    bool subcycle_active, PhysicsBatchTrack *track)
{
    if (batch_body_count == 0 || step_count == 0) return;
    if (!active_batch_step) init_simd_dispatch();
    active_batch_step(dt_seconds, ticks_before, step_count, subcycle_active, track);
}

void physics_yoshida4_batch_step_tracked(double dt_seconds, uint64_t ticks_before, size_t step_count,
    PhysicsBatchTrack *track)
{
    if (batch_body_count == 0 || step_count == 0) return;
    if (!active_yoshida4_step) init_simd_dispatch();
    active_yoshida4_step(dt_seconds, ticks_before, step_count, track);
}

void physics_verlet_batch_sync_positions(Body *bodies, size_t body_count)
{
    size_t limit = body_count < batch_body_count ? body_count : batch_body_count;
    for (size_t i = 0; i < batch_fast_count; ++i) {
        size_t orig = batch_soa_to_orig[i];
        if (orig < limit) {
            bodies[orig].position_m = (Vec3d){batch_x[i], batch_y[i], batch_z[i]};
        }
    }
    for (size_t i = batch_slow_start; i < batch_slow_end; ++i) {
        size_t orig = batch_soa_to_orig[i];
        if (orig < limit) {
            bodies[orig].position_m = (Vec3d){batch_x[i], batch_y[i], batch_z[i]};
        }
    }
}

void physics_verlet_batch_end(Body *bodies, size_t body_count)
{
    size_t limit = body_count < batch_body_count ? body_count : batch_body_count;
    for (size_t i = 0; i < batch_fast_count; ++i) {
        size_t orig = batch_soa_to_orig[i];
        if (orig < limit) {
            bodies[orig].position_m = (Vec3d){batch_x[i], batch_y[i], batch_z[i]};
            bodies[orig].velocity_mps = (Vec3d){batch_vx[i], batch_vy[i], batch_vz[i]};
            bodies[orig].acceleration_mps2 = (Vec3d){batch_ax[i], batch_ay[i], batch_az[i]};
        }
    }
    for (size_t i = batch_slow_start; i < batch_slow_end; ++i) {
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
