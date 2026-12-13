#ifndef SOLAR_EVENTS_H
#define SOLAR_EVENTS_H

#include <stdbool.h>
#include <stddef.h>

#include "solar_system.h"

/* Maximum scan window matching the simulator's 50-year calendar (2026-06-09..2076-06-08). */
#define SOLAR_EVENT_MAX_DAYS 18262.0

typedef enum SolarEventType {
    SOLAR_EVENT_LUNAR_CRESCENT = 0,
    SOLAR_EVENT_LUNAR_QUARTER,
    SOLAR_EVENT_VENUS_CRESCENT,
    SOLAR_EVENT_OPPOSITION,
    SOLAR_EVENT_SHADOW_TRANSIT,
    SOLAR_EVENT_CONJUNCTION,
    SOLAR_EVENT_LUNAR_ECLIPSE,
    SOLAR_EVENT_COUNT
} SolarEventType;

typedef struct SolarEvent {
    SolarEventType type;
    double elapsed_seconds;
    char timestamp[24];          /* "YYYY-MM-DDTHH:MM" TDB */
    const char *body_slug;       /* primary target slug for ?body=... */
    const char *body_name;       /* primary target display name */
    const char *companion_slug;  /* moon or second planet slug (or NULL) */
    const char *companion_name;  /* moon or second planet name (or NULL) */
    double fov_deg;              /* recommended View from Earth field of view (deg) */
    double elongation_deg;       /* Sun-Earth-target elongation angle (deg) */
    double illuminated_fraction; /* lit disc fraction in [0, 1] */
    double angular_diameter_arcsec; /* apparent disc diameter of target (arcsec) */
    double metric;               /* transit miss ratio, ring tilt (deg), or separation (deg) */
    char summary[160];           /* quantitative human-readable summary */
} SolarEvent;

typedef struct SolarSkyGeometry {
    double distance_m;
    double angular_diameter_arcsec;
    double elongation_deg;
    double illuminated_fraction;
} SolarSkyGeometry;

typedef bool (*SolarEventCallback)(const SolarEvent *event, void *user_data);

/* Stable lowercase event-type slug, or NULL if out of range. */
const char *solar_event_type_name(SolarEventType type);

/* Scans `days` forward from the 2026-06-09 core scene using fixed 15-second
 * Velocity-Verlet steps (matching solar-lab and the live simulator). Lunar and
 * Venus phases, Galilean shadow transits, and lunar eclipses are sampled every
 * whole calendar minute (60 s); planetary oppositions and conjunctions are
 * sampled every 15 minutes (900 s).
 * Event timestamps are geometric (no light-time delay, ~35-53 min earlier than
 * Earth-observed Jupiter transit tables) so they align with the simulator's
 * instantaneous geometric sky.
 * Note (SPEC A93): this simulation integrates fixed-Sun Newtonian gravity
 * plus planetary J2 without relativity or tides, so event instants drift
 * gradually from JPL Horizons ephemerides over multi-year runs.
 * Returning false from `callback` stops scanning early without error. */
bool solar_events_scan(double days, SolarEventCallback callback, void *user_data);

/* Convenience helper storing up to `capacity` events and stopping once full. */
bool solar_events_collect(double days, SolarEvent *out, size_t capacity, size_t *out_count);

/* Pure SI geometry from `earth_index` toward `body_index` lit by `star_index`. */
bool solar_event_sky_geometry(const SolarSystem *system, size_t body_index, size_t earth_index,
    size_t star_index, SolarSkyGeometry *out);

/* Tests whether `caster`'s umbral cone (projected along `star -> caster`)
 * intersects `receiver`'s disc. Sets `*miss_ratio` = miss / receiver_radius
 * (distance of receiver centre from the shadow axis) and `*observer_cosine` =
 * dot(surface_normal, dir_to_observer) at the eclipsed point on `receiver`. */
bool solar_event_umbra_transit(const Body *receiver, const Body *caster, const Body *star,
    const Body *observer, double *miss_ratio, double *observer_cosine);

#endif
