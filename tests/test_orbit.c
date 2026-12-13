#include "require_assert.h"
#include "test_helpers.h"

#include <assert.h>
#include <math.h>
#include <stdio.h>
#include "sim/orbit.h"
#include "sim/constants.h"

static void test_stumpff_boundaries_sungrazer_and_huge_dt(void)
{
    const double mu = SOLAR_G * SOLAR_SUN_MASS_KG;
    const double q = SOLAR_AU_METERS;

    /* Near-parabolic orbits crossing old |z|=1e-4 and new |z|=0.1 Taylor thresholds. */
    const double near_e[] = {0.99999, 1.00001, 0.99, 1.01};
    const double dts[] = {10.0 * SOLAR_DAY_SECONDS, 100.0 * SOLAR_DAY_SECONDS, 1000.0 * SOLAR_DAY_SECONDS};
    for (size_t i = 0; i < sizeof(near_e) / sizeof(near_e[0]); ++i) {
        double e = near_e[i];
        double h_expected = sqrt(mu * q * (1.0 + e));
        double e_expected = mu * (e - 1.0) / (2.0 * q);
        for (size_t j = 0; j < sizeof(dts) / sizeof(dts[0]); ++j) {
            OrbitState s;
            assert(orbit_state(q, e, mu, dts[j], &s));
            double r = vec3d_length(s.position_m);
            double energy = 0.5 * vec3d_length_squared(s.velocity_mps) - mu / r;
            double angular = s.position_m.x * s.velocity_mps.y - s.position_m.y * s.velocity_mps.x;
            ASSERT_CLOSE(energy, e_expected, 1e-13 * (mu / q));
            ASSERT_REL_CLOSE(angular, h_expected, 1e-13);
        }
    }

    /* Parabolic sungrazer at r >> q (r/q up to ~1e5): no cancellation in r.y or v.y. */
    const double q_sg = 0.005 * SOLAR_AU_METERS;
    const double h_sg = sqrt(2.0 * mu * q_sg);
    const double sg_dts[] = {1e5, 1e9, 1e11};
    for (size_t j = 0; j < sizeof(sg_dts) / sizeof(sg_dts[0]); ++j) {
        OrbitState s;
        assert(orbit_state(q_sg, 1.0, mu, sg_dts[j], &s));
        double r = vec3d_length(s.position_m);
        double energy = 0.5 * vec3d_length_squared(s.velocity_mps) - mu / r;
        double angular = s.position_m.x * s.velocity_mps.y - s.position_m.y * s.velocity_mps.x;
        ASSERT_CLOSE(energy, 0.0, 1e-13 * (mu / r));
        ASSERT_REL_CLOSE(angular, h_sg, 1e-13);
    }

    /* Unbracketable / overflowing dt must return false rather than bogus state. */
    OrbitState bad = {0};
    assert(!orbit_state(q, 1.0, mu, 1e200, &bad));
    assert(!orbit_state(q, 1.5, mu, 1e300, &bad));
    /* Parabolic e=1 at dt=1e80 s previously returned bogus r wrong by 3e8x;
     * with cancellation-free r.y/v.y, it is now exact to machine precision. */
    OrbitState far_parab = {0};
    assert(orbit_state(q, 1.0, mu, 1e80, &far_parab));
    double far_h = far_parab.position_m.x * far_parab.velocity_mps.y - far_parab.position_m.y * far_parab.velocity_mps.x;
    ASSERT_REL_CLOSE(far_h, sqrt(2.0 * mu * q), 1e-13);
    assert(!orbit_state(-q, 0.5, mu, 0.0, &bad));
    assert(!orbit_state(q, -0.1, mu, 0.0, &bad));
    assert(!orbit_state(q, 0.5, 0.0, 0.0, &bad));
    assert(!orbit_state(q, 0.5, -mu, 0.0, &bad));
    assert(!orbit_state(q, 0.5, mu, 0.0, NULL));

    /* orbit_closest_approach_m guards non-positive/NaN mu and zero distance. */
    ASSERT_CLOSE(orbit_closest_approach_m((Vec3d){q, 0.0, 0.0}, (Vec3d){0.0, 1e4, 0.0}, 0.0), 0.0, 0.0);
    ASSERT_CLOSE(orbit_closest_approach_m((Vec3d){q, 0.0, 0.0}, (Vec3d){0.0, 1e4, 0.0}, -mu), 0.0, 0.0);
    ASSERT_CLOSE(orbit_closest_approach_m((Vec3d){q, 0.0, 0.0}, (Vec3d){0.0, 1e4, 0.0}, NAN), 0.0, 0.0);
}

static void test_catalog_ffi_icrf_and_rotation_invariants(void)
{
    /* catalog_period_days: circular 1 AU orbit -> ~365.25636 days; open -> 0; invalid -> NaN. */
    double p_earth = catalog_period_days(1.0, 0.0);
    double expected_p = 2.0 * TEST_PI * sqrt(SOLAR_AU_METERS * SOLAR_AU_METERS * SOLAR_AU_METERS /
        (SOLAR_G * SOLAR_SUN_MASS_KG)) / SOLAR_DAY_SECONDS;
    ASSERT_REL_CLOSE(p_earth, expected_p, 1e-14);
    ASSERT_CLOSE(catalog_period_days(1.0, 1.0), 0.0, 0.0);
    ASSERT_CLOSE(catalog_period_days(0.25, 1.2), 0.0, 0.0);
    assert(isnan(catalog_period_days(0.0, 0.1)));
    assert(isnan(catalog_period_days(-1.0, 0.1)));
    assert(isnan(catalog_period_days(1.0, -0.1)));
    assert(isnan(catalog_period_days(NAN, 0.1)));

    /* catalog_coordinate: all 6 components match orbit_state + orbit_orient; bad inputs return NaN. */
    const double q_au = 1.5, e = 0.25, inc = 17.5, node = 112.0, peri = 48.0, tp = 2461000.5, epoch = 2461200.5;
    OrbitState ref;
    assert(orbit_state(q_au * SOLAR_AU_METERS, e, SOLAR_G * SOLAR_SUN_MASS_KG, (epoch - tp) * SOLAR_DAY_SECONDS, &ref));
    Vec3d ref_pos = orbit_orient(ref.position_m, inc, node, peri);
    Vec3d ref_vel = orbit_orient(ref.velocity_mps, inc, node, peri);
    double expected_comp[6] = {ref_pos.x, ref_pos.y, ref_pos.z, ref_vel.x, ref_vel.y, ref_vel.z};
    for (int c = 0; c < 6; ++c) {
        ASSERT_CLOSE(catalog_coordinate(q_au, e, inc, node, peri, tp, epoch, c), expected_comp[c], 1e-12);
    }
    assert(isnan(catalog_coordinate(q_au, e, inc, node, peri, tp, epoch, -1)));
    assert(isnan(catalog_coordinate(q_au, e, inc, node, peri, tp, epoch, 6)));
    assert(isnan(catalog_coordinate(0.0, e, inc, node, peri, tp, epoch, 0)));
    assert(isnan(catalog_coordinate(q_au, e, NAN, node, peri, tp, epoch, 0)));

    /* orbit_icrf_direction: vernal equinox stays +X; ICRF north pole tilts by J2000 obliquity. */
    Vec3d eq = orbit_icrf_direction(0.0, 0.0);
    ASSERT_VEC3_CLOSE(eq, ((Vec3d){1.0, 0.0, 0.0}), 1e-15);
    Vec3d np = orbit_icrf_direction(0.0, 90.0);
    ASSERT_CLOSE(vec3d_length(np), 1.0, 1e-15);
    double obliq_rad = SOLAR_J2000_OBLIQUITY_DEG * TEST_PI / 180.0;
    ASSERT_CLOSE(np.x, 0.0, 1e-15);
    ASSERT_CLOSE(np.y, cos(obliq_rad), 1e-14);
    ASSERT_CLOSE(np.z, -sin(obliq_rad), 1e-14);

    /* Property check: 3-1-3 rotation is proper orthogonal (det = +1) across angles. */
    const double angles[3] = {0.0, 37.5, 143.25};
    for (int ii = 0; ii < 3; ++ii) {
        for (int nn = 0; nn < 3; ++nn) {
            for (int ww = 0; ww < 3; ++ww) {
                Vec3d ex = orbit_rotate_to_reference((Vec3d){1.0, 0.0, 0.0}, angles[ii], angles[nn], angles[ww]);
                Vec3d ey = orbit_rotate_to_reference((Vec3d){0.0, 1.0, 0.0}, angles[ii], angles[nn], angles[ww]);
                Vec3d ez = orbit_rotate_to_reference((Vec3d){0.0, 0.0, 1.0}, angles[ii], angles[nn], angles[ww]);
                ASSERT_CLOSE(vec3d_length(ex), 1.0, 1e-14);
                ASSERT_CLOSE(vec3d_length(ey), 1.0, 1e-14);
                ASSERT_CLOSE(vec3d_length(ez), 1.0, 1e-14);
                ASSERT_CLOSE(vec3d_dot(vec3d_cross(ex, ey), ez), 1.0, 1e-14);
            }
        }
    }
}

int main(void)
{
    const double mu = SOLAR_G * SOLAR_SUN_MASS_KG;
    const double q = SOLAR_AU_METERS;
    const double eccentricities[] = {0, 0.6, 0.999999999, 1, 1.000000001, 1.2};
    for (size_t i = 0; i < sizeof(eccentricities) / sizeof(*eccentricities); ++i) {
        double e = eccentricities[i];
        OrbitState s;
        assert(orbit_state(q, e, mu, 0, &s));
        assert(fabs(s.position_m.x / q - 1) < 1e-13);
        assert(fabs(s.velocity_mps.y / sqrt(mu * (1 + e) / q) - 1) < 1e-13);
        assert(s.position_m.z == 0 && s.velocity_mps.z == 0);
        assert(orbit_state(q, e, mu, 100 * SOLAR_DAY_SECONDS, &s));
        double r = vec3d_length(s.position_m);
        double energy = vec3d_length_squared(s.velocity_mps) / 2 - mu / r;
        assert(fabs((energy - mu * (e - 1) / (2*q)) / (mu/q)) < 1e-10);
        double angular = s.position_m.x*s.velocity_mps.y - s.position_m.y*s.velocity_mps.x;
        assert(fabs(angular / sqrt(mu*q*(1+e)) - 1) < 1e-10);
        OrbitState backwards;
        assert(orbit_state(q, e, mu, -100 * SOLAR_DAY_SECONDS, &backwards));
        assert(fabs((s.position_m.x - backwards.position_m.x)/q) < 1e-11);
        assert(fabs((s.position_m.y + backwards.position_m.y)/q) < 1e-11);
    }
    /* orbit_state returns the perifocal frame: periapsis +x, prograde motion +y. */
    /* Independent circular and Barker solutions, not a second copy of the
     * universal-variable implementation. A parabolic D=1 reaches (0,2q). */
    OrbitState s;
    double quarter = TEST_PI / 2.0 * sqrt(q*q*q/mu);
    assert(orbit_state(q, 0, mu, quarter, &s));
    assert(fabs(s.position_m.x/q) < 1e-12);
    assert(fabs(s.position_m.y/q - 1) < 1e-12);
    assert(orbit_state(q, 1, mu, sqrt(2*q*q*q/mu)*4/3, &s));
    assert(fabs(s.position_m.x/q) < 1e-12);
    assert(fabs(s.position_m.y/q - 2) < 1e-12);
    /* Independent eccentric-anomaly and hyperbolic-anomaly reference points. */
    double e=.6, a=q/(1-e), E=acos(e);
    assert(orbit_state(q,e,mu,(E-e*sin(E))*sqrt(a*a*a/mu),&s));
    assert(fabs(s.position_m.x/q) < 1e-12);
    assert(fabs(s.position_m.y/q-(1+e)) < 1e-12);
    Vec3d inclined=orbit_orient(s.position_m,90,0,0);
    assert(fabs(inclined.y/q-1.6)<1e-12 && fabs(inclined.z/q)<1e-12);
    e=1.2; a=q/(e-1); double H=1;
    assert(orbit_state(q,e,mu,(e*sinh(H)-H)*sqrt(a*a*a/mu),&s));
    assert(fabs((s.position_m.x-a*(e-cosh(H)))/q)<1e-12);
    assert(fabs((s.position_m.y-a*sqrt(e*e-1)*sinh(H))/q)<1e-12);
    /* The 3-1-3 rotation: periapsis about the normal, inclination about the
     * line of nodes, node about the reference pole. Cardinal angles give exact
     * oracles: i=90 lifts perifocal +y onto the reference pole (+z). */
    Vec3d r = orbit_rotate_to_reference((Vec3d){1, 0, 0}, 0, 90, 0);
    assert(fabs(r.x) < 1e-15 && fabs(r.y - 1) < 1e-15 && fabs(r.z) < 1e-15);
    r = orbit_rotate_to_reference((Vec3d){0, 1, 0}, 90, 0, 0);
    assert(fabs(r.x) < 1e-15 && fabs(r.y) < 1e-15 && fabs(r.z - 1) < 1e-15);
    r = orbit_rotate_to_reference((Vec3d){1, 0, 0}, 0, 0, 90);
    assert(fabs(r.x) < 1e-15 && fabs(r.y - 1) < 1e-15 && fabs(r.z) < 1e-15);
    assert(!orbit_state(0, .5, mu, 0, &s));
    assert(!orbit_state(q, NAN, mu, 0, &s));
    assert(!orbit_state(q, .5, mu, INFINITY, &s));
    test_stumpff_boundaries_sungrazer_and_huge_dt();
    test_catalog_ffi_icrf_and_rotation_invariants();
    puts("test_orbit passed");
}
