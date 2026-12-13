#include "require_assert.h"
#include "test_helpers.h"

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
    assert(!solar_events_scan(1e-6, NULL, NULL)); /* ticks_real < 1 */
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
    assert(!solar_event_sky_geometry(NULL, 4, 3, 0, &moon_geo));
    assert(!solar_event_sky_geometry(&system, 4, 3, 0, NULL));
    assert(!solar_event_sky_geometry(&system, 999, 3, 0, &moon_geo));

    /* Unknown or zero radius yields 0 arcsec disc rather than NaN. */
    SolarSystem unknown_r = system;
    unknown_r.bodies[4].radius_quality = PHYSICAL_UNKNOWN;
    assert(solar_event_sky_geometry(&unknown_r, 4, 3, 0, &moon_geo));
    ASSERT_CLOSE(moon_geo.angular_diameter_arcsec, 0.0, 0.0);
    unknown_r.bodies[4].radius_quality = PHYSICAL_MEASURED;
    unknown_r.bodies[4].radius_m = 0.0;
    assert(solar_event_sky_geometry(&unknown_r, 4, 3, 0, &moon_geo));
    ASSERT_CLOSE(moon_geo.angular_diameter_arcsec, 0.0, 0.0);

    /* Synthetic alignment: Jupiter at (0, 0, 5.2 AU), Sun at origin, Io directly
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

    /* Night-side observer behind Jupiter yields negative observer_cosine. */
    Body behind = earth;
    behind.position_m = (Vec3d){0.0, 0.0, 6.0 * SOLAR_AU_METERS};
    assert(solar_event_umbra_transit(&jupiter, &io, &sun, &behind, &miss_ratio, &obs_cos));
    assert(obs_cos < -0.9);

    /* Moving Io behind Jupiter (anti-solar side) must never trigger a shadow transit. */
    io.position_m.z = 5.2 * SOLAR_AU_METERS + 4.217e8;
    assert(!solar_event_umbra_transit(&jupiter, &io, &sun, &earth, &miss_ratio, &obs_cos));

    /* Caster on the far side of the Sun (behind Sun) must be rejected. */
    io.position_m = (Vec3d){0.0, 0.0, -SOLAR_AU_METERS};
    assert(!solar_event_umbra_transit(&jupiter, &io, &sun, &earth, &miss_ratio, &obs_cos));

    /* Moving Io far perpendicular to the Sun-Jupiter line misses the disc. */
    io.position_m = (Vec3d){2.0 * SOLAR_JUPITER_RADIUS_M, 0, 5.2 * SOLAR_AU_METERS - 4.217e8};
    assert(!solar_event_umbra_transit(&jupiter, &io, &sun, &earth, &miss_ratio, &obs_cos));

    /* Antumbra (tiny caster whose umbral cone pinches out before receiver) is rejected. */
    Body tiny = io;
    tiny.position_m = (Vec3d){0.0, 0.0, 5.2 * SOLAR_AU_METERS - 4.217e8};
    tiny.radius_m = 100000.0;
    assert(!solar_event_umbra_transit(&jupiter, &tiny, &sun, &earth, &miss_ratio, &obs_cos));

    /* Off-center total lunar eclipse: Moon at 1.37 R_Moon off Earth's shadow axis
     * is still completely immersed inside Earth's ~2.65 R_Moon umbral cone. */
    Body earth_at_1au = earth;
    earth_at_1au.position_m = (Vec3d){0.0, 0.0, SOLAR_AU_METERS};
    Body moon = body_create_identified("Moon", BODY_KIND_MOON, BODY_ID_MOON, BODY_ID_EARTH,
        SOLAR_MOON_MASS_KG, SOLAR_MOON_RADIUS_M,
        (Vec3d){1.37 * SOLAR_MOON_RADIUS_M, 0.0, SOLAR_AU_METERS + SOLAR_MOON_SEMI_MAJOR_AXIS_M},
        vec3d_zero(), false);
    assert(solar_event_umbra_transit(&moon, &earth_at_1au, &sun, &earth_at_1au, &miss_ratio, &obs_cos));
    ASSERT_CLOSE(miss_ratio, 1.37, 1e-2);
    assert(obs_cos > 0.99);

    /* Partial lunar eclipse at 2.0 R_Moon off-axis still intersects Earth's umbra; 5.0 R_Moon misses. */
    moon.position_m.x = 2.0 * SOLAR_MOON_RADIUS_M;
    assert(solar_event_umbra_transit(&moon, &earth_at_1au, &sun, &earth_at_1au, &miss_ratio, &obs_cos));
    ASSERT_CLOSE(miss_ratio, 2.0, 1e-2);
    moon.position_m.x = 5.0 * SOLAR_MOON_RADIUS_M;
    assert(!solar_event_umbra_transit(&moon, &earth_at_1au, &sun, &earth_at_1au, &miss_ratio, &obs_cos));

    /* Unknown radius and NULL pointer guards. */
    moon.position_m.x = 0.0;
    moon.radius_quality = PHYSICAL_UNKNOWN;
    assert(!solar_event_umbra_transit(&moon, &earth_at_1au, &sun, &earth_at_1au, &miss_ratio, &obs_cos));
    moon.radius_quality = PHYSICAL_MEASURED;
    assert(!solar_event_umbra_transit(NULL, &earth_at_1au, &sun, &earth_at_1au, &miss_ratio, &obs_cos));
    assert(!solar_event_umbra_transit(&moon, &earth_at_1au, &sun, &earth_at_1au, NULL, &obs_cos));
    assert(!solar_event_umbra_transit(&moon, &earth_at_1au, &sun, &earth_at_1au, &miss_ratio, NULL));
}

static bool stop_after_one(const SolarEvent *event, void *user_data)
{
    size_t *seen = (size_t *)user_data;
    (void)event;
    (*seen)++;
    return false;
}

typedef struct MultiScanStats {
    size_t counts[SOLAR_EVENT_COUNT];
    double last_seconds;
    bool has_saturn_opposition;
    bool has_2026_lunar_eclipse;
    size_t total;
} MultiScanStats;

static bool record_multi_scan(const SolarEvent *event, void *user_data)
{
    MultiScanStats *st = (MultiScanStats *)user_data;
    assert(event->type >= 0 && event->type < SOLAR_EVENT_COUNT);
    assert(event->elapsed_seconds >= st->last_seconds);
    st->last_seconds = event->elapsed_seconds;
    st->counts[event->type]++;
    st->total++;
    assert(strlen(event->timestamp) == 16 && event->timestamp[10] == 'T' && event->timestamp[13] == ':');
    assert(event->body_slug && event->body_name && event->summary[0]);
    if (event->type == SOLAR_EVENT_OPPOSITION && strcmp(event->body_slug, "saturn") == 0) {
        st->has_saturn_opposition = true;
        assert(strstr(event->summary, "rings tilted") != NULL);
        assert(event->metric >= 0.0 && event->metric <= 30.0);
    }
    if (event->type == SOLAR_EVENT_LUNAR_ECLIPSE && strncmp(event->timestamp, "2026-08-28", 10) == 0) {
        st->has_2026_lunar_eclipse = true;
    }
    return true;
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

    /* Capacity truncation stops cleanly at 1 event. */
    SolarEvent single[1];
    size_t one_count = 0;
    assert(solar_events_collect(45.0, single, 1, &one_count));
    assert(one_count == 1);

    size_t early_count = 0;
    assert(solar_events_scan(45.0, stop_after_one, &early_count));
    assert(early_count == 1);
}

static void test_all_seven_event_types_and_scan_end_eclipse_flush(void)
{
    /* 400 days from 2026-06-09 exercises all 7 event detectors and verifies
     * strict chronological ordering across the dynamically-grown PendingQueue. */
    MultiScanStats stats = {.last_seconds = -1.0};
    assert(solar_events_scan(400.0, record_multi_scan, &stats));
    for (int t = 0; t < SOLAR_EVENT_COUNT; ++t) {
        assert(stats.counts[t] > 0);
    }
    assert(stats.has_saturn_opposition);
    assert(stats.has_2026_lunar_eclipse);

    /* Scan ending 25 minutes after the 2026-08-28T04:15 eclipse peak (while
     * the Moon is still inside Earth's umbra) must flush the open eclipse window. */
    const double days_mid_eclipse = 80.0 + (4.0 * 60.0 + 40.0) / 1440.0;
    MultiScanStats flush_stats = {.last_seconds = -1.0};
    assert(solar_events_scan(days_mid_eclipse, record_multi_scan, &flush_stats));
    assert(flush_stats.has_2026_lunar_eclipse);
}

int main(void)
{
    test_event_type_names_and_invalid_inputs();
    test_sky_geometry_and_umbra_transit_helpers();
    test_scan_produces_lunar_phases_and_respects_early_stop();
    test_all_seven_event_types_and_scan_end_eclipse_flush();
    puts("test_events passed");
    return 0;
}
