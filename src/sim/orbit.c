#include "orbit.h"
#include "constants.h"
#include <math.h>

static void stumpff(double z, double *c, double *s)
{
    /* Six-term Taylor series up to |z| = 0.1 keeps truncation error below
     * 1.2e-17 (IEEE double ulp/2) and avoids the (x - sin x)/x^3 and
     * (sinh x - x)/x^3 cancellation cliff near parabolic orbits. */
    if (fabs(z) < 0.1) {
        *c = 0.5 - z * (1.0 / 24.0 - z * (1.0 / 720.0 - z * (1.0 / 40320.0
            - z * (1.0 / 3628800.0 - z / 479001600.0))));
        *s = 1.0 / 6.0 - z * (1.0 / 120.0 - z * (1.0 / 5040.0 - z * (1.0 / 362880.0
            - z * (1.0 / 39916800.0 - z / 6227020800.0))));
    } else if (z > 0.0) {
        double x = sqrt(z);
        double sh = sin(0.5 * x);
        *c = 2.0 * sh * sh / z;
        *s = (x - sin(x)) / (x * x * x);
    } else {
        double x = sqrt(-z);
        double sh = sinh(0.5 * x);
        *c = 2.0 * sh * sh / (-z);
        *s = (sinh(x) - x) / (x * x * x);
    }
}

bool orbit_state(double q, double e, double mu, double dt, OrbitState *out)
{
    if (!out || !isfinite(q) || q <= 0.0 || !isfinite(e) || e < 0.0 || !isfinite(mu) || mu <= 0.0 || !isfinite(dt))
        return false;
    double alpha = (1.0 - e) / q, root_mu = sqrt(mu);
    if (e < 1.0) {
        double period = 2.0 * SOLAR_PI / sqrt(mu * alpha * alpha * alpha);
        dt = remainder(dt, period);
    }
    double sign = dt < 0.0 ? -1.0 : 1.0, target = root_mu * fabs(dt);
    double lo = 0.0, hi = sqrt(q), c = 0.0, s = 0.0;
    /* Universal Kepler equation at periapsis: e*chi^3*S + q*chi = sqrt(mu)*t.
     * Its positive derivative is radius. Bracketing makes high-e and e=1
     * cases converge without switching to fragile eccentric-anomaly guesses. */
    bool bracketed = false;
    for (int i = 0; i < 128; ++i) {
        if (!isfinite(hi)) break;
        stumpff(alpha * hi * hi, &c, &s);
        if (e * hi * hi * hi * s + q * hi >= target) {
            bracketed = true;
            break;
        }
        hi *= 2.0;
    }
    if (!bracketed) return false;
    double chi = 0.5 * hi;
    for (int i = 0; i < 128; ++i) {
        stumpff(alpha * chi * chi, &c, &s);
        double f = e * chi * chi * chi * s + q * chi - target;
        if (f > 0.0) hi = chi; else lo = chi;
        double next = chi - f / (e * chi * chi * c + q);
        if (!isfinite(next) || next <= lo || next >= hi) next = 0.5 * (lo + hi);
        if (fabs(f) <= 2e-15 * fmax(target, q * sqrt(q))) break;
        chi = next;
    }
    chi *= sign;
    stumpff(alpha * chi * chi, &c, &s);
    /* Lagrange f/g form at periapsis, written in the perifocal frame: x along
     * the periapsis direction, y along the periapsis velocity (prograde).
     * Substituting sqrt(mu)*dt = q*chi + e*chi^3*S and r = q + e*chi^2*C
     * eliminates catastrophic cancellation for parabolic/hyperbolic orbits at
     * r >> q while remaining exact for every eccentricity e >= 0. */
    double speed = sqrt(mu * (1.0 + e) / q);
    double chi2 = chi * chi;
    double chi3 = chi2 * chi;
    Vec3d r = {q - chi2 * c, (q * chi + (e - 1.0) * chi3 * s) * (speed / root_mu), 0.0};
    double distance = vec3d_length(r);
    if (!isfinite(distance) || distance <= 0.0) return false;
    Vec3d v = {root_mu / distance * (alpha * chi3 * s - chi), (q + (e - 1.0) * chi2 * c) / distance * speed, 0.0};
    if (!isfinite(v.x) || !isfinite(v.y)) return false;
    *out = (OrbitState){r, v};
    return true;
}

double orbit_closest_approach_m(Vec3d r, Vec3d v, double mu)
{
    /* Conic geometry: specific angular momentum h = r x v fixes the
     * semi-latus rectum p = |h|^2 / mu, and periapsis is q = p / (1 + e). The
     * eccentricity comes from the eccentricity vector e = (v x h) / mu - r/|r|
     * rather than sqrt(1 + 2 E h^2 / mu^2), whose 1 - 1 cancellation would
     * leave e ~ 1e-8 for a circle. A radial orbit (h = 0) reaches q = 0. */
    double distance = vec3d_length(r);
    if (!(distance > 0.0) || !(mu > 0.0)) return 0.0;
    double energy = 0.5 * vec3d_length_squared(v) - mu / distance;
    if (energy >= 0.0 && vec3d_dot(r, v) >= 0.0) return distance; /* open and receding */
    Vec3d h = vec3d_cross(r, v);
    Vec3d e = vec3d_sub(vec3d_scale(vec3d_cross(v, h), 1.0 / mu), vec3d_scale(r, 1.0 / distance));
    return vec3d_length_squared(h) / (mu * (1.0 + vec3d_length(e)));
}

Vec3d orbit_rotate_to_reference(Vec3d v, double inclination, double node, double periapsis)
{
    /* R = Rz(node) * Rx(inclination) * Rz(periapsis), angles in degrees. */
    double k = SOLAR_PI / 180.0, w = periapsis * k, i = inclination * k, n = node * k;
    double cw = cos(w), sw = sin(w), ci = cos(i), si = sin(i), cn = cos(n), sn = sin(n);
    double x = cw * v.x - sw * v.y, y = sw * v.x + cw * v.y;
    double y_tilted = ci * y - si * v.z, z = si * y + ci * v.z;
    return (Vec3d){cn * x - sn * y_tilted, sn * x + cn * y_tilted, z};
}

Vec3d orbit_ecliptic_to_simulation(Vec3d ecliptic)
{
    /* A -90 degree rotation about X: ecliptic north (+Z) becomes simulation
     * +Y, the "up" axis of the camera, and ecliptic +Y becomes simulation -Z.
     * It is a proper rotation (determinant +1), so prograde motion keeps
     * angular momentum toward north (+Y) and is drawn counterclockwise when
     * viewed from above. Swapping Y and Z instead would mirror the scene. */
    return (Vec3d){ecliptic.x, ecliptic.z, -ecliptic.y};
}

Vec3d orbit_orient(Vec3d v, double inclination, double node, double periapsis)
{
    return orbit_ecliptic_to_simulation(orbit_rotate_to_reference(v, inclination, node, periapsis));
}

double catalog_coordinate(double q, double e, double i, double n, double w, double tp, double epoch, int component)
{
    OrbitState state;
    if (!isfinite(i) || !isfinite(n) || !isfinite(w) || component < 0 || component > 5 ||
        !orbit_state(q * SOLAR_AU_METERS, e, SOLAR_G * SOLAR_SUN_MASS_KG, (epoch - tp) * SOLAR_DAY_SECONDS, &state))
        return NAN;
    Vec3d v = orbit_orient(component < 3 ? state.position_m : state.velocity_mps, i, n, w);
    return component % 3 == 0 ? v.x : component % 3 == 1 ? v.y : v.z;
}

double catalog_period_days(double q, double e)
{
    if (!isfinite(q) || q <= 0.0 || !isfinite(e) || e < 0.0) return NAN;
    if (e >= 1.0) return 0.0;
    double a = q * SOLAR_AU_METERS / (1.0 - e);
    return 2.0 * SOLAR_PI * sqrt(a * a * a / (SOLAR_G * SOLAR_SUN_MASS_KG)) / SOLAR_DAY_SECONDS;
}

Vec3d orbit_icrf_direction(double ra_deg, double dec_deg)
{
    const double degree = SOLAR_PI / 180.0;
    Vec3d equatorial = {cos(dec_deg * degree) * cos(ra_deg * degree), cos(dec_deg * degree) * sin(ra_deg * degree),
        sin(dec_deg * degree)};
    /* Rotating about the shared X axis by minus the J2000 obliquity
     * (23 deg 26' 21.448") takes equatorial coordinates to the ecliptic. */
    return orbit_ecliptic_to_simulation(orbit_rotate_to_reference(equatorial, -SOLAR_J2000_OBLIQUITY_DEG, 0.0, 0.0));
}
