#include "require_assert.h"

#include <assert.h>
#include <math.h>
#include <stdio.h>
#include <string.h>

#include "sim/constants.h"
#include "sim/events.h"

static void test_event_type_names_and_invalid_inputs(void)
{
    assert(strcmp(solar_event_type_name(SOLAR_EVENT_LUNAR_CRESCENT), "lunar-crescent") == 0);
    assert(strcmp(solar_event_type_name(SOLAR_EVENT_LUNAR_QUARTER), "lunar-quarter") == 0);
    assert(strcmp(solar_event_type_name(SOLAR_EVENT_VENUS_CRESCENT), "venus-crescent") == 0);
    assert(strcmp(solar_event_type_name(SOLAR_EVENT_OPPOSITION), "opposition") == 0);
    assert(strcmp(solar_event_type_name(SOLAR_EVENT_SHADOW_TRANSIT), "shadow-transit") == 0);
    assert(strcmp(solar_event_type_name(SOLAR_EVENT_CONJUNCTION), "conjunction") == 0);
    assert(strcmp(solar_event_type_name(SOLAR_EVENT_LUNAR_ECLIPSE), "lunar-eclipse") == 0);
    assert(solar_event_type_name(SOLAR_EVENT_COUNT) == NULL);

    SolarEvent events[4];
    size_t count = 99;
    assert(!solar_events_scan(0.0, NULL, NULL));
    assert(!solar_events_scan(-5.0, NULL, NULL));
    assert(!solar_events_scan(NAN, NULL, NULL));
    assert(!solar_events_scan(SOLAR_EVENT_MAX_DAYS + 1.0, NULL, NULL));
    assert(!solar_events_collect(10.0, NULL, 4, &count));
    assert(!solar_events_collect(10.0, events, 0, &count));
    assert(!solar_events_collect(10.0, events, 4, NULL));
    assert(!solar_events_collect(-1.0, events, 4, &count));
}

static void test_sky_geometry_and_umbra_transit_helpers(void)
{
    SolarSystem system = solar_system_create_current();
    SolarSkyGeometry moon_geo = {0};
    assert(solar_event_sky_geometry(&system, 4, 3, 0, &moon_geo));
    assert(moon_geo.distance_m > 3.5e8 && moon_geo.distance_m < 4.2e8);
    assert(moon_geo.angular_diameter_arcsec > 1700.0 && moon_geo.angular_diameter_arcsec < 2100.0);
    assert(moon_geo.elongation_deg >= 0.0 && moon_geo.elongation_deg <= 180.0);
    assert(moon_geo.illuminated_fraction >= 0.0 && moon_geo.illuminated_fraction <= 1.0);
    assert(!solar_event_sky_geometry(&system, 3, 3, 0, &moon_geo));

    /* Synthetic alignment: Jupiter at (0, 0, 5 AU), Sun at origin, Io directly
     * between them on Jupiter's Sunward side, and Earth slightly off-axis
     * facing Jupiter's sunlit side. */
    Body sun = body_create_identified("Sun", BODY_KIND_STAR, BODY_ID_SUN, BODY_ID_NONE,
        SOLAR_SUN_MASS_KG, SOLAR_SUN_RADIUS_M, vec3d_zero(), vec3d_zero(), true);
    Body jupiter = body_create_identified("Jupiter", BODY_KIND_PLANET, BODY_ID_JUPITER, BODY_ID_SUN,
        SOLAR_JUPITER_MASS_KG, SOLAR_JUPITER_RADIUS_M, (Vec3d){0, 0, 5.2 * SOLAR_AU_METERS}, vec3d_zero(), false);
    Body io = body_create_identified("Io", BODY_KIND_MOON, BODY_ID_IO, BODY_ID_JUPITER,
        0.0, 1821600.0, (Vec3d){0, 0, 5.2 * SOLAR_AU_METERS - 4.217e8}, vec3d_zero(), false);
    Body earth = body_create_identified("Earth", BODY_KIND_PLANET, BODY_ID_EARTH, BODY_ID_SUN,
        SOLAR_EARTH_MASS_KG, SOLAR_EARTH_RADIUS_M, (Vec3d){0.5 * SOLAR_AU_METERS, 0, SOLAR_AU_METERS}, vec3d_zero(), false);

    double miss_ratio = 99.0, obs_cos = 0.0;
    assert(solar_event_umbra_transit(&jupiter, &io, &sun, &earth, &miss_ratio, &obs_cos));
    assert(miss_ratio < 0.01);
    assert(obs_cos > 0.9);

    /* Moving Io behind Jupiter (anti-solar side) must never trigger a shadow transit. */
    io.position_m.z = 5.2 * SOLAR_AU_METERS + 4.217e8;
    assert(!solar_event_umbra_transit(&jupiter, &io, &sun, &earth, &miss_ratio, &obs_cos));

    /* Moving Io far perpendicular to the Sun-Jupiter line misses the disc. */
    io.position_m = (Vec3d){2.0 * SOLAR_JUPITER_RADIUS_M, 0, 5.2 * SOLAR_AU_METERS - 4.217e8};
    assert(!solar_event_umbra_transit(&jupiter, &io, &sun, &earth, &miss_ratio, &obs_cos));
}

static bool stop_after_one(const SolarEvent *event, void *user_data)
{
    size_t *seen = (size_t *)user_data;
    (void)event;
    (*seen)++;
    return false;
}

static void test_scan_produces_lunar_phases_and_respects_early_stop(void)
{
    /* Over 45 days from 2026-06-09, at least one lunar quarter and one lunar
     * crescent must occur at valid YYYY-MM-DDTHH:MM timestamps. */
    SolarEvent events[64];
    size_t count = 0;
    assert(solar_events_collect(45.0, events, 64, &count));
    assert(count >= 2);

    bool has_quarter = false, has_crescent = false;
    double prev_time = -1.0;
    for (size_t i = 0; i < count; ++i) {
        const SolarEvent *e = &events[i];
        assert(e->elapsed_seconds > 0.0 && e->elapsed_seconds <= 45.0 * SOLAR_DAY_SECONDS);
        assert(e->elapsed_seconds >= prev_time);
        prev_time = e->elapsed_seconds;
        assert(strlen(e->timestamp) == 16 && e->timestamp[10] == 'T' && e->timestamp[13] == ':');
        assert(e->body_slug && e->body_name && e->summary[0]);
        assert(e->fov_deg >= 0.02 && e->fov_deg <= 70.0);
        assert(isfinite(e->elongation_deg) && e->elongation_deg >= 0.0 && e->elongation_deg <= 180.0);
        assert(isfinite(e->illuminated_fraction) && e->illuminated_fraction >= 0.0 && e->illuminated_fraction <= 1.0);
        if (e->type == SOLAR_EVENT_LUNAR_QUARTER) has_quarter = true;
        if (e->type == SOLAR_EVENT_LUNAR_CRESCENT) has_crescent = true;
    }
    assert(has_quarter);
    assert(has_crescent);

    size_t early_count = 0;
    assert(solar_events_scan(45.0, stop_after_one, &early_count));
    assert(early_count == 1);
}

int main(void)
{
    test_event_type_names_and_invalid_inputs();
    test_sky_geometry_and_umbra_transit_helpers();
    test_scan_produces_lunar_phases_and_respects_early_stop();
    puts("test_events passed");
    return 0;
}
