#include "solar_system.h"

#include "constants.h"
#include "orbit.h"
#include "physics.h"
#include "scene_epoch.h"

_Static_assert(SOLAR_CORE_SCENE_BODY_COUNT == 36, "main scene has 36 bodies");
_Static_assert(SOLAR_CORE_SCENE_BODY_COUNT <= SOLAR_SYSTEM_BODY_CAPACITY, "main scene must fit the body array");
_Static_assert(SOLAR_FAMILY_SCENE_PLANET_COUNT + SOLAR_JOVIAN_MOON_COUNT <= SOLAR_SYSTEM_BODY_CAPACITY &&
    SOLAR_FAMILY_SCENE_PLANET_COUNT + SOLAR_SATURNIAN_MOON_COUNT <= SOLAR_SYSTEM_BODY_CAPACITY &&
    SOLAR_FAMILY_SCENE_PLANET_COUNT + SOLAR_URANIAN_MOON_COUNT <= SOLAR_SYSTEM_BODY_CAPACITY &&
    SOLAR_FAMILY_SCENE_PLANET_COUNT + SOLAR_NEPTUNIAN_MOON_COUNT <= SOLAR_SYSTEM_BODY_CAPACITY &&
    SOLAR_FAMILY_SCENE_PLANET_COUNT + 1 + SOLAR_PLUTONIAN_MOON_COUNT <= SOLAR_SYSTEM_BODY_CAPACITY &&
    SOLAR_FAMILY_SCENE_PLANET_COUNT + 1 + SOLAR_DIDYMOS_MOON_COUNT <= SOLAR_SYSTEM_BODY_CAPACITY &&
    SOLAR_FAMILY_SCENE_PLANET_COUNT + 1 + SOLAR_PATROCLUS_MOON_COUNT <= SOLAR_SYSTEM_BODY_CAPACITY,
    "every family scene must fit the body array");

/* Body is ~168 bytes on 64-bit platforms (160 bytes on wasm32), so it is passed
 * by const pointer and copied once into the array instead of being copied again
 * into the parameter. */
bool solar_system_append(SolarSystem *system, const Body *body)
{
    if (system->body_count >= SOLAR_SYSTEM_BODY_CAPACITY) return false;
    system->bodies[system->body_count++] = *body;
    return true;
}

/* Legacy demonstration states are written as in-plane J2000 ecliptic
 * coordinates (X, Y; Z = north is zero) and mapped once into simulation axes.
 * Every legacy velocity is counterclockwise seen from ecliptic north, i.e.
 * prograde: r x v points to +Z ecliptic, which is simulation +Y. */
static Vec3d ecliptic_plane(double x_m, double y_m)
{
    return orbit_ecliptic_to_simulation((Vec3d){x_m, y_m, 0.0});
}

/* Moons are created around their parent's intended heliocentric state. Left
 * there, the parent would carry that state while its moons add momentum, so
 * the family's center of mass would drift off the intended orbit (about
 * 12 m/s for Earth-Moon). Instead the intended state belongs to the family
 * barycenter: shift the parent and its direct moons together by minus the
 * mass-weighted mean offset. Parent-relative states are unchanged, and
 * massless test particles carry zero weight. Call once, right after the
 * family's moons are appended, while the parent still has its intended state. */
static void place_family_barycenter(SolarSystem *system, size_t parent_index)
{
    const Body *parent = &system->bodies[parent_index];
    const BodyId parent_id = parent->id;
    const Vec3d intended_position = parent->position_m, intended_velocity = parent->velocity_mps;
    double family_mass = 0.0;
    Vec3d weighted_offset = vec3d_zero(), weighted_velocity = vec3d_zero();
    for (size_t i = 0; i < system->body_count; ++i) {
        const Body *body = &system->bodies[i];
        if (i != parent_index && body->parent_id != parent_id) continue;
        /* Offsets from the intended state keep the sum small and precise. */
        family_mass += body->mass_kg;
        weighted_offset = vec3d_add(weighted_offset, vec3d_scale(vec3d_sub(body->position_m, intended_position), body->mass_kg));
        weighted_velocity = vec3d_add(weighted_velocity, vec3d_scale(vec3d_sub(body->velocity_mps, intended_velocity), body->mass_kg));
    }
    if (family_mass <= 0.0) return;
    Vec3d shift = vec3d_scale(weighted_offset, 1.0 / family_mass);
    Vec3d drift = vec3d_scale(weighted_velocity, 1.0 / family_mass);
    for (size_t i = 0; i < system->body_count; ++i) {
        Body *body = &system->bodies[i];
        if (i != parent_index && body->parent_id != parent_id) continue;
        body->position_m = vec3d_sub(body->position_m, shift);
        body->velocity_mps = vec3d_sub(body->velocity_mps, drift);
    }
}

static Body create_sun(void)
{
    return body_create_identified(
        "Sun",
        BODY_KIND_STAR,
        BODY_ID_SUN,
        BODY_ID_NONE,
        SOLAR_SUN_MASS_KG,
        SOLAR_SUN_RADIUS_M,
        vec3d_zero(),
        vec3d_zero(),
        true
    );
}

Body solar_system_create_mercury_at_perihelion(void)
{
    return body_create_identified(
        "Mercury",
        BODY_KIND_PLANET,
        BODY_ID_MERCURY,
        BODY_ID_SUN,
        SOLAR_MERCURY_MASS_KG,
        SOLAR_MERCURY_RADIUS_M,
        ecliptic_plane(SOLAR_MERCURY_PERIHELION_M, 0.0),
        ecliptic_plane(0.0, SOLAR_MERCURY_PERIHELION_SPEED_MPS),
        false
    );
}

Body solar_system_create_venus_at_perihelion(void)
{
    return body_create_identified(
        "Venus",
        BODY_KIND_PLANET,
        BODY_ID_VENUS,
        BODY_ID_SUN,
        SOLAR_VENUS_MASS_KG,
        SOLAR_VENUS_RADIUS_M,
        ecliptic_plane(-SOLAR_VENUS_PERIHELION_M, 0.0),
        ecliptic_plane(0.0, -SOLAR_VENUS_PERIHELION_SPEED_MPS),
        false
    );
}

Body solar_system_create_earth_at_perihelion(void)
{
    return body_create_identified(
        "Earth",
        BODY_KIND_PLANET,
        BODY_ID_EARTH,
        BODY_ID_SUN,
        SOLAR_EARTH_MASS_KG,
        SOLAR_EARTH_RADIUS_M,
        ecliptic_plane(0.0, SOLAR_EARTH_PERIHELION_M),
        ecliptic_plane(-SOLAR_EARTH_PERIHELION_SPEED_MPS, 0.0),
        false
    );
}

Body solar_system_create_moon_at_perigee_near_earth(const Body *earth)
{
    /* Satellites are initialized in the same absolute frame as the rest of the
     * N-body system, but their offset and velocity come from parent-relative
     * orbital elements so tests can verify the intended moon/planet relation. */
    Vec3d moon_offset_m = ecliptic_plane(SOLAR_MOON_PERIGEE_M, 0.0);
    Vec3d moon_relative_velocity_mps = ecliptic_plane(0.0, SOLAR_MOON_PERIGEE_SPEED_MPS);

    return body_create_identified(
        "Moon",
        BODY_KIND_MOON,
        BODY_ID_MOON,
        BODY_ID_EARTH,
        SOLAR_MOON_MASS_KG,
        SOLAR_MOON_RADIUS_M,
        vec3d_add(earth->position_m, moon_offset_m),
        vec3d_add(earth->velocity_mps, moon_relative_velocity_mps),
        false
    );
}

Body solar_system_create_mars_at_perihelion(void)
{
    return body_create_identified(
        "Mars",
        BODY_KIND_PLANET,
        BODY_ID_MARS,
        BODY_ID_SUN,
        SOLAR_MARS_MASS_KG,
        SOLAR_MARS_RADIUS_M,
        ecliptic_plane(0.0, -SOLAR_MARS_PERIHELION_M),
        ecliptic_plane(SOLAR_MARS_PERIHELION_SPEED_MPS, 0.0),
        false
    );
}

Body solar_system_create_phobos_at_periareion_near_mars(const Body *mars)
{
    /* Keep Mars-relative satellite motion in the same ecliptic plane (the
     * simulation X/Z plane) as the planet orbits. Visual inclinations can be
     * modeled later, but the no-inclination scene draws no vertical trails. */
    Vec3d offset_m = ecliptic_plane(SOLAR_PHOBOS_PERIAREION_M, 0.0);
    Vec3d relative_velocity_mps = ecliptic_plane(0.0, SOLAR_PHOBOS_PERIAREION_SPEED_MPS);

    return body_create_identified(
        "Phobos",
        BODY_KIND_MOON,
        BODY_ID_PHOBOS,
        BODY_ID_MARS,
        SOLAR_PHOBOS_MASS_KG,
        SOLAR_PHOBOS_RADIUS_M,
        vec3d_add(mars->position_m, offset_m),
        vec3d_add(mars->velocity_mps, relative_velocity_mps),
        false
    );
}

Body solar_system_create_deimos_at_periareion_near_mars(const Body *mars)
{
    Vec3d offset_m = ecliptic_plane(-SOLAR_DEIMOS_PERIAREION_M, 0.0);
    Vec3d relative_velocity_mps = ecliptic_plane(0.0, -SOLAR_DEIMOS_PERIAREION_SPEED_MPS);

    return body_create_identified(
        "Deimos",
        BODY_KIND_MOON,
        BODY_ID_DEIMOS,
        BODY_ID_MARS,
        SOLAR_DEIMOS_MASS_KG,
        SOLAR_DEIMOS_RADIUS_M,
        vec3d_add(mars->position_m, offset_m),
        vec3d_add(mars->velocity_mps, relative_velocity_mps),
        false
    );
}

Body solar_system_create_vesta_at_perihelion(void)
{
    /* Vesta's measured inclination is intentionally omitted until a dedicated
     * orbital-geometry milestone. It stays in the ecliptic (simulation X/Z) plane. */
    return body_create_identified(
        "Vesta",
        BODY_KIND_ASTEROID,
        BODY_ID_VESTA,
        BODY_ID_SUN,
        SOLAR_VESTA_MASS_KG,
        SOLAR_VESTA_RADIUS_M,
        ecliptic_plane(SOLAR_VESTA_PERIHELION_M, 0.0),
        ecliptic_plane(0.0, SOLAR_VESTA_PERIHELION_SPEED_MPS),
        false
    );
}

Body solar_system_create_jupiter_at_perihelion(void)
{
    return body_create_identified(
        "Jupiter",
        BODY_KIND_PLANET,
        BODY_ID_JUPITER,
        BODY_ID_SUN,
        SOLAR_JUPITER_MASS_KG,
        SOLAR_JUPITER_RADIUS_M,
        ecliptic_plane(-SOLAR_JUPITER_PERIHELION_M, 0.0),
        ecliptic_plane(0.0, -SOLAR_JUPITER_PERIHELION_SPEED_MPS),
        false
    );
}

Body solar_system_create_saturn_at_perihelion(void)
{
    return body_create_identified(
        "Saturn",
        BODY_KIND_PLANET,
        BODY_ID_SATURN,
        BODY_ID_SUN,
        SOLAR_SATURN_MASS_KG,
        SOLAR_SATURN_RADIUS_M,
        ecliptic_plane(0.0, SOLAR_SATURN_PERIHELION_M),
        ecliptic_plane(-SOLAR_SATURN_PERIHELION_SPEED_MPS, 0.0),
        false
    );
}

SolarSystem solar_system_create_sun_only(void)
{
    SolarSystem system = {
        .bodies = {
            create_sun(),
        },
        .body_count = 1,
        .elapsed_seconds = 0.0,
    };

    return system;
}

SolarSystem solar_system_create_sun_mercury(void)
{
    SolarSystem system = {
        .bodies = {
            create_sun(),
            solar_system_create_mercury_at_perihelion(),
        },
        .body_count = 2,
        .elapsed_seconds = 0.0,
    };

    return system;
}

SolarSystem solar_system_create_sun_vesta(void)
{
    SolarSystem system = {
        .bodies = {
            create_sun(),
            solar_system_create_vesta_at_perihelion(),
        },
        .body_count = 2,
        .elapsed_seconds = 0.0,
    };

    return system;
}

SolarSystem solar_system_create_sun_jupiter(void)
{
    SolarSystem system = {
        .bodies = {
            create_sun(),
            solar_system_create_jupiter_at_perihelion(),
        },
        .body_count = 2,
        .elapsed_seconds = 0.0,
    };

    return system;
}

SolarSystem solar_system_create_sun_saturn(void)
{
    SolarSystem system = {
        .bodies = {
            create_sun(),
            solar_system_create_saturn_at_perihelion(),
        },
        .body_count = 2,
        .elapsed_seconds = 0.0,
    };

    return system;
}

SolarSystem solar_system_create_sun_mercury_venus(void)
{
    SolarSystem system = {
        .bodies = {
            create_sun(),
            solar_system_create_mercury_at_perihelion(),
            solar_system_create_venus_at_perihelion(),
        },
        .body_count = 3,
        .elapsed_seconds = 0.0,
    };

    return system;
}

SolarSystem solar_system_create_sun_mercury_venus_earth(void)
{
    SolarSystem system = {
        .bodies = {
            create_sun(),
            solar_system_create_mercury_at_perihelion(),
            solar_system_create_venus_at_perihelion(),
            solar_system_create_earth_at_perihelion(),
        },
        .body_count = 4,
        .elapsed_seconds = 0.0,
    };

    return system;
}

SolarSystem solar_system_create_sun_mercury_venus_earth_moon(void)
{
    Body earth = solar_system_create_earth_at_perihelion();

    SolarSystem system = {
        .bodies = {
            create_sun(),
            solar_system_create_mercury_at_perihelion(),
            solar_system_create_venus_at_perihelion(),
            earth,
            solar_system_create_moon_at_perigee_near_earth(&earth),
        },
        .body_count = 5,
        .elapsed_seconds = 0.0,
    };

    place_family_barycenter(&system, 3);
    return system;
}

SolarSystem solar_system_create_sun_mercury_venus_earth_moon_mars(void)
{
    Body earth = solar_system_create_earth_at_perihelion();

    SolarSystem system = {
        .bodies = {
            create_sun(),
            solar_system_create_mercury_at_perihelion(),
            solar_system_create_venus_at_perihelion(),
            earth,
            solar_system_create_moon_at_perigee_near_earth(&earth),
            solar_system_create_mars_at_perihelion(),
        },
        .body_count = 6,
        .elapsed_seconds = 0.0,
    };

    place_family_barycenter(&system, 3);
    return system;
}

SolarSystem solar_system_create_sun_mercury_venus_earth_moon_mars_phobos_deimos(void)
{
    Body earth = solar_system_create_earth_at_perihelion();
    Body mars = solar_system_create_mars_at_perihelion();

    SolarSystem system = {
        .bodies = {
            create_sun(),
            solar_system_create_mercury_at_perihelion(),
            solar_system_create_venus_at_perihelion(),
            earth,
            solar_system_create_moon_at_perigee_near_earth(&earth),
            mars,
            solar_system_create_phobos_at_periareion_near_mars(&mars),
            solar_system_create_deimos_at_periareion_near_mars(&mars),
        },
        .body_count = 8,
        .elapsed_seconds = 0.0,
    };

    place_family_barycenter(&system, 3);
    place_family_barycenter(&system, 5);
    return system;
}

SolarSystem solar_system_create_sun_mercury_venus_earth_moon_mars_phobos_deimos_vesta(void)
{
    SolarSystem system = solar_system_create_sun_mercury_venus_earth_moon_mars_phobos_deimos();
    /* Nine of the array's slots are used here, so the bounded append cannot fail. */
    Body vesta = solar_system_create_vesta_at_perihelion();
    (void)solar_system_append(&system, &vesta);
    return system;
}

/* Places a body at a pinned state relative to its parent's current state. */
static void set_relative_state(Body *body, const Body *parent, Vec3d r, Vec3d v)
{
    body->position_m = vec3d_add(parent->position_m, r);
    body->velocity_mps = vec3d_add(parent->velocity_mps, v);
}

/* Oblateness for the planets whose moons the scenes carry (SPEC A94). */
static void set_oblateness(Body *body)
{
    const struct { BodyId id; double j2, radius_m, ra_deg, dec_deg; } table[] = {
        {BODY_ID_EARTH, SOLAR_EARTH_J2, SOLAR_EARTH_J2_RADIUS_M, SOLAR_EARTH_POLE_RA_DEG, SOLAR_EARTH_POLE_DEC_DEG},
        {BODY_ID_MARS, SOLAR_MARS_J2, SOLAR_MARS_J2_RADIUS_M, SOLAR_MARS_POLE_RA_DEG, SOLAR_MARS_POLE_DEC_DEG},
        {BODY_ID_JUPITER, SOLAR_JUPITER_J2, SOLAR_JUPITER_J2_RADIUS_M, SOLAR_JUPITER_POLE_RA_DEG, SOLAR_JUPITER_POLE_DEC_DEG},
        {BODY_ID_SATURN, SOLAR_SATURN_J2, SOLAR_SATURN_J2_RADIUS_M, SOLAR_SATURN_POLE_RA_DEG, SOLAR_SATURN_POLE_DEC_DEG},
        {BODY_ID_URANUS, SOLAR_URANUS_J2, SOLAR_URANUS_J2_RADIUS_M, SOLAR_URANUS_IAU_POLE_RA_DEG, SOLAR_URANUS_IAU_POLE_DEC_DEG},
        {BODY_ID_NEPTUNE, SOLAR_NEPTUNE_J2, SOLAR_NEPTUNE_J2_RADIUS_M, SOLAR_NEPTUNE_POLE_RA_DEG, SOLAR_NEPTUNE_POLE_DEC_DEG},
    };
    for (size_t i = 0; i < sizeof(table) / sizeof(table[0]); ++i) {
        if (table[i].id != body->id) continue;
        body->j2 = table[i].j2;
        body->j2_radius_m = table[i].radius_m;
        body->pole = orbit_icrf_direction(table[i].ra_deg, table[i].dec_deg);
        break;
    }
}

/* A planet's identity, mass and radius from its factory, at the epoch state of
 * its system barycenter (Mercury..Neptune = 0..7), with its oblateness.
 * place_family_barycenter later shifts the planet so that its family, not the
 * planet, has that state. */
static Body planet_at_epoch(Body (*factory)(void), size_t planet_index)
{
    Body body = factory();
    scene_epoch_planet_state(planet_index, &body.position_m, &body.velocity_mps);
    set_oblateness(&body);
    return body;
}

/* Vesta, Pluto, Ceres, Eris, Haumea, Makemake, Didymos and Patroclus at their
 * pinned heliocentric (system barycenter) epoch states. */
static Body small_body_at_epoch(Body (*factory)(void), int code)
{
    Body body = factory();
    Vec3d r, v;
    if (scene_epoch_state(code, &r, &v)) {
        body.position_m = r;
        body.velocity_mps = v;
    }
    return body;
}

/* A companion above this fraction of its primary's mass makes the pair a
 * binary (Charon is 12% of Pluto; Titan is 0.02% of Saturn). */
#define SOLAR_BINARY_MASS_RATIO 0.01

/* Appends a primary's moons: its major moons only (main scene) or the whole
 * catalog with the major moons first (family scene). */
static void append_moons(SolarSystem *system, size_t planet_index, bool major_only)
{
    const SatelliteCatalog *catalog = satellite_catalog_for(system->bodies[planet_index].id);
    if (!catalog) return;
    /* Moons outside a binary companion's orbit circle the pair, not the
     * primary: they start around the pair's barycenter with its total mass.
     * The parent ID stays the primary's. Major moons come first, so the
     * companion is already in place when the small moons are created. */
    Body center = system->bodies[planet_index];
    for (int pass = 0; pass < 2; ++pass) {
        for (size_t i = 0; i < catalog->count; ++i) {
            const SatelliteDefinition *d = &catalog->moons[i];
            if (d->major != (pass == 0)) continue;
            /* A dated moon takes its real state relative to the primary's
             * centre (SPEC A92); skip the redundant Kepler solve when a pinned
             * epoch state is available, and use mean elements only for undated moons. */
            const Body *primary = &system->bodies[planet_index];
            Vec3d r, v;
            Body moon;
            if (scene_epoch_state(d->code, &r, &v)) {
                double mass = d->gm_km3_s2 * 1e9 / SOLAR_G;
                moon = body_create_identified(d->name, BODY_KIND_MOON, (BodyId)d->code, primary->id,
                    mass, d->radius_km * 1000.0,
                    vec3d_add(primary->position_m, r), vec3d_add(primary->velocity_mps, v), false);
                moon.mass_quality = d->mass_quality;
                moon.radius_quality = d->radius_quality;
                moon.group = d->group;
            } else {
                moon = satellite_create(d, pass == 0 ? primary : &center);
            }
            (void)solar_system_append(system, &moon);
            if (pass == 0 && moon.mass_kg > SOLAR_BINARY_MASS_RATIO * primary->mass_kg) {
                double total = center.mass_kg + moon.mass_kg;
                center.position_m = vec3d_scale(vec3d_add(vec3d_scale(center.position_m, center.mass_kg),
                    vec3d_scale(moon.position_m, moon.mass_kg)), 1.0 / total);
                center.velocity_mps = vec3d_scale(vec3d_add(vec3d_scale(center.velocity_mps, center.mass_kg),
                    vec3d_scale(moon.velocity_mps, moon.mass_kg)), 1.0 / total);
                center.mass_kg = total;
            }
        }
        if (major_only) break;
    }
}

/* Appends a moon at its pinned state relative to `parent` (Earth's Moon,
 * Phobos, Deimos), keeping the factory's identity and physical data. */
static void append_dated_moon(SolarSystem *system, Body moon, size_t parent_index)
{
    Vec3d r, v;
    if (scene_epoch_state((int)moon.id, &r, &v)) set_relative_state(&moon, &system->bodies[parent_index], r, v);
    (void)solar_system_append(system, &moon);
}

/* The main scene: the large bodies at the real sky of the scene epoch,
 * 2026-06-09 (SPEC A92). Planet states are system barycenters, which
 * place_family_barycenter assigns to each family after its moons are added;
 * moons sit at their pinned planetocentric states. */
SolarSystem solar_system_create_current(void)
{
    SolarSystem system = solar_system_create_sun_only();
    Body (*const inner[])(void) = {solar_system_create_mercury_at_perihelion, solar_system_create_venus_at_perihelion};
    for (size_t i = 0; i < 2; ++i) {
        Body planet = planet_at_epoch(inner[i], i);
        (void)solar_system_append(&system, &planet);
    }
    Body earth = planet_at_epoch(solar_system_create_earth_at_perihelion, 2);
    size_t earth_index = system.body_count;
    (void)solar_system_append(&system, &earth);
    append_dated_moon(&system, solar_system_create_moon_at_perigee_near_earth(&earth), earth_index);
    place_family_barycenter(&system, earth_index);
    Body mars = planet_at_epoch(solar_system_create_mars_at_perihelion, 3);
    size_t mars_index = system.body_count;
    (void)solar_system_append(&system, &mars);
    append_dated_moon(&system, solar_system_create_phobos_at_periareion_near_mars(&mars), mars_index);
    append_dated_moon(&system, solar_system_create_deimos_at_periareion_near_mars(&mars), mars_index);
    place_family_barycenter(&system, mars_index);
    Body vesta = small_body_at_epoch(solar_system_create_vesta_at_perihelion, BODY_ID_VESTA);
    (void)solar_system_append(&system, &vesta);
    /* Each giant planet carries only its major moons here. */
    Body (*const giants[])(void) = {solar_system_create_jupiter_at_perihelion, solar_system_create_saturn_at_perihelion,
        solar_system_create_uranus_at_perihelion, solar_system_create_neptune_at_perihelion};
    for (size_t i = 0; i < sizeof(giants) / sizeof(giants[0]); ++i) {
        Body planet = planet_at_epoch(giants[i], 4 + i);
        size_t index = system.body_count;
        (void)solar_system_append(&system, &planet);
        append_moons(&system, index, true);
        place_family_barycenter(&system, index);
    }
    /* Charon carries 12% of Pluto's mass, so their barycenter lies outside
     * Pluto: in this scene Pluto visibly circles a point in empty space. */
    Body pluto = small_body_at_epoch(solar_system_create_pluto_at_perihelion, BODY_ID_PLUTO);
    size_t pluto_index = system.body_count;
    (void)solar_system_append(&system, &pluto);
    append_moons(&system, pluto_index, true);
    place_family_barycenter(&system, pluto_index);
    /* Remaining main-scene dwarf planets (Ceres, Eris, Haumea, Makemake) stay
     * single bodies without unpinned outer moons (SPEC R23). */
    Body (*const dwarfs[])(void) = {
        solar_system_create_ceres_at_perihelion,
        solar_system_create_eris_at_perihelion,
        solar_system_create_haumea_at_perihelion,
        solar_system_create_makemake_at_perihelion,
    };
    const BodyId dwarf_ids[] = {BODY_ID_CERES, BODY_ID_ERIS, BODY_ID_HAUMEA, BODY_ID_MAKEMAKE};
    for (size_t i = 0; i < sizeof(dwarfs) / sizeof(dwarfs[0]); ++i) {
        Body dwarf = small_body_at_epoch(dwarfs[i], (int)dwarf_ids[i]);
        (void)solar_system_append(&system, &dwarf);
    }
    return system;
}

/* Builds a dwarf planet at a planar prograde perihelion in the ecliptic (X/Z)
 * plane along unit ecliptic direction (dir_x, dir_y), keeping true SI values
 * and physical-data provenance separate from epoch overrides. */
static Body dwarf_planet_at_perihelion(
    const char *name,
    BodyId id,
    double mass_kg,
    double radius_m,
    double semi_major_axis_m,
    double eccentricity,
    double dir_x,
    double dir_y,
    PhysicalQuality mass_quality,
    PhysicalQuality radius_quality
)
{
    double q = semi_major_axis_m * (1.0 - eccentricity);
    double v = sqrt(SOLAR_G * SOLAR_SUN_MASS_KG * (2.0 / q - 1.0 / semi_major_axis_m));
    Body body = body_create_identified(name, BODY_KIND_DWARF_PLANET, id, BODY_ID_SUN,
        mass_kg, radius_m, ecliptic_plane(q * dir_x, q * dir_y), ecliptic_plane(-v * dir_y, v * dir_x), false);
    body.mass_quality = mass_quality;
    body.radius_quality = radius_quality;
    body.group = "Dwarf planets";
    return body;
}

Body solar_system_create_pluto_at_perihelion(void)
{
    /* Pluto's perihelion (29.6 AU) is inside Neptune's orbit. It starts on
     * the ecliptic +Y axis, opposite Neptune's start on -Y, so the synthetic
     * phases begin about 59 AU apart; the real 3:2 resonance is not modeled. */
    return dwarf_planet_at_perihelion("Pluto", BODY_ID_PLUTO, SOLAR_PLUTO_MASS_KG, SOLAR_PLUTO_RADIUS_M,
        SOLAR_PLUTO_SEMI_MAJOR_AXIS_M, SOLAR_PLUTO_ECCENTRICITY, 0.0, 1.0,
        PHYSICAL_MEASURED, PHYSICAL_MEASURED);
}

Body solar_system_create_ceres_at_perihelion(void)
{
    return dwarf_planet_at_perihelion("Ceres", BODY_ID_CERES, SOLAR_CERES_MASS_KG, SOLAR_CERES_RADIUS_M,
        SOLAR_CERES_SEMI_MAJOR_AXIS_M, SOLAR_CERES_ECCENTRICITY, -1.0, 0.0,
        PHYSICAL_MEASURED, PHYSICAL_MEASURED);
}

Body solar_system_create_eris_at_perihelion(void)
{
    return dwarf_planet_at_perihelion("Eris", BODY_ID_ERIS, SOLAR_ERIS_MASS_KG, SOLAR_ERIS_RADIUS_M,
        SOLAR_ERIS_SEMI_MAJOR_AXIS_M, SOLAR_ERIS_ECCENTRICITY, 1.0, 0.0,
        PHYSICAL_MEASURED, PHYSICAL_MEASURED);
}

Body solar_system_create_haumea_at_perihelion(void)
{
    return dwarf_planet_at_perihelion("Haumea", BODY_ID_HAUMEA, SOLAR_HAUMEA_MASS_KG, SOLAR_HAUMEA_RADIUS_M,
        SOLAR_HAUMEA_SEMI_MAJOR_AXIS_M, SOLAR_HAUMEA_ECCENTRICITY, 0.0, -1.0,
        PHYSICAL_MEASURED, PHYSICAL_ESTIMATED);
}

Body solar_system_create_makemake_at_perihelion(void)
{
    return dwarf_planet_at_perihelion("Makemake", BODY_ID_MAKEMAKE, SOLAR_MAKEMAKE_MASS_KG, SOLAR_MAKEMAKE_RADIUS_M,
        SOLAR_MAKEMAKE_SEMI_MAJOR_AXIS_M, SOLAR_MAKEMAKE_ECCENTRICITY, 0.0, 1.0,
        PHYSICAL_ESTIMATED, PHYSICAL_MEASURED);
}

Body solar_system_create_didymos_at_perihelion(void)
{
    /* Didymos's perihelion (1.01 AU) is near Earth's orbit. It starts on the
     * ecliptic +X axis, 1.4 AU from Earth's start on +Y. */
    double q = SOLAR_DIDYMOS_SEMI_MAJOR_AXIS_M * (1 - SOLAR_DIDYMOS_ECCENTRICITY);
    double v = sqrt(SOLAR_G * SOLAR_SUN_MASS_KG * (2 / q - 1 / SOLAR_DIDYMOS_SEMI_MAJOR_AXIS_M));
    Body didymos = body_create_identified("Didymos", BODY_KIND_ASTEROID, BODY_ID_DIDYMOS, BODY_ID_SUN,
        SOLAR_DIDYMOS_MASS_KG, SOLAR_DIDYMOS_RADIUS_M, ecliptic_plane(q, 0), ecliptic_plane(0, v), false);
    didymos.mass_quality = didymos.radius_quality = PHYSICAL_ESTIMATED;
    didymos.group = "Near-Earth asteroids";
    return didymos;
}

Body solar_system_create_patroclus_at_perihelion(void)
{
    /* Patroclus is a Jupiter trojan near L5, trailing Jupiter by about 60
     * degrees. Jupiter starts on the ecliptic -X axis (longitude 180 deg) and
     * moves prograde, so Patroclus starts at longitude 120 deg with its
     * prograde perihelion velocity (perpendicular to the radius). */
    double q = SOLAR_PATROCLUS_SEMI_MAJOR_AXIS_M * (1 - SOLAR_PATROCLUS_ECCENTRICITY);
    double v = sqrt(SOLAR_G * SOLAR_SUN_MASS_KG * (2 / q - 1 / SOLAR_PATROCLUS_SEMI_MAJOR_AXIS_M));
    double longitude = SOLAR_PI * 2.0 / 3.0;
    Body patroclus = body_create_identified("Patroclus", BODY_KIND_ASTEROID, BODY_ID_PATROCLUS, BODY_ID_SUN,
        SOLAR_PATROCLUS_MASS_KG, SOLAR_PATROCLUS_RADIUS_M, ecliptic_plane(q * cos(longitude), q * sin(longitude)),
        ecliptic_plane(-v * sin(longitude), v * cos(longitude)), false);
    patroclus.mass_quality = patroclus.radius_quality = PHYSICAL_ESTIMATED;
    patroclus.group = "Jupiter trojans";
    return patroclus;
}

int solar_system_family_planet_index(BodyId primary)
{
    switch (primary) {
        case BODY_ID_JUPITER: return 5;
        case BODY_ID_SATURN: return 6;
        case BODY_ID_URANUS: return 7;
        case BODY_ID_NEPTUNE: return 8;
        case BODY_ID_PLUTO:
        case BODY_ID_DIDYMOS:
        case BODY_ID_PATROCLUS: return 9;
        default: return -1;
    }
}

bool solar_system_create_family(BodyId primary, SolarSystem *result)
{
    int planet_index = solar_system_family_planet_index(primary);
    if (planet_index < 0) return false;
    /* The same epoch states as the main scene, without the other planets'
     * moons: their pull on a distant family is negligible (~1e-12 m/s^2) and
     * leaving them out keeps the largest scene affordable (SPEC A82).
     * Non-primary planets keep their planet-only masses (unlike experiment.c's
     * system GMs) so physical inspector masses remain uniform across scenes. */
    SolarSystem system = solar_system_create_sun_only();
    Body (*const planets[])(void) = {solar_system_create_mercury_at_perihelion, solar_system_create_venus_at_perihelion,
        solar_system_create_earth_at_perihelion, solar_system_create_mars_at_perihelion,
        solar_system_create_jupiter_at_perihelion, solar_system_create_saturn_at_perihelion,
        solar_system_create_uranus_at_perihelion, solar_system_create_neptune_at_perihelion};
    for (size_t i = 0; i < sizeof(planets) / sizeof(planets[0]); ++i) {
        Body body = planet_at_epoch(planets[i], i);
        (void)solar_system_append(&system, &body);
    }
    if (planet_index == 9) {
        Body (*factory)(void) = primary == BODY_ID_PLUTO ? solar_system_create_pluto_at_perihelion
            : primary == BODY_ID_DIDYMOS ? solar_system_create_didymos_at_perihelion
            : solar_system_create_patroclus_at_perihelion;
        Body body = small_body_at_epoch(factory, (int)primary);
        (void)solar_system_append(&system, &body);
    }
    append_moons(&system, (size_t)planet_index, false);
    place_family_barycenter(&system, (size_t)planet_index);
    *result = system;
    return true;
}

Body solar_system_create_uranus_at_perihelion(void)
{
    double q = SOLAR_URANUS_SEMI_MAJOR_AXIS_M * (1-SOLAR_URANUS_ECCENTRICITY);
    double v = sqrt(SOLAR_G*SOLAR_SUN_MASS_KG*(2/q-1/SOLAR_URANUS_SEMI_MAJOR_AXIS_M));
    return body_create_identified("Uranus", BODY_KIND_PLANET, BODY_ID_URANUS, BODY_ID_SUN,
        SOLAR_URANUS_MASS_KG, SOLAR_URANUS_RADIUS_M, ecliptic_plane(q, 0), ecliptic_plane(0, v), false);
}

Body solar_system_create_neptune_at_perihelion(void)
{
    double q = SOLAR_NEPTUNE_SEMI_MAJOR_AXIS_M * (1-SOLAR_NEPTUNE_ECCENTRICITY);
    double v = sqrt(SOLAR_G*SOLAR_SUN_MASS_KG*(2/q-1/SOLAR_NEPTUNE_SEMI_MAJOR_AXIS_M));
    return body_create_identified("Neptune", BODY_KIND_PLANET, BODY_ID_NEPTUNE, BODY_ID_SUN,
        SOLAR_NEPTUNE_MASS_KG, SOLAR_NEPTUNE_RADIUS_M, ecliptic_plane(0, -q), ecliptic_plane(v, 0), false);
}

SolarSystem solar_system_create_sun_mercury_venus_earth_moon_mars_phobos_deimos_vesta_jupiter(void)
{
    SolarSystem system = solar_system_create_sun_mercury_venus_earth_moon_mars_phobos_deimos_vesta();
    Body jupiter = solar_system_create_jupiter_at_perihelion();
    (void)solar_system_append(&system, &jupiter);
    return system;
}

void solar_system_step(SolarSystem *system, double dt_seconds)
{
    physics_step(system->bodies, system->body_count, dt_seconds);
    system->elapsed_seconds += dt_seconds;
}
int solar_system_parent_index(const SolarSystem *system, size_t body_index)
{
    if (body_index >= system->body_count) return -1;
    BodyId parent = system->bodies[body_index].parent_id;
    if (parent == BODY_ID_NONE || parent == BODY_ID_UNKNOWN) return -1;
    for (size_t i = 0; i < system->body_count; ++i) {
        if (system->bodies[i].id == parent) return (int)i;
    }
    return -1;
}
