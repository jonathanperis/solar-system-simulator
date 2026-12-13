#include "require_assert.h"
#include "test_helpers.h"

#include <assert.h>
#include <math.h>
#include <stdio.h>
#include <string.h>

#include "sim/constants.h"
#include "sim/diagnostics.h"
#include "sim/solar_system.h"
#include "sim/scene_epoch.h"
#include "sim/lessons.h"
#include "sim/physics.h"

#define assert_close(a, b, eps) ASSERT_CLOSE((a), (b), (eps))

/* Verify a periapsis body state against independent orbital invariants:
 * specific energy E = -mu/(2a), specific angular momentum h = sqrt(mu*a*(1-e^2)),
 * periapsis orthogonality r.v = 0, and prograde +Y angular momentum. */
static void assert_periapsis_invariants(Vec3d r, Vec3d v, double mu, double a_m, double e,
    double expected_q_m, double expected_v_mps)
{
    double dist = vec3d_length(r);
    double speed = vec3d_length(v);
    ASSERT_REL_CLOSE(dist, expected_q_m, 1e-10);
    ASSERT_REL_CLOSE(speed, expected_v_mps, 1e-10);
    double energy = 0.5 * speed * speed - mu / dist;
    ASSERT_REL_CLOSE(energy, -mu / (2.0 * a_m), 1e-12);
    Vec3d h = vec3d_cross(r, v);
    ASSERT_REL_CLOSE(vec3d_length(h), sqrt(mu * a_m * (1.0 - e * e)), 1e-12);
    assert(h.y > 0.0);
    ASSERT_CLOSE(vec3d_dot(r, v), 0.0, 1e-9 * dist * speed);
}

/* Masses are derived from JPL GM values (km^3/s^2) because GM, not mass, is
 * what orbit fits measure. Literal GMs here are copied from the cited JPL
 * pages, so a mass typed independently of its GM fails at 1e-9 relative. */
static void assert_gm(double mass_kg, double gm_km3_s2)
{
    assert(fabs(mass_kg * SOLAR_G / (gm_km3_s2 * 1e9) - 1.0) < 1e-9);
}

static void test_masses_derive_from_cited_gm_values(void)
{
    /* CODATA 2018 G; DE440 GM values from https://ssd.jpl.nasa.gov/astro_par.html
     * and https://ssd.jpl.nasa.gov/planets/phys_par.html (checked 2026-10-06). */
    assert(SOLAR_G == 6.67430e-11);
    assert_gm(SOLAR_SUN_MASS_KG, 132712440041.279419);
}

static void test_sun_body_creation_preserves_fields(void)
{
    Body sun = body_create("Sun", BODY_KIND_STAR, SOLAR_SUN_MASS_KG, SOLAR_SUN_RADIUS_M, vec3d_zero(), vec3d_zero(), true);

    assert(strcmp(sun.name, "Sun") == 0);
    assert(sun.kind == BODY_KIND_STAR);
    assert(sun.id == BODY_ID_UNKNOWN);
    assert(sun.parent_id == BODY_ID_NONE);
    assert_close(sun.mass_kg, SOLAR_SUN_MASS_KG, SOLAR_SUN_MASS_KG * 1e-15);
    assert_close(sun.radius_m, SOLAR_SUN_RADIUS_M, 1e-6);
    assert(sun.fixed);
    assert_close(sun.position_m.x, 0.0, 1e-12);
    assert_close(sun.velocity_mps.x, 0.0, 1e-12);
    assert_close(sun.acceleration_mps2.x, 0.0, 1e-18);
}

static void test_current_scene_bodies_have_stable_catalog_ids_and_parents(void)
{
    SolarSystem system = solar_system_create_sun_mercury_venus_earth_moon_mars_phobos_deimos_vesta_jupiter();

    assert(system.bodies[0].id == BODY_ID_SUN);
    assert(system.bodies[0].parent_id == BODY_ID_NONE);
    assert(system.bodies[1].id == BODY_ID_MERCURY);
    assert(system.bodies[1].parent_id == BODY_ID_SUN);
    assert(system.bodies[2].id == BODY_ID_VENUS);
    assert(system.bodies[2].parent_id == BODY_ID_SUN);
    assert(system.bodies[3].id == BODY_ID_EARTH);
    assert(system.bodies[3].parent_id == BODY_ID_SUN);
    assert(system.bodies[4].id == BODY_ID_MOON);
    assert(system.bodies[4].parent_id == BODY_ID_EARTH);
    assert(system.bodies[5].id == BODY_ID_MARS);
    assert(system.bodies[5].parent_id == BODY_ID_SUN);
    assert(system.bodies[6].id == BODY_ID_PHOBOS);
    assert(system.bodies[6].parent_id == BODY_ID_MARS);
    assert(system.bodies[7].id == BODY_ID_DEIMOS);
    assert(system.bodies[7].parent_id == BODY_ID_MARS);
    assert(system.bodies[8].id == BODY_ID_VESTA);
    assert(system.bodies[8].parent_id == BODY_ID_SUN);
    assert(system.bodies[9].id == BODY_ID_JUPITER);
    assert(system.bodies[9].parent_id == BODY_ID_SUN);
}

static void test_sun_only_system_has_one_real_sun(void)
{
    SolarSystem system = solar_system_create_sun_only();

    assert(system.body_count == 1);
    assert_close(system.elapsed_seconds, 0.0, 1e-12);
    assert(strcmp(system.bodies[0].name, "Sun") == 0);
    assert(system.bodies[0].kind == BODY_KIND_STAR);
    assert_close(system.bodies[0].mass_kg, SOLAR_SUN_MASS_KG, SOLAR_SUN_MASS_KG * 1e-15);
    assert_close(system.bodies[0].radius_m, SOLAR_SUN_RADIUS_M, 1e-6);
    assert(system.bodies[0].fixed);
}

static void test_sun_only_step_advances_time_and_keeps_sun_fixed(void)
{
    SolarSystem system = solar_system_create_sun_only();

    solar_system_step(&system, SOLAR_DAY_SECONDS);

    assert_close(system.elapsed_seconds, SOLAR_DAY_SECONDS, 1e-9);
    assert_close(system.bodies[0].position_m.x, 0.0, 1e-12);
    assert_close(system.bodies[0].position_m.y, 0.0, 1e-12);
    assert_close(system.bodies[0].position_m.z, 0.0, 1e-12);
}

static void test_mercury_constants_are_real_si_values(void)
{
    assert_gm(SOLAR_MERCURY_MASS_KG, 22031.868551);
    assert_close(SOLAR_MERCURY_RADIUS_M, 2439700.0, 1e-6);
    assert_close(SOLAR_MERCURY_SEMI_MAJOR_AXIS_M, 57909050000.0, 1e-3);
    assert_close(SOLAR_MERCURY_ECCENTRICITY, 0.205630, 1e-12);
}

static void test_mercury_perihelion_distance_is_derived_from_orbital_elements(void)
{
    ASSERT_REL_CLOSE(SOLAR_MERCURY_PERIHELION_M, 4.600121204850e10, 1e-11);
}

static void test_mercury_perihelion_speed_matches_vis_viva(void)
{
    Body mercury = solar_system_create_mercury_at_perihelion();
    ASSERT_REL_CLOSE(SOLAR_MERCURY_PERIHELION_SPEED_MPS, 5.897639235171e4, 1e-11);
    assert_periapsis_invariants(mercury.position_m, mercury.velocity_mps,
        SOLAR_G * SOLAR_SUN_MASS_KG, SOLAR_MERCURY_SEMI_MAJOR_AXIS_M, SOLAR_MERCURY_ECCENTRICITY,
        4.600121204850e10, 5.897639235171e4);
}

static void test_venus_constants_are_real_si_values(void)
{
    assert_gm(SOLAR_VENUS_MASS_KG, 324858.592);
    assert_close(SOLAR_VENUS_RADIUS_M, 6051800.0, 1e-6);
    assert_close(SOLAR_VENUS_SEMI_MAJOR_AXIS_M, 108208000000.0, 1e-3);
    assert_close(SOLAR_VENUS_ECCENTRICITY, 0.006772, 1e-12);
}

static void test_venus_perihelion_distance_is_derived_from_orbital_elements(void)
{
    ASSERT_REL_CLOSE(SOLAR_VENUS_PERIHELION_M, 1.074752154240e11, 1e-11);
}

static void test_venus_perihelion_speed_matches_vis_viva(void)
{
    Body venus = solar_system_create_venus_at_perihelion();
    ASSERT_REL_CLOSE(SOLAR_VENUS_PERIHELION_SPEED_MPS, 3.525877497964e4, 1e-11);
    assert_periapsis_invariants(venus.position_m, venus.velocity_mps,
        SOLAR_G * SOLAR_SUN_MASS_KG, SOLAR_VENUS_SEMI_MAJOR_AXIS_M, SOLAR_VENUS_ECCENTRICITY,
        1.074752154240e11, 3.525877497964e4);
}

static void test_earth_constants_are_real_si_values(void)
{
    assert_gm(SOLAR_EARTH_MASS_KG, 398600.435436);
    assert_close(SOLAR_EARTH_RADIUS_M, 6371000.0, 1e-6);
    assert_close(SOLAR_EARTH_SEMI_MAJOR_AXIS_M, 149597887155.76578, 1e-3);
    assert_close(SOLAR_EARTH_ECCENTRICITY, 0.01671022, 1e-12);
}

static void test_earth_perihelion_distance_is_derived_from_orbital_elements(void)
{
    ASSERT_REL_CLOSE(SOLAR_EARTH_PERIHELION_M, 1.470980735499e11, 1e-11);
}

static void test_earth_perihelion_speed_matches_vis_viva(void)
{
    Body earth = solar_system_create_earth_at_perihelion();
    ASSERT_REL_CLOSE(SOLAR_EARTH_PERIHELION_SPEED_MPS, 3.028662770671e4, 1e-11);
    assert_periapsis_invariants(earth.position_m, earth.velocity_mps,
        SOLAR_G * SOLAR_SUN_MASS_KG, SOLAR_EARTH_SEMI_MAJOR_AXIS_M, SOLAR_EARTH_ECCENTRICITY,
        1.470980735499e11, 3.028662770671e4);
}

static void test_moon_constants_are_real_si_values(void)
{
    assert_gm(SOLAR_MOON_MASS_KG, 4902.800118);
    assert_close(SOLAR_MOON_RADIUS_M, 1737400.0, 1e-6);
    assert_close(SOLAR_MOON_SEMI_MAJOR_AXIS_M, 384400000.0, 1e-6);
    assert_close(SOLAR_MOON_ECCENTRICITY, 0.0549, 1e-12);
}

static void test_moon_perigee_distance_is_derived_from_orbital_elements(void)
{
    ASSERT_REL_CLOSE(SOLAR_MOON_PERIGEE_M, 3.632964400000e8, 1e-11);
}

static void test_moon_perigee_speed_matches_earth_moon_vis_viva(void)
{
    Body earth = solar_system_create_earth_at_perihelion();
    Body moon = solar_system_create_moon_at_perigee_near_earth(&earth);
    ASSERT_REL_CLOSE(SOLAR_MOON_PERIGEE_SPEED_MPS, 1.082426923000e3, 1e-11);
    assert_periapsis_invariants(vec3d_sub(moon.position_m, earth.position_m),
        vec3d_sub(moon.velocity_mps, earth.velocity_mps),
        SOLAR_G * (SOLAR_EARTH_MASS_KG + SOLAR_MOON_MASS_KG),
        SOLAR_MOON_SEMI_MAJOR_AXIS_M, SOLAR_MOON_ECCENTRICITY,
        3.632964400000e8, 1.082426923000e3);
}

static void test_mars_constants_are_real_si_values(void)
{
    assert_gm(SOLAR_MARS_MASS_KG, 42828.375214);
    /* JPL mean radius 3389.5 km. */
    assert_close(SOLAR_MARS_RADIUS_M, 3389500.0, 1e-6);
    assert_close(SOLAR_MARS_SEMI_MAJOR_AXIS_M, 227900000000.0, 1e-3);
    assert_close(SOLAR_MARS_ECCENTRICITY, 0.0934, 1e-12);
}

static void test_mars_perihelion_distance_is_derived_from_orbital_elements(void)
{
    ASSERT_REL_CLOSE(SOLAR_MARS_PERIHELION_M, 2.066141400000e11, 1e-11);
}

static void test_mars_aphelion_distance_is_derived_from_orbital_elements(void)
{
    ASSERT_REL_CLOSE(SOLAR_MARS_APHELION_M, 2.491858600000e11, 1e-11);
    ASSERT_REL_CLOSE(0.5 * (SOLAR_MARS_PERIHELION_M + SOLAR_MARS_APHELION_M), SOLAR_MARS_SEMI_MAJOR_AXIS_M, 1e-14);
}

static void test_mars_perihelion_speed_matches_vis_viva(void)
{
    Body mars = solar_system_create_mars_at_perihelion();
    ASSERT_REL_CLOSE(SOLAR_MARS_PERIHELION_SPEED_MPS, 2.650118732261e4, 1e-11);
    assert_periapsis_invariants(mars.position_m, mars.velocity_mps,
        SOLAR_G * SOLAR_SUN_MASS_KG, SOLAR_MARS_SEMI_MAJOR_AXIS_M, SOLAR_MARS_ECCENTRICITY,
        2.066141400000e11, 2.650118732261e4);
}

static void test_phobos_constants_are_real_si_values(void)
{
    /* GM ~ 7.087e-4 km^3/s^2, bulk density ~ 1870 kg/m^3. */
    assert_gm(SOLAR_PHOBOS_MASS_KG, 7.08700000e-4);
    double volume = (4.0 / 3.0) * TEST_PI * SOLAR_PHOBOS_RADIUS_M * SOLAR_PHOBOS_RADIUS_M * SOLAR_PHOBOS_RADIUS_M;
    double density = SOLAR_PHOBOS_MASS_KG / volume;
    assert(density > 1500.0 && density < 2300.0);
    assert_close(SOLAR_PHOBOS_SEMI_MAJOR_AXIS_M, 9377000.0, 1e-6);
    assert_close(SOLAR_PHOBOS_ECCENTRICITY, 0.0151, 1e-12);
}

static void test_deimos_constants_are_real_si_values(void)
{
    /* GM ~ 9.62e-5 km^3/s^2, bulk density ~ 1440 kg/m^3. */
    assert_gm(SOLAR_DEIMOS_MASS_KG, 9.62000000e-5);
    double volume = (4.0 / 3.0) * TEST_PI * SOLAR_DEIMOS_RADIUS_M * SOLAR_DEIMOS_RADIUS_M * SOLAR_DEIMOS_RADIUS_M;
    double density = SOLAR_DEIMOS_MASS_KG / volume;
    assert(density > 1100.0 && density < 2000.0);
    assert_close(SOLAR_DEIMOS_SEMI_MAJOR_AXIS_M, 23460000.0, 1e-6);
    assert_close(SOLAR_DEIMOS_ECCENTRICITY, 0.00033, 1e-12);
}

static void test_phobos_periareion_distance_is_derived_from_orbital_elements(void)
{
    ASSERT_REL_CLOSE(SOLAR_PHOBOS_PERIAREION_M, 9.235407300000e6, 1e-11);
}

static void test_deimos_periareion_distance_is_derived_from_orbital_elements(void)
{
    ASSERT_REL_CLOSE(SOLAR_DEIMOS_PERIAREION_M, 2.345225820000e7, 1e-11);
}

static void test_phobos_apoareion_distance_is_derived_from_orbital_elements(void)
{
    ASSERT_REL_CLOSE(SOLAR_PHOBOS_APOAREION_M, 9.518592700000e6, 1e-11);
    ASSERT_REL_CLOSE(0.5 * (SOLAR_PHOBOS_PERIAREION_M + SOLAR_PHOBOS_APOAREION_M), SOLAR_PHOBOS_SEMI_MAJOR_AXIS_M, 1e-14);
}

static void test_deimos_apoareion_distance_is_derived_from_orbital_elements(void)
{
    ASSERT_REL_CLOSE(SOLAR_DEIMOS_APOAREION_M, 2.346774180000e7, 1e-11);
    ASSERT_REL_CLOSE(0.5 * (SOLAR_DEIMOS_PERIAREION_M + SOLAR_DEIMOS_APOAREION_M), SOLAR_DEIMOS_SEMI_MAJOR_AXIS_M, 1e-14);
}

static void test_phobos_periareion_speed_matches_mars_phobos_vis_viva(void)
{
    Body mars = solar_system_create_mars_at_perihelion();
    Body phobos = solar_system_create_phobos_at_periareion_near_mars(&mars);
    ASSERT_REL_CLOSE(SOLAR_PHOBOS_PERIAREION_SPEED_MPS, 2.169662536806e3, 1e-11);
    assert_periapsis_invariants(vec3d_sub(phobos.position_m, mars.position_m),
        vec3d_sub(phobos.velocity_mps, mars.velocity_mps),
        SOLAR_G * (SOLAR_MARS_MASS_KG + SOLAR_PHOBOS_MASS_KG),
        SOLAR_PHOBOS_SEMI_MAJOR_AXIS_M, SOLAR_PHOBOS_ECCENTRICITY,
        9.235407300000e6, 2.169662536806e3);
}

static void test_deimos_periareion_speed_matches_mars_deimos_vis_viva(void)
{
    Body mars = solar_system_create_mars_at_perihelion();
    Body deimos = solar_system_create_deimos_at_periareion_near_mars(&mars);
    ASSERT_REL_CLOSE(SOLAR_DEIMOS_PERIAREION_SPEED_MPS, 1.351590445936e3, 1e-11);
    assert_periapsis_invariants(vec3d_sub(deimos.position_m, mars.position_m),
        vec3d_sub(deimos.velocity_mps, mars.velocity_mps),
        SOLAR_G * (SOLAR_MARS_MASS_KG + SOLAR_DEIMOS_MASS_KG),
        SOLAR_DEIMOS_SEMI_MAJOR_AXIS_M, SOLAR_DEIMOS_ECCENTRICITY,
        2.345225820000e7, 1.351590445936e3);
}

static void test_vesta_constants_are_real_si_values(void)
{
    assert_gm(SOLAR_VESTA_MASS_KG, 17.2882844);
    assert_close(SOLAR_VESTA_RADIUS_M, 261385.0, 1e-6);
    assert_close(SOLAR_VESTA_SEMI_MAJOR_AXIS_M, 353255320326.53925, 1e-3);
    assert_close(SOLAR_VESTA_ECCENTRICITY, 0.09020374382834395, 1e-15);
}

static void test_vesta_perihelion_distance_is_derived_from_orbital_elements(void)
{
    ASSERT_REL_CLOSE(SOLAR_VESTA_PERIHELION_M, 3.213903679058e11, 1e-11);
}

static void test_vesta_perihelion_speed_matches_vis_viva(void)
{
    Body vesta = solar_system_create_vesta_at_perihelion();
    ASSERT_REL_CLOSE(SOLAR_VESTA_PERIHELION_SPEED_MPS, 2.121745174983e4, 1e-11);
    assert_periapsis_invariants(vesta.position_m, vesta.velocity_mps,
        SOLAR_G * SOLAR_SUN_MASS_KG, SOLAR_VESTA_SEMI_MAJOR_AXIS_M, SOLAR_VESTA_ECCENTRICITY,
        3.213903679058e11, 2.121745174983e4);
}

static void test_jupiter_constants_and_derived_perihelion_state(void)
{
    /* Planet-only Horizons GM; G*M must reproduce it exactly (no system GM). */
    assert_close(SOLAR_G * SOLAR_JUPITER_MASS_KG, 1.266865319e17, 1.266865319e17 * 1e-14);
    assert_close(SOLAR_JUPITER_MASS_KG, 1.8981246e27, 1.8981246e27 * 1e-7);
    assert_close(SOLAR_JUPITER_RADIUS_M, 69911000.0, 1e-6);
    ASSERT_REL_CLOSE(SOLAR_JUPITER_PERIHELION_M, 7.406798311344e11, 1e-11);
    ASSERT_REL_CLOSE(SOLAR_JUPITER_PERIHELION_SPEED_MPS, 1.370569975717e4, 1e-11);
    Body jupiter = solar_system_create_jupiter_at_perihelion();
    assert_periapsis_invariants(jupiter.position_m, jupiter.velocity_mps,
        SOLAR_G * SOLAR_SUN_MASS_KG, SOLAR_JUPITER_SEMI_MAJOR_AXIS_M, SOLAR_JUPITER_ECCENTRICITY,
        7.406798311344e11, 1.370569975717e4);
}

static void test_saturn_constants_and_derived_perihelion_state(void)
{
    assert_close(SOLAR_G * SOLAR_SATURN_MASS_KG, 3.7931206234e16, 3.7931206234e16 * 1e-14);
    assert_close(SOLAR_SATURN_MASS_KG, 5.6831737e26, 5.6831737e26 * 1e-7);
    assert_close(SOLAR_SATURN_RADIUS_M, 58232000.0, 1e-6);
    ASSERT_REL_CLOSE(SOLAR_SATURN_PERIHELION_M, 1.349823607379e12, 1e-11);
    ASSERT_REL_CLOSE(SOLAR_SATURN_PERIHELION_SPEED_MPS, 1.017909427518e4, 1e-11);
    Body saturn = solar_system_create_saturn_at_perihelion();
    assert_periapsis_invariants(saturn.position_m, saturn.velocity_mps,
        SOLAR_G * SOLAR_SUN_MASS_KG, SOLAR_SATURN_SEMI_MAJOR_AXIS_M, SOLAR_SATURN_ECCENTRICITY,
        1.349823607379e12, 1.017909427518e4);
}

static void test_main_scene_holds_the_large_bodies_in_a_stable_order(void)
{
    /* The main scene: the Sun, eight planets, Vesta, the Earth and Mars
     * systems, the 18 major moons (including Charon), and the dwarf planets
     * Pluto, Ceres, Eris, Haumea and Makemake. Small moons live in family
     * scenes. */
    const char *names[] = {"Sun", "Mercury", "Venus", "Earth", "Moon", "Mars", "Phobos", "Deimos", "Vesta", "Jupiter",
        "Io", "Europa", "Ganymede", "Callisto", "Saturn", "Mimas", "Enceladus", "Tethys", "Dione", "Rhea", "Titan",
        "Iapetus", "Uranus", "Ariel", "Umbriel", "Titania", "Oberon", "Miranda", "Neptune", "Triton", "Pluto", "Charon",
        "Ceres", "Eris", "Haumea", "Makemake"};
    SolarSystem system = solar_system_create_current();
    assert(SOLAR_SYSTEM_BODY_CAPACITY == 300);
    assert(system.body_count == sizeof(names) / sizeof(names[0]));
    for (size_t i = 0; i < system.body_count; ++i) {
        assert(strcmp(system.bodies[i].name, names[i]) == 0);
        /* Every main-scene body is massive: no test particles here. */
        assert(system.bodies[i].mass_kg > 0 && system.bodies[i].mass_quality != PHYSICAL_UNKNOWN);
        for (size_t j = 0; j < i; ++j) assert(system.bodies[i].id != system.bodies[j].id);
    }
    assert(system.bodies[9].id == BODY_ID_JUPITER && system.bodies[14].id == BODY_ID_SATURN);
    assert(system.bodies[22].id == BODY_ID_URANUS && system.bodies[28].id == BODY_ID_NEPTUNE);
    assert(solar_system_parent_index(&system, 20) == 14 && solar_system_parent_index(&system, 29) == 28);
    assert(system.bodies[14].parent_id == BODY_ID_SUN);
    assert(system.bodies[30].id == BODY_ID_PLUTO && system.bodies[30].kind == BODY_KIND_DWARF_PLANET);
    assert(solar_system_parent_index(&system, 31) == 30);
    assert(system.bodies[32].id == BODY_ID_CERES && system.bodies[32].kind == BODY_KIND_DWARF_PLANET &&
           system.bodies[32].parent_id == BODY_ID_SUN);
    assert(system.bodies[33].id == BODY_ID_ERIS && system.bodies[33].kind == BODY_KIND_DWARF_PLANET &&
           system.bodies[33].parent_id == BODY_ID_SUN);
    assert(system.bodies[34].id == BODY_ID_HAUMEA && system.bodies[34].kind == BODY_KIND_DWARF_PLANET &&
           system.bodies[34].parent_id == BODY_ID_SUN);
    assert(system.bodies[35].id == BODY_ID_MAKEMAKE && system.bodies[35].kind == BODY_KIND_DWARF_PLANET &&
           system.bodies[35].parent_id == BODY_ID_SUN);
}

static void test_small_body_primaries_start_at_planar_perihelion(void)
{
    const struct { Body body; double a, e; } cases[] = {
        {solar_system_create_pluto_at_perihelion(), SOLAR_PLUTO_SEMI_MAJOR_AXIS_M, SOLAR_PLUTO_ECCENTRICITY},
        {solar_system_create_didymos_at_perihelion(), SOLAR_DIDYMOS_SEMI_MAJOR_AXIS_M, SOLAR_DIDYMOS_ECCENTRICITY},
        {solar_system_create_patroclus_at_perihelion(), SOLAR_PATROCLUS_SEMI_MAJOR_AXIS_M, SOLAR_PATROCLUS_ECCENTRICITY},
    };
    assert_close(SOLAR_G * SOLAR_PLUTO_MASS_KG / 1e9, 869.326, 1e-9);
    assert_close(SOLAR_G * SOLAR_DIDYMOS_MASS_KG / 1e9, 3.51278e-8, 1e-20);
    assert_close(SOLAR_G * SOLAR_PATROCLUS_MASS_KG / 1e9, 0.0740606, 1e-16);
    for (size_t i = 0; i < 3; ++i) {
        Body b = cases[i].body;
        double q = cases[i].a * (1 - cases[i].e);
        double r = vec3d_length(b.position_m), v = vec3d_length(b.velocity_mps);
        assert(fabs(r / q - 1) < 1e-14 && fabs(b.position_m.y) < 1e-6);
        assert(fabs(v / sqrt(SOLAR_G * SOLAR_SUN_MASS_KG * (2 / q - 1 / cases[i].a)) - 1) < 1e-14);
        assert(fabs(vec3d_dot(b.position_m, b.velocity_mps)) < 1e-9 * vec3d_length(b.position_m) * v);
        assert(vec3d_cross(b.position_m, b.velocity_mps).y > 0);
        assert(b.parent_id == BODY_ID_SUN && !b.fixed);
    }
    /* Pluto starts opposite Neptune, far from it despite the overlapping orbits. */
    Body neptune = solar_system_create_neptune_at_perihelion();
    assert(vec3d_length(vec3d_sub(cases[0].body.position_m, neptune.position_m)) > 50 * SOLAR_AU_METERS);
    /* Didymos starts well clear of Earth although its perihelion is 1.01 AU. */
    Body earth = solar_system_create_earth_at_perihelion();
    assert(vec3d_length(vec3d_sub(cases[1].body.position_m, earth.position_m)) > 1.3 * SOLAR_AU_METERS);
    assert(cases[1].body.mass_quality == PHYSICAL_ESTIMATED);
    /* Patroclus, a trojan near L5, starts 60 degrees behind Jupiter: Jupiter's
     * radius turns toward Patroclus's against the prograde (+Y) sense. */
    Body jupiter = solar_system_create_jupiter_at_perihelion();
    Vec3d lead = vec3d_cross(cases[2].body.position_m, jupiter.position_m);
    double separation = atan2(vec3d_length(lead), vec3d_dot(cases[2].body.position_m, jupiter.position_m));
    assert(fabs(separation * 180 / acos(-1.0) - 60) < 1e-9 && lead.y > 0);
    assert(cases[2].body.mass_quality == PHYSICAL_ESTIMATED && cases[2].body.kind == BODY_KIND_ASTEROID);
}

static void test_family_scenes_hold_a_planet_and_its_complete_catalog(void)
{
    const BodyId planets[] = {BODY_ID_JUPITER, BODY_ID_SATURN, BODY_ID_URANUS, BODY_ID_NEPTUNE, BODY_ID_PLUTO, BODY_ID_DIDYMOS,
        BODY_ID_PATROCLUS};
    const size_t majors[] = {4, 7, 5, 1, 1, 0, 0};
    SolarSystem scene;
    assert(!solar_system_create_family(BODY_ID_EARTH, &scene));
    for (size_t k = 0; k < 7; ++k) {
        const SatelliteCatalog *catalog = satellite_catalog_for(planets[k]);
        assert(solar_system_create_family(planets[k], &scene));
        /* Pluto, Didymos and Patroclus are not planets: they occupy index 9. */
        size_t first_moon = SOLAR_FAMILY_SCENE_PLANET_COUNT + (k >= 4);
        assert(scene.body_count == first_moon + catalog->count);
        const BodyId order[] = {BODY_ID_SUN, BODY_ID_MERCURY, BODY_ID_VENUS, BODY_ID_EARTH, BODY_ID_MARS,
            BODY_ID_JUPITER, BODY_ID_SATURN, BODY_ID_URANUS, BODY_ID_NEPTUNE};
        for (size_t i = 0; i < SOLAR_FAMILY_SCENE_PLANET_COUNT; ++i) assert(scene.bodies[i].id == order[i]);
        int planet = solar_system_family_planet_index(planets[k]);
        assert(planet == (int)(k < 4 ? 5 + k : 9) && scene.bodies[planet].id == planets[k]);
        /* Major moons first, then the rest, each in catalog order. */
        size_t index = first_moon;
        for (int pass = 0; pass < 2; ++pass)
            for (size_t i = 0; i < catalog->count; ++i)
                if (catalog->moons[i].major == (pass == 0)) {
                    assert((int)scene.bodies[index].id == catalog->moons[i].code);
                    assert(solar_system_parent_index(&scene, index) == planet);
                    ++index;
                }
        for (size_t i = 0; i < majors[k]; ++i) assert(scene.bodies[first_moon + i].mass_kg > 0);
        for (size_t i = 0; i < scene.body_count; ++i)
            for (size_t j = 0; j < i; ++j) assert(scene.bodies[i].id != scene.bodies[j].id);
    }
    /* Saturn's family is the largest scene and exactly fills the array. */
    assert(solar_system_create_family(BODY_ID_SATURN, &scene) && scene.body_count == SOLAR_SYSTEM_BODY_CAPACITY);
}

static void test_scene_capacity_is_named_and_appends_are_bounded(void)
{
    SolarSystem system = solar_system_create_current();
    assert(SOLAR_CORE_SCENE_BODY_COUNT == 36);
    assert(system.body_count == SOLAR_CORE_SCENE_BODY_COUNT);
    assert(SOLAR_SYSTEM_BODY_CAPACITY >= SOLAR_CORE_SCENE_BODY_COUNT);

    /* A full scene refuses another body and leaves every byte untouched. */
    Body mercury = solar_system_create_mercury_at_perihelion();
    SolarSystem full;
    assert(solar_system_create_family(BODY_ID_SATURN, &full) && full.body_count == SOLAR_SYSTEM_BODY_CAPACITY);
    SolarSystem before = full;
    assert(!solar_system_append(&full, &mercury));
    assert(memcmp(&before, &full, sizeof(full)) == 0);
    SolarSystem small = solar_system_create_sun_only();
    assert(solar_system_append(&small, &mercury));
    assert(small.body_count == 2 && small.bodies[1].id == BODY_ID_MERCURY);
}

/* The intended heliocentric perihelion state belongs to a planet's family
 * barycenter (planet + direct moons, mass-weighted; massless test particles
 * weigh nothing), so the family as a whole follows the intended orbit. */
static void assert_family_follows(const SolarSystem *system, size_t parent, Body intended, double min_shift_m)
{
    double mass = 0.0;
    Vec3d weighted_r = vec3d_zero(), weighted_v = vec3d_zero();
    for (size_t i = 0; i < system->body_count; ++i) {
        const Body *b = &system->bodies[i];
        if (i != parent && b->parent_id != system->bodies[parent].id) continue;
        mass += b->mass_kg;
        weighted_r = vec3d_add(weighted_r, vec3d_scale(vec3d_sub(b->position_m, intended.position_m), b->mass_kg));
        weighted_v = vec3d_add(weighted_v, vec3d_scale(vec3d_sub(b->velocity_mps, intended.velocity_mps), b->mass_kg));
    }
    assert(vec3d_length(vec3d_scale(weighted_r, 1.0 / mass)) < 1e-3);
    assert(vec3d_length(vec3d_scale(weighted_v, 1.0 / mass)) < 1e-9);
    /* The parent itself is displaced opposite its moons. */
    assert(vec3d_length(vec3d_sub(system->bodies[parent].position_m, intended.position_m)) > min_shift_m);
}

static Body epoch_planet(size_t planet_index)
{
    Body body = {0};
    scene_epoch_planet_state(planet_index, &body.position_m, &body.velocity_mps);
    return body;
}

static void test_moon_families_place_their_barycenter_on_the_intended_orbit(void)
{
    Body earth = solar_system_create_earth_at_perihelion();
    Body mars = solar_system_create_mars_at_perihelion();
    SolarSystem pair = solar_system_create_sun_mercury_venus_earth_moon();
    SolarSystem martian = solar_system_create_sun_mercury_venus_earth_moon_mars_phobos_deimos();
    SolarSystem core = solar_system_create_current();
    /* Earth sits ~4,670 km from the Earth-Moon barycenter. */
    assert_family_follows(&pair, 3, earth, 4.0e6);
    assert_family_follows(&martian, 3, earth, 4.0e6);
    assert_family_follows(&martian, 5, mars, 0.05); /* Phobos and Deimos offsets partly cancel: ~0.1 m. */

    /* SPEC A92: scenes start at the 2026-06-09 sky. Each family barycenter
     * takes its Horizons system-barycenter state; the planet is displaced
     * opposite its moons (Saturn ~290 km toward Titan, Pluto ~2,100 km toward
     * Charon, outside Pluto itself). */
    assert_family_follows(&core, 3, epoch_planet(2), 4.0e6);
    assert_family_follows(&core, 5, epoch_planet(3), 0.01);
    assert_family_follows(&core, 9, epoch_planet(4), 1.0e4);
    assert_family_follows(&core, 14, epoch_planet(5), 1.0e5);
    assert_family_follows(&core, 22, epoch_planet(6), 1.0e3);
    assert_family_follows(&core, 28, epoch_planet(7), 1.0e4);
    Body pluto_barycenter = {0};
    assert(scene_epoch_state(BODY_ID_PLUTO, &pluto_barycenter.position_m, &pluto_barycenter.velocity_mps));
    assert_family_follows(&core, 30, pluto_barycenter, SOLAR_PLUTO_RADIUS_M);
    /* Menoetius carries 22% of the pair's mass, so, as for Pluto and Charon,
     * the Patroclus-Menoetius barycenter (~150 km from Patroclus's centre)
     * lies outside Patroclus (56.5 km). */
    SolarSystem patroclus_family;
    Body patroclus_barycenter = {0};
    assert(solar_system_create_family(BODY_ID_PATROCLUS, &patroclus_family));
    assert(scene_epoch_state(BODY_ID_PATROCLUS, &patroclus_barycenter.position_m, &patroclus_barycenter.velocity_mps));
    assert_family_follows(&patroclus_family, 9, patroclus_barycenter, SOLAR_PATROCLUS_RADIUS_M);
    for (BodyId planet = BODY_ID_JUPITER; planet != BODY_ID_NONE;
         planet = planet == BODY_ID_JUPITER ? BODY_ID_SATURN : planet == BODY_ID_SATURN ? BODY_ID_URANUS
             : planet == BODY_ID_URANUS ? BODY_ID_NEPTUNE : BODY_ID_NONE) {
        SolarSystem family;
        assert(solar_system_create_family(planet, &family));
        int index = solar_system_family_planet_index(planet);
        assert_family_follows(&family, (size_t)index, epoch_planet((size_t)index - 1), 1.0e2);
    }

    /* Moons sit at their pinned planetocentric states. */
    Vec3d r, v;
    assert(scene_epoch_state(BODY_ID_MOON, &r, &v));
    assert(vec3d_length(vec3d_sub(vec3d_sub(core.bodies[4].position_m, core.bodies[3].position_m), r)) < 1e-4);
    assert(vec3d_length(vec3d_sub(vec3d_sub(core.bodies[4].velocity_mps, core.bodies[3].velocity_mps), v)) < 1e-9);
    /* Independent of the snapshot: geocentric, between lunar perigee and
     * apogee (356,400-406,700 km) at about 1 km/s. A topocentric or
     * heliocentric centre fails this. */
    assert(vec3d_length(r) > 3.56e8 && vec3d_length(r) < 4.07e8);
    assert(vec3d_length(v) > 950.0 && vec3d_length(v) < 1090.0);
    assert(scene_epoch_state(BODY_ID_IO, &r, &v));
    assert(vec3d_length(vec3d_sub(vec3d_sub(core.bodies[10].position_m, core.bodies[9].position_m), r)) < 1e-4);
    /* Vesta and the inner planets are heliocentric epoch states as given. */
    assert(scene_epoch_state(BODY_ID_VESTA, &r, &v));
    assert(vec3d_length(vec3d_sub(core.bodies[8].position_m, r)) == 0);
    Body mercury = epoch_planet(0);
    assert(vec3d_length(vec3d_sub(core.bodies[1].position_m, mercury.position_m)) == 0);
}

/* SPEC A94: oblateness belongs to scene planets, never to lesson bodies. */
static void test_oblateness_is_set_on_scene_planets_only(void)
{
    SolarSystem core = solar_system_create_current();
    for (size_t i = 0; i < core.body_count; ++i) {
        const Body *b = &core.bodies[i];
        bool oblate = b->id == BODY_ID_EARTH || b->id == BODY_ID_MARS || b->id == BODY_ID_JUPITER ||
            b->id == BODY_ID_SATURN || b->id == BODY_ID_URANUS || b->id == BODY_ID_NEPTUNE;
        assert((b->j2 > 0) == oblate);
        if (oblate) assert(fabs(vec3d_length(b->pole) - 1) < 1e-12 && b->j2_radius_m > b->radius_m * 0.98);
    }
    /* Saturn's pole sits ~28 degrees from ecliptic north (+Y). */
    assert(acos(core.bodies[14].pole.y) * 180 / acos(-1.0) > 25 && acos(core.bodies[14].pole.y) * 180 / acos(-1.0) < 30);
    SolarSystem lesson;
    assert(lesson_create(LESSON_EARTH_MOON, 1, &lesson) && lesson.bodies[0].j2 == 0);
    assert(solar_system_create_earth_at_perihelion().j2 == 0);
}

/* The kernel's accelerations in plain scalar form (V3, A94): every massive
 * source in index order through gravitational_acceleration_from, then each
 * oblate primary in index order applying its moons' J2 terms and reactions in
 * index order through physics_oblateness_acceleration. */
static void scalar_reference_accelerations(const Body *bodies, size_t count, Vec3d *out)
{
    for (size_t i = 0; i < count; ++i) {
        out[i] = vec3d_zero();
        for (size_t j = 0; j < count; ++j)
            if (bodies[j].mass_kg != 0.0) out[i] = vec3d_add(out[i], gravitational_acceleration_from(&bodies[i], &bodies[j]));
    }
    for (size_t p = 0; p < count; ++p) {
        if (!(bodies[p].j2 > 0.0)) continue;
        for (size_t i = 0; i < count; ++i) {
            if (i == p || bodies[i].parent_id != bodies[p].id) continue;
            Vec3d a = physics_oblateness_acceleration(&bodies[p], &bodies[i]);
            out[i] = vec3d_add(out[i], a);
            out[p] = vec3d_sub(out[p], vec3d_scale(a, bodies[i].mass_kg / bodies[p].mass_kg));
        }
    }
}

static void assert_kernel_matches_scalar_reference(SolarSystem *system)
{
    static Vec3d expected[SOLAR_SYSTEM_BODY_CAPACITY];
    /* One step first, so the comparison runs on evolved, fully 3D states. */
    physics_step(system->bodies, system->body_count, 15);
    scalar_reference_accelerations(system->bodies, system->body_count, expected);
    physics_compute_accelerations(system->bodies, system->body_count);
    for (size_t i = 0; i < system->body_count; ++i)
        assert(!memcmp(&system->bodies[i].acceleration_mps2, &expected[i], sizeof(Vec3d)));
}

/* SPEC A82/A97: the vectorized gravity kernel and the inlined J2 loop are
 * performance restructurings only. Their results must equal the scalar
 * formulas bit for bit in every astronomy scene and lesson, including a moon
 * at its primary's centre and two oblate primaries with massive and massless
 * moons. */
static void test_kernel_matches_the_scalar_formulas_bit_for_bit(void)
{
    for (int preset = 0; preset < LESSON_COUNT; ++preset) {
        SolarSystem system;
        assert(lesson_create((LessonPreset)preset, 1, &system));
        assert_kernel_matches_scalar_reference(&system);
    }
    SolarSystem custom = {0};
    Body sun = body_create_identified("Sun", BODY_KIND_STAR, BODY_ID_SUN, BODY_ID_NONE, SOLAR_SUN_MASS_KG,
        SOLAR_SUN_RADIUS_M, vec3d_zero(), vec3d_zero(), true);
    Body planet = body_create_identified("Planet", BODY_KIND_PLANET, (BodyId)100, BODY_ID_SUN, 5.7e26, 6e7,
        (Vec3d){1.4e12, 2e10, -3e11}, (Vec3d){2e3, 1e2, 9e3}, false);
    planet.j2 = 0.0163;
    planet.j2_radius_m = 6.0e7;
    planet.pole = (Vec3d){0.0, 0.8829475928589269, 0.4694715627858908};
    Body other = planet;
    other.id = (BodyId)200;
    other.position_m = (Vec3d){-7e11, -1e10, 2e11};
    other.pole = (Vec3d){0.0, 1.0, 0.0};
    custom.bodies[custom.body_count++] = sun;
    custom.bodies[custom.body_count++] = planet;
    custom.bodies[custom.body_count++] = other;
    for (int i = 0; i < 6; ++i) {
        const Body *parent = &custom.bodies[1 + i % 2];
        Body moon = body_create_identified("Moon", BODY_KIND_MOON, (BodyId)(300 + i), parent->id, i < 2 ? 1e21 : 0.0, 1e5,
            vec3d_add(parent->position_m, (Vec3d){(1 + i) * 1.1e8, (i - 3) * 2.3e7, (2 - i) * 4.7e7}),
            vec3d_add(parent->velocity_mps, (Vec3d){-1e3, 4e3 + 300 * i, 2e2}), false);
        custom.bodies[custom.body_count++] = moon;
    }
    /* A massless tracer exactly at its oblate primary's centre feels nothing. */
    Body centred = custom.bodies[2];
    centred.id = (BodyId)400;
    centred.parent_id = custom.bodies[2].id;
    centred.mass_kg = 0.0;
    centred.j2 = 0.0;
    custom.bodies[custom.body_count++] = centred;
    physics_compute_accelerations(custom.bodies, custom.body_count);
    Vec3d expected[16];
    scalar_reference_accelerations(custom.bodies, custom.body_count, expected);
    for (size_t i = 0; i < custom.body_count; ++i)
        assert(!memcmp(&custom.bodies[i].acceleration_mps2, &expected[i], sizeof(Vec3d)));
    assert_kernel_matches_scalar_reference(&custom);
}

static void test_scene_dates_count_from_the_epoch(void)
{
    char date[32];
    assert(scene_epoch_format_date(0, date, sizeof(date)) && strcmp(date, "2026-06-09 00:00 TDB") == 0);
    assert(scene_epoch_format_date(365 * 86400.0 + 3600 * 13.5, date, sizeof(date)) && strcmp(date, "2027-06-09 13:30 TDB") == 0);
    assert(scene_epoch_format_date((365 + 365 + 265) * 86400.0, date, sizeof(date)) && strcmp(date, "2029-02-28 00:00 TDB") == 0);
    /* Leap day 2028-02-29 (630 days after 2026-06-09), pre-epoch negative seconds,
     * and 23:59:59.9999 minute rollover onto the next civil day. */
    assert(scene_epoch_format_date(630.0 * 86400.0, date, sizeof(date)) && strcmp(date, "2028-02-29 00:00 TDB") == 0);
    assert(scene_epoch_format_date(-86400.0, date, sizeof(date)) && strcmp(date, "2026-06-08 00:00 TDB") == 0);
    assert(scene_epoch_format_date(86399.99999, date, sizeof(date)) && strcmp(date, "2026-06-10 00:00 TDB") == 0);
    /* Guards: small buffer, NULL/zero size, non-finite, and out-of-range years (<0 or >9999). */
    assert(!scene_epoch_format_date(0, date, 8));
    assert(!scene_epoch_format_date(0, NULL, sizeof(date)));
    assert(!scene_epoch_format_date(0, date, 0));
    assert(!scene_epoch_format_date(NAN, date, sizeof(date)));
    assert(!scene_epoch_format_date(INFINITY, date, sizeof(date)));
    assert(!scene_epoch_format_date(-INFINITY, date, sizeof(date)));
    assert(!scene_epoch_format_date(1e20, date, sizeof(date)));
    assert(!scene_epoch_format_date(-1e20, date, sizeof(date)));
    assert(!scene_epoch_format_date(-2030.0 * 365.25 * 86400.0, date, sizeof(date)));
    assert(!scene_epoch_format_date(8000.0 * 365.25 * 86400.0, date, sizeof(date)));
    /* 2026-06-09 00:00 UTC is 69.184 s before 00:00 TDB; a day later in UTC
     * is a day plus the offset into the scene (A133). */
    double epoch_unix = (SOLAR_SCENE_EPOCH_JD - 2440587.5) * 86400.0;
    assert(fabs(scene_epoch_seconds_at_unix_time(epoch_unix) - 69.184) < 1e-6);
    assert(fabs(scene_epoch_seconds_at_unix_time(epoch_unix + 86400.0) - (86400.0 + 69.184)) < 1e-6);

    /* Index lookup edge cases and body_create physical-quality defaults. */
    SolarSystem core = solar_system_create_current();
    assert(solar_system_parent_index(&core, core.body_count) == -1);
    SolarSystem orphan = solar_system_create_sun_only();
    Body stray = body_create_identified("Stray", BODY_KIND_MOON, (BodyId)99999, (BodyId)88888,
        0.0, 0.0, vec3d_zero(), vec3d_zero(), false);
    assert(stray.mass_quality == PHYSICAL_UNKNOWN && stray.radius_quality == PHYSICAL_UNKNOWN);
    assert(solar_system_append(&orphan, &stray));
    assert(solar_system_parent_index(&orphan, 1) == -1);
    assert(solar_system_family_planet_index(BODY_ID_EARTH) == -1);
    assert(solar_system_family_planet_index(BODY_ID_NONE) == -1);
}

static void test_mercury_body_starts_at_perihelion_with_tangential_velocity(void)
{
    Body mercury = solar_system_create_mercury_at_perihelion();

    assert(strcmp(mercury.name, "Mercury") == 0);
    assert(mercury.kind == BODY_KIND_PLANET);
    assert(!mercury.fixed);
    assert_close(mercury.mass_kg, SOLAR_MERCURY_MASS_KG, SOLAR_MERCURY_MASS_KG * 1e-12);
    assert_close(mercury.radius_m, SOLAR_MERCURY_RADIUS_M, 1e-6);
    assert_close(mercury.position_m.x, SOLAR_MERCURY_PERIHELION_M, 1e-3);
    assert_close(mercury.position_m.y, 0.0, 1e-12);
    assert_close(mercury.position_m.z, 0.0, 1e-12);
    assert_close(mercury.velocity_mps.x, 0.0, 1e-12);
    assert_close(mercury.velocity_mps.y, 0.0, 1e-12);
    assert_close(mercury.velocity_mps.z, -SOLAR_MERCURY_PERIHELION_SPEED_MPS, 1e-6);
}

static void test_venus_body_starts_at_perihelion_with_tangential_velocity(void)
{
    Body venus = solar_system_create_venus_at_perihelion();

    assert(strcmp(venus.name, "Venus") == 0);
    assert(venus.kind == BODY_KIND_PLANET);
    assert(!venus.fixed);
    assert_close(venus.mass_kg, SOLAR_VENUS_MASS_KG, SOLAR_VENUS_MASS_KG * 1e-12);
    assert_close(venus.radius_m, SOLAR_VENUS_RADIUS_M, 1e-6);
    assert_close(venus.position_m.x, -SOLAR_VENUS_PERIHELION_M, 1e-3);
    assert_close(venus.position_m.y, 0.0, 1e-12);
    assert_close(venus.position_m.z, 0.0, 1e-12);
    assert_close(venus.velocity_mps.x, 0.0, 1e-12);
    assert_close(venus.velocity_mps.y, 0.0, 1e-12);
    assert_close(venus.velocity_mps.z, SOLAR_VENUS_PERIHELION_SPEED_MPS, 1e-6);
}

static void test_earth_body_starts_at_perihelion_with_tangential_velocity(void)
{
    Body earth = solar_system_create_earth_at_perihelion();

    assert(strcmp(earth.name, "Earth") == 0);
    assert(earth.kind == BODY_KIND_PLANET);
    assert(!earth.fixed);
    assert_close(earth.mass_kg, SOLAR_EARTH_MASS_KG, SOLAR_EARTH_MASS_KG * 1e-12);
    assert_close(earth.radius_m, SOLAR_EARTH_RADIUS_M, 1e-6);
    assert_close(earth.position_m.x, 0.0, 1e-12);
    assert_close(earth.position_m.y, 0.0, 1e-12);
    assert_close(earth.position_m.z, -SOLAR_EARTH_PERIHELION_M, 1e-3);
    assert_close(earth.velocity_mps.x, -SOLAR_EARTH_PERIHELION_SPEED_MPS, 1e-6);
    assert_close(earth.velocity_mps.y, 0.0, 1e-12);
    assert_close(earth.velocity_mps.z, 0.0, 1e-12);
}

static void test_moon_body_starts_at_earth_relative_perigee_with_tangential_velocity(void)
{
    Body earth = solar_system_create_earth_at_perihelion();
    Body moon = solar_system_create_moon_at_perigee_near_earth(&earth);
    Vec3d earth_to_moon = vec3d_sub(moon.position_m, earth.position_m);
    Vec3d relative_velocity = vec3d_sub(moon.velocity_mps, earth.velocity_mps);

    assert(strcmp(moon.name, "Moon") == 0);
    assert(moon.kind == BODY_KIND_MOON);
    assert(!moon.fixed);
    assert_close(moon.mass_kg, SOLAR_MOON_MASS_KG, SOLAR_MOON_MASS_KG * 1e-12);
    assert_close(moon.radius_m, SOLAR_MOON_RADIUS_M, 1e-6);
    assert_close(earth_to_moon.x, SOLAR_MOON_PERIGEE_M, 1e-6);
    assert_close(earth_to_moon.y, 0.0, 1e-12);
    assert_close(earth_to_moon.z, 0.0, 1e-12);
    assert_close(relative_velocity.x, 0.0, 1e-12);
    assert_close(relative_velocity.y, 0.0, 1e-12);
    assert_close(relative_velocity.z, -SOLAR_MOON_PERIGEE_SPEED_MPS, 1e-9);
}

static void test_mars_body_starts_at_perihelion_with_tangential_velocity(void)
{
    Body mars = solar_system_create_mars_at_perihelion();

    assert(strcmp(mars.name, "Mars") == 0);
    assert(mars.kind == BODY_KIND_PLANET);
    assert(!mars.fixed);
    assert_close(mars.mass_kg, SOLAR_MARS_MASS_KG, SOLAR_MARS_MASS_KG * 1e-12);
    assert_close(mars.radius_m, SOLAR_MARS_RADIUS_M, 1e-6);
    assert_close(mars.position_m.x, 0.0, 1e-12);
    assert_close(mars.position_m.y, 0.0, 1e-12);
    assert_close(mars.position_m.z, SOLAR_MARS_PERIHELION_M, 1e-3);
    assert_close(mars.velocity_mps.x, SOLAR_MARS_PERIHELION_SPEED_MPS, 1e-6);
    assert_close(mars.velocity_mps.y, 0.0, 1e-12);
    assert_close(mars.velocity_mps.z, 0.0, 1e-12);
}


static void test_phobos_body_starts_at_mars_relative_periareion_with_tangential_velocity(void)
{
    Body mars = solar_system_create_mars_at_perihelion();
    Body phobos = solar_system_create_phobos_at_periareion_near_mars(&mars);
    Vec3d mars_to_phobos = vec3d_sub(phobos.position_m, mars.position_m);
    Vec3d relative_velocity = vec3d_sub(phobos.velocity_mps, mars.velocity_mps);

    assert(strcmp(phobos.name, "Phobos") == 0);
    assert(phobos.kind == BODY_KIND_MOON);
    assert(!phobos.fixed);
    assert_close(phobos.mass_kg, SOLAR_PHOBOS_MASS_KG, SOLAR_PHOBOS_MASS_KG * 1e-12);
    assert_close(phobos.radius_m, SOLAR_PHOBOS_RADIUS_M, 1e-9);
    assert_close(mars_to_phobos.x, SOLAR_PHOBOS_PERIAREION_M, 1e-6);
    assert_close(mars_to_phobos.y, 0.0, 1e-12);
    assert_close(mars_to_phobos.z, 0.0, 1e-12);
    assert_close(relative_velocity.x, 0.0, 1e-12);
    assert_close(relative_velocity.y, 0.0, 1e-12);
    assert_close(relative_velocity.z, -SOLAR_PHOBOS_PERIAREION_SPEED_MPS, 1e-9);
}

static void test_phobos_orbit_starts_in_ecliptic_render_plane(void)
{
    Body mars = solar_system_create_mars_at_perihelion();
    Body phobos = solar_system_create_phobos_at_periareion_near_mars(&mars);
    Vec3d relative_velocity = vec3d_sub(phobos.velocity_mps, mars.velocity_mps);

    assert_close(relative_velocity.y, 0.0, 1e-12);
    assert(fabs(relative_velocity.z) > 0.0);
}

static void test_deimos_body_starts_at_mars_relative_periareion_with_tangential_velocity(void)
{
    Body mars = solar_system_create_mars_at_perihelion();
    Body deimos = solar_system_create_deimos_at_periareion_near_mars(&mars);
    Vec3d mars_to_deimos = vec3d_sub(deimos.position_m, mars.position_m);
    Vec3d relative_velocity = vec3d_sub(deimos.velocity_mps, mars.velocity_mps);

    assert(strcmp(deimos.name, "Deimos") == 0);
    assert(deimos.kind == BODY_KIND_MOON);
    assert(!deimos.fixed);
    assert_close(deimos.mass_kg, SOLAR_DEIMOS_MASS_KG, SOLAR_DEIMOS_MASS_KG * 1e-12);
    assert_close(deimos.radius_m, SOLAR_DEIMOS_RADIUS_M, 1e-9);
    assert_close(mars_to_deimos.x, -SOLAR_DEIMOS_PERIAREION_M, 1e-6);
    assert_close(mars_to_deimos.y, 0.0, 1e-12);
    assert_close(mars_to_deimos.z, 0.0, 1e-12);
    assert_close(relative_velocity.x, 0.0, 1e-12);
    assert_close(relative_velocity.y, 0.0, 1e-12);
    assert_close(relative_velocity.z, SOLAR_DEIMOS_PERIAREION_SPEED_MPS, 1e-9);
}

static void test_deimos_orbit_starts_in_ecliptic_render_plane(void)
{
    Body mars = solar_system_create_mars_at_perihelion();
    Body deimos = solar_system_create_deimos_at_periareion_near_mars(&mars);
    Vec3d relative_velocity = vec3d_sub(deimos.velocity_mps, mars.velocity_mps);

    assert_close(relative_velocity.y, 0.0, 1e-12);
    assert(fabs(relative_velocity.z) > 0.0);
}

static void test_vesta_body_starts_at_perihelion_with_tangential_velocity(void)
{
    Body vesta = solar_system_create_vesta_at_perihelion();

    assert(strcmp(vesta.name, "Vesta") == 0);
    assert(vesta.kind == BODY_KIND_ASTEROID);
    assert(vesta.id == BODY_ID_VESTA);
    assert(vesta.parent_id == BODY_ID_SUN);
    assert(!vesta.fixed);
    assert_close(vesta.mass_kg, SOLAR_VESTA_MASS_KG, SOLAR_VESTA_MASS_KG * 1e-12);
    assert_close(vesta.radius_m, SOLAR_VESTA_RADIUS_M, 1e-6);
    assert_close(vesta.position_m.x, SOLAR_VESTA_PERIHELION_M, 1e-3);
    assert_close(vesta.position_m.y, 0.0, 1e-12);
    assert_close(vesta.position_m.z, 0.0, 1e-12);
    assert_close(vesta.velocity_mps.x, 0.0, 1e-12);
    assert_close(vesta.velocity_mps.y, 0.0, 1e-12);
    assert_close(vesta.velocity_mps.z, -SOLAR_VESTA_PERIHELION_SPEED_MPS, 1e-6);
}

static void test_jupiter_body_starts_at_perihelion_with_tangential_velocity(void)
{
    Body jupiter = solar_system_create_jupiter_at_perihelion();

    assert(strcmp(jupiter.name, "Jupiter") == 0);
    assert(jupiter.kind == BODY_KIND_PLANET);
    assert(jupiter.id == BODY_ID_JUPITER);
    assert(jupiter.parent_id == BODY_ID_SUN);
    assert(!jupiter.fixed);
    assert_close(jupiter.mass_kg, SOLAR_JUPITER_MASS_KG, SOLAR_JUPITER_MASS_KG * 1e-12);
    assert_close(jupiter.radius_m, SOLAR_JUPITER_RADIUS_M, 1e-6);
    assert_close(jupiter.position_m.x, -SOLAR_JUPITER_PERIHELION_M, 1e-3);
    assert_close(jupiter.position_m.y, 0.0, 1e-12);
    assert_close(jupiter.position_m.z, 0.0, 1e-12);
    assert_close(jupiter.velocity_mps.x, 0.0, 1e-12);
    assert_close(jupiter.velocity_mps.y, 0.0, 1e-12);
    assert_close(jupiter.velocity_mps.z, SOLAR_JUPITER_PERIHELION_SPEED_MPS, 1e-6);
}

static void test_saturn_body_starts_at_perihelion_with_tangential_velocity(void)
{
    Body saturn = solar_system_create_saturn_at_perihelion();

    assert(strcmp(saturn.name, "Saturn") == 0);
    assert(saturn.kind == BODY_KIND_PLANET);
    assert(saturn.id == BODY_ID_SATURN);
    assert(saturn.parent_id == BODY_ID_SUN);
    assert(!saturn.fixed);
    assert_close(saturn.mass_kg, SOLAR_SATURN_MASS_KG, SOLAR_SATURN_MASS_KG * 1e-12);
    assert_close(saturn.radius_m, SOLAR_SATURN_RADIUS_M, 1e-6);
    assert_close(saturn.position_m.x, 0.0, 1e-12);
    assert_close(saturn.position_m.y, 0.0, 1e-12);
    assert_close(saturn.position_m.z, -SOLAR_SATURN_PERIHELION_M, 1e-3);
    assert_close(saturn.velocity_mps.x, -SOLAR_SATURN_PERIHELION_SPEED_MPS, 1e-6);
    assert_close(saturn.velocity_mps.y, 0.0, 1e-12);
    assert_close(saturn.velocity_mps.z, 0.0, 1e-12);
}

static void test_sun_mercury_system_has_two_expected_bodies(void)
{
    SolarSystem system = solar_system_create_sun_mercury();

    assert(system.body_count == 2);
    assert(strcmp(system.bodies[0].name, "Sun") == 0);
    assert(strcmp(system.bodies[1].name, "Mercury") == 0);
    assert(system.bodies[0].fixed);
    assert(!system.bodies[1].fixed);
    assert(system.bodies[1].kind == BODY_KIND_PLANET);
}

static void test_sun_mercury_venus_system_has_three_expected_bodies(void)
{
    SolarSystem system = solar_system_create_sun_mercury_venus();

    assert(system.body_count == 3);
    assert(strcmp(system.bodies[0].name, "Sun") == 0);
    assert(strcmp(system.bodies[1].name, "Mercury") == 0);
    assert(strcmp(system.bodies[2].name, "Venus") == 0);
    assert(system.bodies[0].fixed);
    assert(!system.bodies[1].fixed);
    assert(!system.bodies[2].fixed);
    assert(system.bodies[2].kind == BODY_KIND_PLANET);
}

static void test_sun_mercury_venus_earth_system_has_four_expected_bodies(void)
{
    SolarSystem system = solar_system_create_sun_mercury_venus_earth();

    assert(system.body_count == 4);
    assert(strcmp(system.bodies[0].name, "Sun") == 0);
    assert(strcmp(system.bodies[1].name, "Mercury") == 0);
    assert(strcmp(system.bodies[2].name, "Venus") == 0);
    assert(strcmp(system.bodies[3].name, "Earth") == 0);
    assert(system.bodies[0].fixed);
    assert(!system.bodies[1].fixed);
    assert(!system.bodies[2].fixed);
    assert(!system.bodies[3].fixed);
    assert(system.bodies[3].kind == BODY_KIND_PLANET);
}

static void test_sun_mercury_venus_earth_moon_system_has_five_expected_bodies(void)
{
    SolarSystem system = solar_system_create_sun_mercury_venus_earth_moon();

    assert(system.body_count == 5);
    assert(strcmp(system.bodies[0].name, "Sun") == 0);
    assert(strcmp(system.bodies[1].name, "Mercury") == 0);
    assert(strcmp(system.bodies[2].name, "Venus") == 0);
    assert(strcmp(system.bodies[3].name, "Earth") == 0);
    assert(strcmp(system.bodies[4].name, "Moon") == 0);
    assert(system.bodies[0].fixed);
    assert(!system.bodies[4].fixed);
    assert(system.bodies[4].kind == BODY_KIND_MOON);
}

static void test_sun_mercury_venus_earth_moon_mars_system_has_six_expected_bodies(void)
{
    SolarSystem system = solar_system_create_sun_mercury_venus_earth_moon_mars();

    assert(system.body_count == 6);
    assert(strcmp(system.bodies[0].name, "Sun") == 0);
    assert(strcmp(system.bodies[1].name, "Mercury") == 0);
    assert(strcmp(system.bodies[2].name, "Venus") == 0);
    assert(strcmp(system.bodies[3].name, "Earth") == 0);
    assert(strcmp(system.bodies[4].name, "Moon") == 0);
    assert(strcmp(system.bodies[5].name, "Mars") == 0);
    assert(system.bodies[0].fixed);
    assert(!system.bodies[5].fixed);
    assert(system.bodies[5].kind == BODY_KIND_PLANET);
}


static void test_sun_mercury_venus_earth_moon_mars_phobos_deimos_system_has_eight_expected_bodies(void)
{
    SolarSystem system = solar_system_create_sun_mercury_venus_earth_moon_mars_phobos_deimos();

    assert(system.body_count == 8);
    assert(strcmp(system.bodies[0].name, "Sun") == 0);
    assert(strcmp(system.bodies[1].name, "Mercury") == 0);
    assert(strcmp(system.bodies[2].name, "Venus") == 0);
    assert(strcmp(system.bodies[3].name, "Earth") == 0);
    assert(strcmp(system.bodies[4].name, "Moon") == 0);
    assert(strcmp(system.bodies[5].name, "Mars") == 0);
    assert(strcmp(system.bodies[6].name, "Phobos") == 0);
    assert(strcmp(system.bodies[7].name, "Deimos") == 0);
    assert(system.bodies[0].fixed);
    assert(!system.bodies[6].fixed);
    assert(!system.bodies[7].fixed);
    assert(system.bodies[6].kind == BODY_KIND_MOON);
    assert(system.bodies[7].kind == BODY_KIND_MOON);
}

static void test_current_scene_has_ten_expected_bodies(void)
{
    SolarSystem system = solar_system_create_sun_mercury_venus_earth_moon_mars_phobos_deimos_vesta_jupiter();

    assert(system.body_count == 10);
    assert(strcmp(system.bodies[8].name, "Vesta") == 0);
    assert(!system.bodies[8].fixed);
    assert(system.bodies[8].kind == BODY_KIND_ASTEROID);
    assert(strcmp(system.bodies[9].name, "Jupiter") == 0);
    assert(!system.bodies[9].fixed);
    assert(system.bodies[9].kind == BODY_KIND_PLANET);
}

static void test_mercury_acceleration_points_toward_sun_at_perihelion(void)
{
    SolarSystem system = solar_system_create_sun_mercury();

    solar_system_step(&system, 0.0);

    assert(system.bodies[1].acceleration_mps2.x < 0.0);
    assert_close(system.bodies[1].acceleration_mps2.y, 0.0, 1e-18);
    assert_close(system.bodies[1].acceleration_mps2.z, 0.0, 1e-18);
}

static void test_mercury_moves_after_one_day_while_sun_stays_fixed(void)
{
    SolarSystem system = solar_system_create_sun_mercury();
    Vec3d initial_mercury_position = system.bodies[1].position_m;

    solar_system_step(&system, SOLAR_DAY_SECONDS);

    assert_close(system.bodies[0].position_m.x, 0.0, 1e-12);
    assert_close(system.bodies[0].position_m.y, 0.0, 1e-12);
    assert_close(system.bodies[0].position_m.z, 0.0, 1e-12);
    assert(system.bodies[1].position_m.x < initial_mercury_position.x);
    assert(system.bodies[1].position_m.z < initial_mercury_position.z);
}

static void test_mercury_roughly_returns_after_one_orbit(void)
{
    SolarSystem system = solar_system_create_sun_mercury();
    Vec3d initial = system.bodies[1].position_m;
    const double dt_seconds = 6.0 * 60.0 * 60.0;
    const int steps = (int)((87.9677 * SOLAR_DAY_SECONDS) / dt_seconds);

    for (int i = 0; i < steps; ++i) {
        solar_system_step(&system, dt_seconds);
    }

    double distance_from_initial = vec3d_length(vec3d_sub(system.bodies[1].position_m, initial));
    assert(distance_from_initial < 0.01 * SOLAR_AU_METERS);
}

static void test_venus_acceleration_points_toward_sun_at_perihelion(void)
{
    SolarSystem system = solar_system_create_sun_mercury_venus();

    solar_system_step(&system, 0.0);

    assert(system.bodies[2].acceleration_mps2.x > 0.0);
    assert_close(system.bodies[2].acceleration_mps2.y, 0.0, 1e-18);
    assert_close(system.bodies[2].acceleration_mps2.z, 0.0, 1e-18);
}

static void test_venus_moves_after_one_day_while_sun_stays_fixed(void)
{
    SolarSystem system = solar_system_create_sun_mercury_venus();
    Vec3d initial_venus_position = system.bodies[2].position_m;

    solar_system_step(&system, SOLAR_DAY_SECONDS);

    assert_close(system.bodies[0].position_m.x, 0.0, 1e-12);
    assert_close(system.bodies[0].position_m.y, 0.0, 1e-12);
    assert_close(system.bodies[0].position_m.z, 0.0, 1e-12);
    assert(system.bodies[2].position_m.x > initial_venus_position.x);
    assert(system.bodies[2].position_m.z > initial_venus_position.z);
}

static void test_venus_roughly_returns_after_one_orbit(void)
{
    SolarSystem system = solar_system_create_sun_mercury_venus();
    Vec3d initial = system.bodies[2].position_m;
    const double dt_seconds = 12.0 * 60.0 * 60.0;
    const int steps = (int)((224.6947 * SOLAR_DAY_SECONDS) / dt_seconds);

    for (int i = 0; i < steps; ++i) {
        solar_system_step(&system, dt_seconds);
    }

    double distance_from_initial = vec3d_length(vec3d_sub(system.bodies[2].position_m, initial));
    assert(distance_from_initial < 0.01 * SOLAR_AU_METERS);
}

static void test_earth_acceleration_points_toward_sun_at_perihelion(void)
{
    SolarSystem system = solar_system_create_sun_mercury_venus_earth();

    solar_system_step(&system, 0.0);

    assert(system.bodies[3].acceleration_mps2.z > 0.0);
    assert_close(system.bodies[3].acceleration_mps2.y, 0.0, 1e-18);
    assert(fabs(system.bodies[3].acceleration_mps2.z) > fabs(system.bodies[3].acceleration_mps2.x));
}

static void test_earth_moves_after_one_day_while_sun_stays_fixed(void)
{
    SolarSystem system = solar_system_create_sun_mercury_venus_earth();
    Vec3d initial_earth_position = system.bodies[3].position_m;

    solar_system_step(&system, SOLAR_DAY_SECONDS);

    assert_close(system.bodies[0].position_m.x, 0.0, 1e-12);
    assert_close(system.bodies[0].position_m.y, 0.0, 1e-12);
    assert_close(system.bodies[0].position_m.z, 0.0, 1e-12);
    assert(system.bodies[3].position_m.x < initial_earth_position.x);
    assert(system.bodies[3].position_m.z > initial_earth_position.z);
}

static void test_earth_roughly_returns_after_one_orbit(void)
{
    SolarSystem system = solar_system_create_sun_mercury_venus_earth();
    Vec3d initial = system.bodies[3].position_m;
    const double dt_seconds = SOLAR_DAY_SECONDS;
    const int steps = (int)((365.2514 * SOLAR_DAY_SECONDS) / dt_seconds);

    for (int i = 0; i < steps; ++i) {
        solar_system_step(&system, dt_seconds);
    }

    double distance_from_initial = vec3d_length(vec3d_sub(system.bodies[3].position_m, initial));
    assert(distance_from_initial < 0.015 * SOLAR_AU_METERS);
}

static void test_moon_moves_prograde_relative_to_earth_after_one_day(void)
{
    SolarSystem system = solar_system_create_sun_mercury_venus_earth_moon();
    Vec3d initial_relative = vec3d_sub(system.bodies[4].position_m, system.bodies[3].position_m);

    solar_system_step(&system, SOLAR_DAY_SECONDS);

    Vec3d relative = vec3d_sub(system.bodies[4].position_m, system.bodies[3].position_m);
    assert(relative.x < initial_relative.x);
    assert(relative.z < initial_relative.z);
    assert_close(system.bodies[0].position_m.x, 0.0, 1e-12);
    assert_close(system.bodies[0].position_m.y, 0.0, 1e-12);
    assert_close(system.bodies[0].position_m.z, 0.0, 1e-12);
}

static void test_mars_acceleration_points_toward_sun_at_perihelion(void)
{
    SolarSystem system = solar_system_create_sun_mercury_venus_earth_moon_mars();

    solar_system_step(&system, 0.0);

    assert(system.bodies[5].acceleration_mps2.z < 0.0);
    assert_close(system.bodies[5].acceleration_mps2.y, 0.0, 1e-18);
    assert(fabs(system.bodies[5].acceleration_mps2.z) > fabs(system.bodies[5].acceleration_mps2.x));
}

static void test_mars_moves_after_one_day_while_sun_stays_fixed(void)
{
    SolarSystem system = solar_system_create_sun_mercury_venus_earth_moon_mars();
    Vec3d initial_mars_position = system.bodies[5].position_m;

    solar_system_step(&system, SOLAR_DAY_SECONDS);

    assert_close(system.bodies[0].position_m.x, 0.0, 1e-12);
    assert_close(system.bodies[0].position_m.y, 0.0, 1e-12);
    assert_close(system.bodies[0].position_m.z, 0.0, 1e-12);
    assert(system.bodies[5].position_m.x > initial_mars_position.x);
    assert(system.bodies[5].position_m.z < initial_mars_position.z);
}

static void test_mars_roughly_returns_after_one_orbit(void)
{
    SolarSystem system = solar_system_create_sun_mercury_venus_earth_moon_mars();
    Vec3d initial = system.bodies[5].position_m;
    const double dt_seconds = SOLAR_DAY_SECONDS;
    const double mars_period_seconds = 2.0 * acos(-1.0) * sqrt(
        (SOLAR_MARS_SEMI_MAJOR_AXIS_M * SOLAR_MARS_SEMI_MAJOR_AXIS_M * SOLAR_MARS_SEMI_MAJOR_AXIS_M) /
        (SOLAR_G * SOLAR_SUN_MASS_KG)
    );
    const int steps = (int)(mars_period_seconds / dt_seconds);

    for (int i = 0; i < steps; ++i) {
        solar_system_step(&system, dt_seconds);
    }

    double distance_from_initial = vec3d_length(vec3d_sub(system.bodies[5].position_m, initial));
    assert(distance_from_initial < 0.02 * SOLAR_AU_METERS);
}

static void test_moon_remains_near_earth_after_one_lunar_orbit(void)
{
    SolarSystem system = solar_system_create_sun_mercury_venus_earth_moon();
    const double dt_seconds = 3.0 * 60.0 * 60.0;
    const double earth_moon_mu = SOLAR_G * (SOLAR_EARTH_MASS_KG + SOLAR_MOON_MASS_KG);
    const double lunar_period_seconds = 2.0 * TEST_PI * sqrt(
        (SOLAR_MOON_SEMI_MAJOR_AXIS_M * SOLAR_MOON_SEMI_MAJOR_AXIS_M * SOLAR_MOON_SEMI_MAJOR_AXIS_M) /
        earth_moon_mu
    );
    const int steps = (int)(lunar_period_seconds / dt_seconds);

    for (int i = 0; i < steps; ++i) {
        solar_system_step(&system, dt_seconds);
    }

    Vec3d earth_to_moon = vec3d_sub(system.bodies[4].position_m, system.bodies[3].position_m);
    double distance = vec3d_length(earth_to_moon);

    assert(distance > 0.92 * SOLAR_MOON_PERIGEE_M);
    assert(distance < 1.08 * (SOLAR_MOON_SEMI_MAJOR_AXIS_M * (1.0 + SOLAR_MOON_ECCENTRICITY)));
    /* Moon returns near +X (its perigee axis) after one sidereal period. */
    assert(earth_to_moon.x > 0.85 * distance);
}


static void test_phobos_moves_prograde_relative_to_mars_after_small_step(void)
{
    SolarSystem system = solar_system_create_sun_mercury_venus_earth_moon_mars_phobos_deimos();
    Vec3d initial_relative = vec3d_sub(system.bodies[6].position_m, system.bodies[5].position_m);

    solar_system_step(&system, 5.0 * 60.0);

    Vec3d relative = vec3d_sub(system.bodies[6].position_m, system.bodies[5].position_m);
    assert(relative.x < initial_relative.x);
    assert(relative.z < initial_relative.z);
}

static void test_deimos_moves_prograde_relative_to_mars_after_small_step(void)
{
    SolarSystem system = solar_system_create_sun_mercury_venus_earth_moon_mars_phobos_deimos();
    Vec3d initial_relative = vec3d_sub(system.bodies[7].position_m, system.bodies[5].position_m);

    solar_system_step(&system, 5.0 * 60.0);

    Vec3d relative = vec3d_sub(system.bodies[7].position_m, system.bodies[5].position_m);
    assert(relative.x > initial_relative.x);
    assert(relative.z > initial_relative.z);
}

static void test_phobos_remains_near_mars_after_one_orbit(void)
{
    SolarSystem system = solar_system_create_sun_mercury_venus_earth_moon_mars_phobos_deimos();
    const double dt_seconds = 2.0 * 60.0;
    const double mu = SOLAR_G * (SOLAR_MARS_MASS_KG + SOLAR_PHOBOS_MASS_KG);
    const double period_seconds = 2.0 * acos(-1.0) * sqrt(
        (SOLAR_PHOBOS_SEMI_MAJOR_AXIS_M * SOLAR_PHOBOS_SEMI_MAJOR_AXIS_M * SOLAR_PHOBOS_SEMI_MAJOR_AXIS_M) / mu
    );
    const int steps = (int)(period_seconds / dt_seconds);

    for (int i = 0; i < steps; ++i) {
        solar_system_step(&system, dt_seconds);
    }

    Vec3d mars_to_phobos = vec3d_sub(system.bodies[6].position_m, system.bodies[5].position_m);
    double distance = vec3d_length(mars_to_phobos);
    assert(distance > 0.98 * SOLAR_PHOBOS_PERIAREION_M);
    assert(distance < 1.02 * SOLAR_PHOBOS_APOAREION_M);
    assert(mars_to_phobos.x > 0.98 * distance);
}

static void test_deimos_remains_near_mars_after_one_orbit(void)
{
    SolarSystem system = solar_system_create_sun_mercury_venus_earth_moon_mars_phobos_deimos();
    const double dt_seconds = 5.0 * 60.0;
    const double mu = SOLAR_G * (SOLAR_MARS_MASS_KG + SOLAR_DEIMOS_MASS_KG);
    const double period_seconds = 2.0 * TEST_PI * sqrt(
        (SOLAR_DEIMOS_SEMI_MAJOR_AXIS_M * SOLAR_DEIMOS_SEMI_MAJOR_AXIS_M * SOLAR_DEIMOS_SEMI_MAJOR_AXIS_M) / mu
    );
    const int steps = (int)(period_seconds / dt_seconds);

    for (int i = 0; i < steps; ++i) {
        solar_system_step(&system, dt_seconds);
    }

    Vec3d mars_to_deimos = vec3d_sub(system.bodies[7].position_m, system.bodies[5].position_m);
    double distance = vec3d_length(mars_to_deimos);
    assert(distance > 0.98 * SOLAR_DEIMOS_PERIAREION_M);
    assert(distance < 1.02 * SOLAR_DEIMOS_APOAREION_M);
    assert(mars_to_deimos.x < -0.98 * distance);
}

static void test_vesta_acceleration_points_toward_sun_at_perihelion(void)
{
    SolarSystem system = solar_system_create_sun_vesta();

    solar_system_step(&system, 0.0);

    assert(system.bodies[1].acceleration_mps2.x < 0.0);
    assert_close(system.bodies[1].acceleration_mps2.y, 0.0, 1e-18);
    assert_close(system.bodies[1].acceleration_mps2.z, 0.0, 1e-18);
}

static void test_vesta_moves_after_one_day_while_sun_stays_fixed(void)
{
    SolarSystem system = solar_system_create_sun_vesta();
    Vec3d initial_vesta_position = system.bodies[1].position_m;

    solar_system_step(&system, SOLAR_DAY_SECONDS);

    assert_close(system.bodies[0].position_m.x, 0.0, 1e-12);
    assert_close(system.bodies[0].position_m.y, 0.0, 1e-12);
    assert_close(system.bodies[0].position_m.z, 0.0, 1e-12);
    assert(system.bodies[1].position_m.x < initial_vesta_position.x);
    assert(system.bodies[1].position_m.z < initial_vesta_position.z);
}

static void test_vesta_roughly_returns_after_one_orbit(void)
{
    SolarSystem system = solar_system_create_sun_vesta();
    Vec3d initial = system.bodies[1].position_m;
    const double dt_seconds = SOLAR_DAY_SECONDS;
    const double vesta_period_seconds = 2.0 * acos(-1.0) * sqrt(
        (SOLAR_VESTA_SEMI_MAJOR_AXIS_M * SOLAR_VESTA_SEMI_MAJOR_AXIS_M * SOLAR_VESTA_SEMI_MAJOR_AXIS_M) /
        (SOLAR_G * SOLAR_SUN_MASS_KG)
    );
    const int steps = (int)(vesta_period_seconds / dt_seconds);

    for (int i = 0; i < steps; ++i) {
        solar_system_step(&system, dt_seconds);
    }

    double distance_from_initial = vec3d_length(vec3d_sub(system.bodies[1].position_m, initial));
    assert(distance_from_initial < 0.015 * SOLAR_AU_METERS);
}

static void test_jupiter_accelerates_toward_sun_and_moves_tangentially(void)
{
    SolarSystem system = solar_system_create_sun_jupiter();
    Vec3d initial = system.bodies[1].position_m;

    solar_system_step(&system, SOLAR_DAY_SECONDS);

    assert(system.bodies[1].acceleration_mps2.x > 0.0);
    assert_close(system.bodies[1].acceleration_mps2.y, 0.0, 1e-18);
    assert(system.bodies[1].position_m.x > initial.x);
    assert(system.bodies[1].position_m.z > initial.z);
}

static void test_saturn_accelerates_toward_sun_and_moves_tangentially(void)
{
    SolarSystem system = solar_system_create_sun_saturn();
    Vec3d initial = system.bodies[1].position_m;

    solar_system_step(&system, SOLAR_DAY_SECONDS);

    assert(system.bodies[1].acceleration_mps2.z > 0.0);
    assert_close(system.bodies[1].acceleration_mps2.y, 0.0, 1e-18);
    assert(system.bodies[1].position_m.x < initial.x);
    assert(system.bodies[1].position_m.z > initial.z);
}

static void test_dwarf_planet_constants_and_perihelion_factories(void)
{
    assert_gm(SOLAR_CERES_MASS_KG, 62.6284);
    assert_close(SOLAR_CERES_RADIUS_M, 469730.0, 1e-6);
    assert_close(SOLAR_CERES_SEMI_MAJOR_AXIS_M, 2.7675 * SOLAR_AU_METERS, 1e-3);
    assert_close(SOLAR_CERES_ECCENTRICITY, 0.0758, 1e-12);

    assert_close(SOLAR_ERIS_MASS_KG, 1.66e22, 1.66e22 * 1e-12);
    assert_close(SOLAR_ERIS_RADIUS_M, 1200000.0, 1e-6);
    assert_close(SOLAR_ERIS_SEMI_MAJOR_AXIS_M, 67.864 * SOLAR_AU_METERS, 1e-3);
    assert_close(SOLAR_ERIS_ECCENTRICITY, 0.43607, 1e-12);

    assert_close(SOLAR_HAUMEA_MASS_KG, 4.006e21, 4.006e21 * 1e-12);
    assert_close(SOLAR_HAUMEA_RADIUS_M, 715000.0, 1e-6);
    assert_close(SOLAR_HAUMEA_SEMI_MAJOR_AXIS_M, 43.116 * SOLAR_AU_METERS, 1e-3);
    assert_close(SOLAR_HAUMEA_ECCENTRICITY, 0.19642, 1e-12);

    assert_close(SOLAR_MAKEMAKE_MASS_KG, 3.1e21, 3.1e21 * 1e-12);
    assert_close(SOLAR_MAKEMAKE_RADIUS_M, 714000.0, 1e-6);
    assert_close(SOLAR_MAKEMAKE_SEMI_MAJOR_AXIS_M, 45.430 * SOLAR_AU_METERS, 1e-3);
    assert_close(SOLAR_MAKEMAKE_ECCENTRICITY, 0.16126, 1e-12);

    const struct {
        Body body;
        const char *name;
        BodyId id;
        double mass_kg, radius_m, a_m, e;
        PhysicalQuality mass_q, radius_q;
    } cases[] = {
        {solar_system_create_ceres_at_perihelion(), "Ceres", BODY_ID_CERES,
            SOLAR_CERES_MASS_KG, SOLAR_CERES_RADIUS_M, SOLAR_CERES_SEMI_MAJOR_AXIS_M, SOLAR_CERES_ECCENTRICITY,
            PHYSICAL_MEASURED, PHYSICAL_MEASURED},
        {solar_system_create_eris_at_perihelion(), "Eris", BODY_ID_ERIS,
            SOLAR_ERIS_MASS_KG, SOLAR_ERIS_RADIUS_M, SOLAR_ERIS_SEMI_MAJOR_AXIS_M, SOLAR_ERIS_ECCENTRICITY,
            PHYSICAL_MEASURED, PHYSICAL_MEASURED},
        {solar_system_create_haumea_at_perihelion(), "Haumea", BODY_ID_HAUMEA,
            SOLAR_HAUMEA_MASS_KG, SOLAR_HAUMEA_RADIUS_M, SOLAR_HAUMEA_SEMI_MAJOR_AXIS_M, SOLAR_HAUMEA_ECCENTRICITY,
            PHYSICAL_MEASURED, PHYSICAL_ESTIMATED},
        {solar_system_create_makemake_at_perihelion(), "Makemake", BODY_ID_MAKEMAKE,
            SOLAR_MAKEMAKE_MASS_KG, SOLAR_MAKEMAKE_RADIUS_M, SOLAR_MAKEMAKE_SEMI_MAJOR_AXIS_M, SOLAR_MAKEMAKE_ECCENTRICITY,
            PHYSICAL_ESTIMATED, PHYSICAL_MEASURED},
    };
    for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); ++i) {
        Body b = cases[i].body;
        assert(strcmp(b.name, cases[i].name) == 0);
        assert(b.id == cases[i].id && b.kind == BODY_KIND_DWARF_PLANET && b.parent_id == BODY_ID_SUN);
        assert(b.group != NULL && strcmp(b.group, "Dwarf planets") == 0);
        assert(!b.fixed && b.j2 == 0.0);
        assert_close(b.mass_kg, cases[i].mass_kg, cases[i].mass_kg * 1e-14);
        assert_close(b.radius_m, cases[i].radius_m, 1e-6);
        assert(b.mass_quality == cases[i].mass_q && b.radius_quality == cases[i].radius_q);
        /* Independent physical plausibility: rocky/icy dwarf-planet bulk density 1000..4000 kg/m^3. */
        double volume = (4.0 / 3.0) * TEST_PI * b.radius_m * b.radius_m * b.radius_m;
        double density = b.mass_kg / volume;
        assert(density > 1000.0 && density < 4000.0);
        double q = cases[i].a_m * (1.0 - cases[i].e);
        double mu = SOLAR_G * SOLAR_SUN_MASS_KG;
        double v_expected = sqrt(mu * (2.0 / q - 1.0 / cases[i].a_m));
        assert_periapsis_invariants(b.position_m, b.velocity_mps, mu, cases[i].a_m, cases[i].e, q, v_expected);
        assert(fabs(b.position_m.y) < 1e-6);
    }
}

static void test_main_scene_dwarf_planets_at_epoch_and_energy_conservation(void)
{
    SolarSystem system = solar_system_create_current();
    assert(system.body_count == 36);
    const struct {
        size_t index;
        BodyId id;
        const char *name;
        PhysicalQuality mass_q, radius_q;
        double min_au, max_au;
    } dwarfs[] = {
        {32, BODY_ID_CERES, "Ceres", PHYSICAL_MEASURED, PHYSICAL_MEASURED, 2.70, 2.82},
        {33, BODY_ID_ERIS, "Eris", PHYSICAL_MEASURED, PHYSICAL_MEASURED, 94.0, 97.0},
        {34, BODY_ID_HAUMEA, "Haumea", PHYSICAL_MEASURED, PHYSICAL_ESTIMATED, 48.5, 51.0},
        {35, BODY_ID_MAKEMAKE, "Makemake", PHYSICAL_ESTIMATED, PHYSICAL_MEASURED, 51.5, 54.0},
    };
    Vec3d ceres_initial = system.bodies[32].position_m;
    for (size_t i = 0; i < sizeof(dwarfs) / sizeof(dwarfs[0]); ++i) {
        const Body *b = &system.bodies[dwarfs[i].index];
        assert(b->id == dwarfs[i].id && strcmp(b->name, dwarfs[i].name) == 0);
        assert(b->kind == BODY_KIND_DWARF_PLANET && b->parent_id == BODY_ID_SUN);
        assert(b->group != NULL && strcmp(b->group, "Dwarf planets") == 0);
        assert(b->mass_quality == dwarfs[i].mass_q && b->radius_quality == dwarfs[i].radius_q);
        assert(isfinite(b->position_m.x) && isfinite(b->position_m.y) && isfinite(b->position_m.z));
        assert(isfinite(b->velocity_mps.x) && isfinite(b->velocity_mps.y) && isfinite(b->velocity_mps.z));
        Vec3d r, v;
        assert(scene_epoch_state((int)dwarfs[i].id, &r, &v));
        assert(vec3d_length(vec3d_sub(b->position_m, r)) == 0.0);
        assert(vec3d_length(vec3d_sub(b->velocity_mps, v)) == 0.0);
        double dist_au = vec3d_length(b->position_m) / SOLAR_AU_METERS;
        assert(dist_au > dwarfs[i].min_au && dist_au < dwarfs[i].max_au);
    }
    PhysicsDiagnostics initial = physics_diagnostics(&system);
    double energy_scale = initial.kinetic_energy_j + fabs(initial.potential_energy_j);
    const int steps = 100 * 5760;
    for (int step = 0; step < steps; ++step) solar_system_step(&system, 15.0);
    PhysicsDiagnostics after = physics_diagnostics(&system);
    double rel_energy_err = fabs(after.total_energy_j - initial.total_energy_j) / energy_scale;
    assert(isfinite(rel_energy_err) && rel_energy_err < 1e-8);
    assert(vec3d_length(vec3d_sub(system.bodies[32].position_m, ceres_initial)) > 0.5 * SOLAR_AU_METERS);
    for (size_t i = 32; i < 36; ++i) {
        const Body *b = &system.bodies[i];
        assert(isfinite(b->position_m.x) && isfinite(b->position_m.y) && isfinite(b->position_m.z));
    }
}

int main(void)
{
    test_masses_derive_from_cited_gm_values();
    test_sun_body_creation_preserves_fields();
    test_scene_capacity_is_named_and_appends_are_bounded();
    test_moon_families_place_their_barycenter_on_the_intended_orbit();
    test_current_scene_bodies_have_stable_catalog_ids_and_parents();
    test_sun_only_system_has_one_real_sun();
    test_sun_only_step_advances_time_and_keeps_sun_fixed();
    test_mercury_constants_are_real_si_values();
    test_mercury_perihelion_distance_is_derived_from_orbital_elements();
    test_mercury_perihelion_speed_matches_vis_viva();
    test_venus_constants_are_real_si_values();
    test_venus_perihelion_distance_is_derived_from_orbital_elements();
    test_venus_perihelion_speed_matches_vis_viva();
    test_earth_constants_are_real_si_values();
    test_earth_perihelion_distance_is_derived_from_orbital_elements();
    test_earth_perihelion_speed_matches_vis_viva();
    test_moon_constants_are_real_si_values();
    test_moon_perigee_distance_is_derived_from_orbital_elements();
    test_moon_perigee_speed_matches_earth_moon_vis_viva();
    test_mars_constants_are_real_si_values();
    test_mars_perihelion_distance_is_derived_from_orbital_elements();
    test_mars_aphelion_distance_is_derived_from_orbital_elements();
    test_mars_perihelion_speed_matches_vis_viva();
    test_phobos_constants_are_real_si_values();
    test_deimos_constants_are_real_si_values();
    test_phobos_periareion_distance_is_derived_from_orbital_elements();
    test_deimos_periareion_distance_is_derived_from_orbital_elements();
    test_phobos_apoareion_distance_is_derived_from_orbital_elements();
    test_deimos_apoareion_distance_is_derived_from_orbital_elements();
    test_phobos_periareion_speed_matches_mars_phobos_vis_viva();
    test_deimos_periareion_speed_matches_mars_deimos_vis_viva();
    test_vesta_constants_are_real_si_values();
    test_vesta_perihelion_distance_is_derived_from_orbital_elements();
    test_vesta_perihelion_speed_matches_vis_viva();
    test_jupiter_constants_and_derived_perihelion_state();
    test_saturn_constants_and_derived_perihelion_state();
    test_main_scene_holds_the_large_bodies_in_a_stable_order();
    test_dwarf_planet_constants_and_perihelion_factories();
    test_main_scene_dwarf_planets_at_epoch_and_energy_conservation();
    test_family_scenes_hold_a_planet_and_its_complete_catalog();
    test_small_body_primaries_start_at_planar_perihelion();
    test_oblateness_is_set_on_scene_planets_only();
    test_kernel_matches_the_scalar_formulas_bit_for_bit();
    test_scene_dates_count_from_the_epoch();
    test_mercury_body_starts_at_perihelion_with_tangential_velocity();
    test_venus_body_starts_at_perihelion_with_tangential_velocity();
    test_earth_body_starts_at_perihelion_with_tangential_velocity();
    test_moon_body_starts_at_earth_relative_perigee_with_tangential_velocity();
    test_mars_body_starts_at_perihelion_with_tangential_velocity();
    test_phobos_body_starts_at_mars_relative_periareion_with_tangential_velocity();
    test_phobos_orbit_starts_in_ecliptic_render_plane();
    test_deimos_body_starts_at_mars_relative_periareion_with_tangential_velocity();
    test_deimos_orbit_starts_in_ecliptic_render_plane();
    test_vesta_body_starts_at_perihelion_with_tangential_velocity();
    test_jupiter_body_starts_at_perihelion_with_tangential_velocity();
    test_saturn_body_starts_at_perihelion_with_tangential_velocity();
    test_sun_mercury_system_has_two_expected_bodies();
    test_sun_mercury_venus_system_has_three_expected_bodies();
    test_sun_mercury_venus_earth_system_has_four_expected_bodies();
    test_sun_mercury_venus_earth_moon_system_has_five_expected_bodies();
    test_sun_mercury_venus_earth_moon_mars_system_has_six_expected_bodies();
    test_sun_mercury_venus_earth_moon_mars_phobos_deimos_system_has_eight_expected_bodies();
    test_current_scene_has_ten_expected_bodies();
    test_mercury_acceleration_points_toward_sun_at_perihelion();
    test_mercury_moves_after_one_day_while_sun_stays_fixed();
    test_mercury_roughly_returns_after_one_orbit();
    test_venus_acceleration_points_toward_sun_at_perihelion();
    test_venus_moves_after_one_day_while_sun_stays_fixed();
    test_venus_roughly_returns_after_one_orbit();
    test_earth_acceleration_points_toward_sun_at_perihelion();
    test_earth_moves_after_one_day_while_sun_stays_fixed();
    test_earth_roughly_returns_after_one_orbit();
    test_moon_moves_prograde_relative_to_earth_after_one_day();
    test_mars_acceleration_points_toward_sun_at_perihelion();
    test_mars_moves_after_one_day_while_sun_stays_fixed();
    test_mars_roughly_returns_after_one_orbit();
    test_moon_remains_near_earth_after_one_lunar_orbit();
    test_phobos_moves_prograde_relative_to_mars_after_small_step();
    test_deimos_moves_prograde_relative_to_mars_after_small_step();
    test_phobos_remains_near_mars_after_one_orbit();
    test_deimos_remains_near_mars_after_one_orbit();
    test_vesta_acceleration_points_toward_sun_at_perihelion();
    test_vesta_moves_after_one_day_while_sun_stays_fixed();
    test_vesta_roughly_returns_after_one_orbit();
    test_jupiter_accelerates_toward_sun_and_moves_tangentially();
    test_saturn_accelerates_toward_sun_and_moves_tangentially();
    puts("test_solar_system passed");
    return 0;
}
