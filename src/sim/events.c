#include "events.h"

#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "constants.h"
#include "orbit.h"
#include "physics.h"
#include "scene_epoch.h"

#define EVENT_STEP_SECONDS 15.0
#define EVENT_TICKS_PER_MINUTE 4ULL
#define EVENT_TICKS_PER_QUARTER_HOUR 60ULL
#define EVENT_PENDING_INITIAL_CAPACITY 128
#define EVENT_CONJUNCTION_HYSTERESIS_DEG 0.05

static double clamp_unit(double value)
{
    if (value < -1.0) return -1.0;
    if (value > 1.0) return 1.0;
    return value;
}

static const char *body_slug_for_id(BodyId id)
{
    switch (id) {
        case BODY_ID_SUN: return "sun";
        case BODY_ID_MERCURY: return "mercury";
        case BODY_ID_VENUS: return "venus";
        case BODY_ID_EARTH: return "earth";
        case BODY_ID_MOON: return "moon";
        case BODY_ID_MARS: return "mars";
        case BODY_ID_JUPITER: return "jupiter";
        case BODY_ID_IO: return "io";
        case BODY_ID_EUROPA: return "europa";
        case BODY_ID_GANYMEDE: return "ganymede";
        case BODY_ID_CALLISTO: return "callisto";
        case BODY_ID_SATURN: return "saturn";
        case BODY_ID_URANUS: return "uranus";
        case BODY_ID_NEPTUNE: return "neptune";
        default: return NULL;
    }
}

const char *solar_event_type_name(SolarEventType type)
{
    switch (type) {
        case SOLAR_EVENT_LUNAR_CRESCENT: return "lunar-crescent";
        case SOLAR_EVENT_LUNAR_QUARTER: return "lunar-quarter";
        case SOLAR_EVENT_VENUS_CRESCENT: return "venus-crescent";
        case SOLAR_EVENT_OPPOSITION: return "opposition";
        case SOLAR_EVENT_SHADOW_TRANSIT: return "shadow-transit";
        case SOLAR_EVENT_CONJUNCTION: return "conjunction";
        case SOLAR_EVENT_LUNAR_ECLIPSE: return "lunar-eclipse";
        default: return NULL;
    }
}

static int find_body_index(const SolarSystem *system, BodyId id)
{
    for (size_t i = 0; i < system->body_count; ++i) {
        if (system->bodies[i].id == id) return (int)i;
    }
    return -1;
}

static bool format_iso_tdb(double elapsed_seconds, char out[24])
{
    char full[32];
    if (!scene_epoch_format_date(elapsed_seconds, full, sizeof(full))) return false;
    if (strlen(full) < 16) return false;
    memcpy(out, full, 16);
    out[10] = 'T';
    out[16] = '\0';
    return true;
}

static double angular_diameter_arcsec(const Body *body, double distance_m)
{
    if (body->radius_quality != PHYSICAL_UNKNOWN && body->radius_m > 0.0 && distance_m > body->radius_m) {
        return 2.0 * asin(body->radius_m / distance_m) * (180.0 / SOLAR_PI) * 3600.0;
    }
    return 0.0;
}

static bool sky_geometry_with_sun(const SolarSystem *system, size_t body_index, size_t earth_index,
    size_t star_index, Vec3d to_star, double d_star, bool need_disc, SolarSkyGeometry *out)
{
    const Body *body = &system->bodies[body_index];
    const Body *earth = &system->bodies[earth_index];
    const Body *star = &system->bodies[star_index];
    const double degrees = 180.0 / SOLAR_PI;

    Vec3d to_body = vec3d_sub(body->position_m, earth->position_m);
    double d_body = vec3d_length(to_body);
    if (!(d_body > 0.0) || !(d_star > 0.0)) return false;

    Vec3d b_to_star = vec3d_sub(star->position_m, body->position_m);
    double d_bs = vec3d_length(b_to_star);
    if (!(d_bs > 0.0)) return false;

    double c_elong = clamp_unit(vec3d_dot(to_body, to_star) / (d_body * d_star));
    double c_phase = clamp_unit(vec3d_dot(b_to_star, vec3d_scale(to_body, -1.0)) / (d_bs * d_body));

    *out = (SolarSkyGeometry){
        .distance_m = d_body,
        .angular_diameter_arcsec = need_disc ? angular_diameter_arcsec(body, d_body) : 0.0,
        .elongation_deg = acos(c_elong) * degrees,
        .illuminated_fraction = 0.5 * (1.0 + c_phase),
    };
    return isfinite(out->elongation_deg) && isfinite(out->illuminated_fraction);
}

bool solar_event_sky_geometry(const SolarSystem *system, size_t body_index, size_t earth_index,
    size_t star_index, SolarSkyGeometry *out)
{
    if (!system || !out) return false;
    if (body_index >= system->body_count || earth_index >= system->body_count || star_index >= system->body_count)
        return false;
    if (body_index == earth_index || body_index == star_index || earth_index == star_index) return false;

    Vec3d to_star = vec3d_sub(system->bodies[star_index].position_m, system->bodies[earth_index].position_m);
    double d_star = vec3d_length(to_star);
    return sky_geometry_with_sun(system, body_index, earth_index, star_index, to_star, d_star, true, out);
}

/* Computes umbral-cone geometry along the exact shadow axis (star -> caster).
 * Returns true when caster lies between star and receiver along that axis, the
 * umbral cone still has positive radius at the receiver, and the cone
 * intersects receiver's disc (miss < umbra_radius + receiver_radius). */
static bool umbra_cone_geometry(const Body *receiver, const Body *caster, const Body *star,
    const Body *observer, double *miss_out, double *umbra_radius_out, double *observer_cosine)
{
    if (!receiver || !caster || !star || !observer || !miss_out || !umbra_radius_out || !observer_cosine)
        return false;
    if (receiver->radius_quality == PHYSICAL_UNKNOWN || caster->radius_quality == PHYSICAL_UNKNOWN) return false;
    if (!(receiver->radius_m > 0.0) || !(caster->radius_m > 0.0) || !(star->radius_m > 0.0)) return false;

    Vec3d sc = vec3d_sub(caster->position_m, star->position_m);
    double d_cs = vec3d_length(sc);
    if (!(d_cs > 0.0)) return false;
    /* Unit axis pointing anti-solar from star through caster. */
    Vec3d axis = vec3d_scale(sc, 1.0 / d_cs);

    Vec3d cr = vec3d_sub(receiver->position_m, caster->position_m);
    double along = vec3d_dot(cr, axis);
    /* Receiver must lie strictly behind caster on the anti-solar side. */
    if (!(along > 0.0)) return false;

    Vec3d perp = vec3d_sub(cr, vec3d_scale(axis, along));
    double miss = vec3d_length(perp);
    double receiver_r = receiver->radius_m;

    double travel = along;
    double h = 0.0;
    if (miss < receiver_r) {
        h = sqrt(fmax(0.0, receiver_r * receiver_r - miss * miss));
        travel = along - h;
    }
    if (!(travel > 0.0)) return false;

    /* Umbral cone radius at the receiver: tapers from caster_r toward the apex. */
    double umbra_radius = caster->radius_m - travel * (star->radius_m - caster->radius_m) / d_cs;
    if (!(umbra_radius > 0.0)) return false;
    if (miss >= umbra_radius + receiver_r) return false;

    Vec3d surface_normal;
    if (miss < receiver_r) {
        /* Shadow centerline pierces receiver's sunward hemisphere at -perp - h*axis. */
        surface_normal = vec3d_scale(vec3d_add(vec3d_scale(perp, -1.0), vec3d_scale(axis, -h)), 1.0 / receiver_r);
    } else {
        /* Receiver centre lies outside the shadow axis: pick the eclipsed point
         * closest to the sub-solar centre (sub-solar itself when miss <= umbra_radius). */
        double d_hit = fmax(0.0, miss - umbra_radius);
        double h_hit = sqrt(fmax(0.0, receiver_r * receiver_r - d_hit * d_hit));
        Vec3d radial = vec3d_scale(perp, -d_hit / miss);
        surface_normal = vec3d_scale(vec3d_add(radial, vec3d_scale(axis, -h_hit)), 1.0 / receiver_r);
    }

    Vec3d surface_pos = vec3d_add(receiver->position_m, vec3d_scale(surface_normal, receiver_r));
    Vec3d to_obs = vec3d_sub(observer->position_m, surface_pos);
    double d_obs = vec3d_length(to_obs);
    if (!(d_obs > 0.0)) return false;

    *miss_out = miss;
    *umbra_radius_out = umbra_radius;
    *observer_cosine = vec3d_dot(surface_normal, vec3d_scale(to_obs, 1.0 / d_obs));
    return true;
}

bool solar_event_umbra_transit(const Body *receiver, const Body *caster, const Body *star,
    const Body *observer, double *miss_ratio, double *observer_cosine)
{
    if (!miss_ratio || !observer_cosine) return false;
    double miss = 0.0, umbra_radius = 0.0, obs_cos = 0.0;
    if (!umbra_cone_geometry(receiver, caster, star, observer, &miss, &umbra_radius, &obs_cos)) return false;
    *miss_ratio = miss / receiver->radius_m;
    *observer_cosine = obs_cos;
    return true;
}

/* Stable binary min-heap keyed by (elapsed_seconds, seq) so equal-timestamp
 * events flush in exact insertion order while avoiding O(K^2) memmove shifts. */
typedef struct QueuedEvent {
    SolarEvent event;
    uint64_t seq;
} QueuedEvent;

typedef struct PendingQueue {
    QueuedEvent *items;
    size_t count;
    size_t capacity;
    uint64_t next_seq;
    SolarEventCallback callback;
    void *user_data;
    bool stopped;
    bool oom;
} PendingQueue;

static inline bool queued_before(const QueuedEvent *a, const QueuedEvent *b)
{
    if (a->event.elapsed_seconds != b->event.elapsed_seconds)
        return a->event.elapsed_seconds < b->event.elapsed_seconds;
    return a->seq < b->seq;
}

static void queue_destroy(PendingQueue *q)
{
    free(q->items);
    q->items = NULL;
    q->count = 0;
    q->capacity = 0;
}

static bool queue_flush_one(PendingQueue *q)
{
    if (q->count == 0 || q->stopped) return !q->stopped;
    SolarEvent top = q->items[0].event;
    q->count--;
    if (q->count > 0) {
        QueuedEvent moved = q->items[q->count];
        size_t pos = 0;
        for (;;) {
            size_t left = 2 * pos + 1;
            if (left >= q->count) break;
            size_t right = left + 1;
            size_t smallest = (right < q->count && queued_before(&q->items[right], &q->items[left])) ? right : left;
            if (!queued_before(&q->items[smallest], &moved)) break;
            q->items[pos] = q->items[smallest];
            pos = smallest;
        }
        q->items[pos] = moved;
    }
    if (q->callback && !q->callback(&top, q->user_data)) {
        q->stopped = true;
        return false;
    }
    return true;
}

static bool queue_push(PendingQueue *q, const SolarEvent *event)
{
    if (q->stopped || q->oom) return false;
    if (q->count == q->capacity) {
        size_t next_cap = q->capacity == 0 ? EVENT_PENDING_INITIAL_CAPACITY : q->capacity * 2;
        if (next_cap < q->capacity || next_cap > SIZE_MAX / sizeof(q->items[0])) {
            q->oom = true;
            return false;
        }
        QueuedEvent *grown = realloc(q->items, next_cap * sizeof(q->items[0]));
        if (!grown) {
            q->oom = true;
            return false;
        }
        q->items = grown;
        q->capacity = next_cap;
    }
    QueuedEvent entry = {.event = *event, .seq = q->next_seq++};
    size_t pos = q->count++;
    while (pos > 0) {
        size_t parent = (pos - 1) / 2;
        if (!queued_before(&entry, &q->items[parent])) break;
        q->items[pos] = q->items[parent];
        pos = parent;
    }
    q->items[pos] = entry;
    return true;
}

static bool queue_flush_before(PendingQueue *q, double horizon_seconds)
{
    while (q->count > 0 && q->items[0].event.elapsed_seconds < horizon_seconds) {
        if (!queue_flush_one(q)) return false;
    }
    return true;
}

typedef struct WindowExtremum {
    bool active;
    bool wait_for_descent;
    double prev_score;
    double best_score;
    SolarEvent best_event;
} WindowExtremum;

static SolarEvent make_base_event(SolarEventType type, double elapsed_seconds, const Body *target,
    const Body *companion, double fov_deg, const SolarSkyGeometry *geo, double metric)
{
    SolarEvent ev = {0};
    ev.type = type;
    ev.elapsed_seconds = elapsed_seconds;
    format_iso_tdb(elapsed_seconds, ev.timestamp);
    ev.body_slug = body_slug_for_id(target->id);
    ev.body_name = target->name;
    if (companion) {
        ev.companion_slug = body_slug_for_id(companion->id);
        ev.companion_name = companion->name;
    }
    ev.fov_deg = fov_deg;
    ev.elongation_deg = geo->elongation_deg;
    ev.illuminated_fraction = geo->illuminated_fraction;
    ev.angular_diameter_arcsec = geo->angular_diameter_arcsec > 0.0
        ? geo->angular_diameter_arcsec : angular_diameter_arcsec(target, geo->distance_m);
    ev.metric = metric;
    return ev;
}

bool solar_events_scan(double days, SolarEventCallback callback, void *user_data)
{
    if (!isfinite(days) || !(days > 0.0) || days > SOLAR_EVENT_MAX_DAYS) return false;

    const double total_seconds = days * SOLAR_DAY_SECONDS;
    const double ticks_real = total_seconds / EVENT_STEP_SECONDS;
    if (!isfinite(ticks_real) || ticks_real < 1.0) return false;
    const uint64_t total_ticks = (uint64_t)llround(ticks_real);

    SolarSystem sys = solar_system_create_current();
    const bool batch_active = physics_verlet_batch_begin(sys.bodies, sys.body_count, NULL);
    if (batch_active) {
        physics_verlet_batch_prime_accelerations(false);
    } else {
        physics_compute_accelerations(sys.bodies, sys.body_count);
    }

    const int sun = find_body_index(&sys, BODY_ID_SUN);
    const int earth = find_body_index(&sys, BODY_ID_EARTH);
    const int moon = find_body_index(&sys, BODY_ID_MOON);
    const int mercury = find_body_index(&sys, BODY_ID_MERCURY);
    const int venus = find_body_index(&sys, BODY_ID_VENUS);
    const int mars = find_body_index(&sys, BODY_ID_MARS);
    const int jupiter = find_body_index(&sys, BODY_ID_JUPITER);
    const int saturn = find_body_index(&sys, BODY_ID_SATURN);
    const int uranus = find_body_index(&sys, BODY_ID_URANUS);
    const int neptune = find_body_index(&sys, BODY_ID_NEPTUNE);
    const int galilean[4] = {
        find_body_index(&sys, BODY_ID_IO),
        find_body_index(&sys, BODY_ID_EUROPA),
        find_body_index(&sys, BODY_ID_GANYMEDE),
        find_body_index(&sys, BODY_ID_CALLISTO),
    };
    if (sun < 0 || earth < 0 || moon < 0 || mercury < 0 || venus < 0 || mars < 0 ||
        jupiter < 0 || saturn < 0 || uranus < 0 || neptune < 0) {
        if (batch_active) physics_verlet_batch_end(sys.bodies, sys.body_count);
        return false;
    }
    for (size_t k = 0; k < 4; ++k) {
        if (galilean[k] < 0) {
            if (batch_active) physics_verlet_batch_end(sys.bodies, sys.body_count);
            return false;
        }
    }

    const int opp_planets[5] = {mars, jupiter, saturn, uranus, neptune};
    const double opp_fovs[5] = {0.02, 0.15, 0.03, 0.02, 0.02};
    /* Priority order for selecting the primary target in a planetary conjunction. */
    const int conj_planets[5] = {venus, jupiter, saturn, mars, mercury};

    WindowExtremum transit_windows[4] = {0};
    WindowExtremum eclipse_window = {0};
    WindowExtremum opp_windows[5] = {0};
    WindowExtremum conj_windows[10] = {0};

    SolarSkyGeometry moon_prev = {0}, venus_prev = {0};
    bool have_prev_minute = false;
    const double degrees = 180.0 / SOLAR_PI;

    PendingQueue queue = {.callback = callback, .user_data = user_data};
    bool ok = true;

    const uint64_t minute_ticks_end = (total_ticks / EVENT_TICKS_PER_MINUTE) * EVENT_TICKS_PER_MINUTE;
    for (uint64_t tick = 0; tick <= minute_ticks_end && !queue.stopped && !queue.oom; tick += EVENT_TICKS_PER_MINUTE) {
        if (tick > 0) {
            if (batch_active) {
                physics_verlet_batch_step(EVENT_STEP_SECONDS, tick - EVENT_TICKS_PER_MINUTE,
                    EVENT_TICKS_PER_MINUTE, false);
                physics_verlet_batch_sync_positions(sys.bodies, sys.body_count);
            } else {
                for (uint64_t s = 0; s < EVENT_TICKS_PER_MINUTE; ++s) {
                    physics_step_from_accelerations(sys.bodies, sys.body_count, EVENT_STEP_SECONDS);
                }
            }
            sys.elapsed_seconds = (double)tick * EVENT_STEP_SECONDS;
            for (size_t i = 0; i < sys.body_count; ++i) {
                Vec3d p = sys.bodies[i].position_m;
                if (!isfinite(p.x + p.y + p.z)) {
                    ok = false;
                    break;
                }
            }
            if (!ok) break;
        }

        const double t = sys.elapsed_seconds;
        Vec3d earth_to_sun = vec3d_sub(sys.bodies[sun].position_m, sys.bodies[earth].position_m);
        double d_earth_sun = vec3d_length(earth_to_sun);
        SolarSkyGeometry moon_geo = {0}, venus_geo = {0}, jup_geo = {0};
        if (!sky_geometry_with_sun(&sys, (size_t)moon, (size_t)earth, (size_t)sun, earth_to_sun, d_earth_sun, false, &moon_geo) ||
            !sky_geometry_with_sun(&sys, (size_t)venus, (size_t)earth, (size_t)sun, earth_to_sun, d_earth_sun, false, &venus_geo) ||
            !sky_geometry_with_sun(&sys, (size_t)jupiter, (size_t)earth, (size_t)sun, earth_to_sun, d_earth_sun, false, &jup_geo)) {
            ok = false;
            break;
        }

        if (have_prev_minute) {
            /* Moon quarter (50% lit) and crescent (28% lit) terminator relief. */
            double m_prev = moon_prev.illuminated_fraction;
            double m_curr = moon_geo.illuminated_fraction;
            if ((m_prev < 0.50 && m_curr >= 0.50) || (m_prev > 0.50 && m_curr <= 0.50)) {
                SolarEvent ev = make_base_event(SOLAR_EVENT_LUNAR_QUARTER, t, &sys.bodies[moon], NULL, 1.0, &moon_geo, m_curr);
                snprintf(ev.summary, sizeof(ev.summary), "%s quarter Moon: %.0f%% lit, %.1f deg from Sun, disc %.1f arcsec",
                    m_curr >= m_prev ? "Waxing" : "Waning", m_curr * 100.0, ev.elongation_deg, ev.angular_diameter_arcsec);
                if (!queue_push(&queue, &ev)) break;
            }
            if ((m_prev < 0.28 && m_curr >= 0.28) || (m_prev > 0.28 && m_curr <= 0.28)) {
                SolarEvent ev = make_base_event(SOLAR_EVENT_LUNAR_CRESCENT, t, &sys.bodies[moon], NULL, 1.0, &moon_geo, m_curr);
                snprintf(ev.summary, sizeof(ev.summary), "%s crescent Moon: %.0f%% lit, %.1f deg from Sun, disc %.1f arcsec",
                    m_curr >= m_prev ? "Waxing" : "Waning", m_curr * 100.0, ev.elongation_deg, ev.angular_diameter_arcsec);
                if (!queue_push(&queue, &ev)) break;
            }

            /* Venus sharp crescent (~15% lit) clear of solar glare. */
            double v_prev = venus_prev.illuminated_fraction;
            double v_curr = venus_geo.illuminated_fraction;
            if (((v_prev > 0.15 && v_curr <= 0.15) || (v_prev < 0.15 && v_curr >= 0.15)) && venus_geo.elongation_deg >= 18.0) {
                SolarEvent ev = make_base_event(SOLAR_EVENT_VENUS_CRESCENT, t, &sys.bodies[venus], NULL, 0.03, &venus_geo, v_curr);
                snprintf(ev.summary, sizeof(ev.summary), "%s Venus crescent: %.0f%% lit, %.1f deg from Sun, disc %.1f arcsec",
                    v_curr <= v_prev ? "Evening" : "Morning", v_curr * 100.0, ev.elongation_deg, ev.angular_diameter_arcsec);
                if (!queue_push(&queue, &ev)) break;
            }
        }
        moon_prev = moon_geo;
        venus_prev = venus_geo;
        have_prev_minute = true;

        /* Galilean moon shadow transits across Jupiter's Earth-facing sunlit disc. */
        const bool jup_observable = jup_geo.elongation_deg >= 30.0;
        for (size_t k = 0; k < 4; ++k) {
            double miss_ratio = 0.0, obs_cos = 0.0;
            bool active = false;
            if (jup_observable && solar_event_umbra_transit(&sys.bodies[jupiter], &sys.bodies[galilean[k]],
                    &sys.bodies[sun], &sys.bodies[earth], &miss_ratio, &obs_cos)) {
                active = miss_ratio <= 0.85 && obs_cos >= 0.20;
            }
            WindowExtremum *win = &transit_windows[k];
            if (active) {
                if (!win->active || miss_ratio < win->best_score) {
                    win->active = true;
                    win->best_score = miss_ratio;
                    win->best_event = make_base_event(SOLAR_EVENT_SHADOW_TRANSIT, t, &sys.bodies[jupiter],
                        &sys.bodies[galilean[k]], 0.035, &jup_geo, miss_ratio);
                    snprintf(win->best_event.summary, sizeof(win->best_event.summary),
                        "%s shadow transit on Jupiter: miss %.2f R_J, %.1f deg from Sun, disc %.1f arcsec",
                        sys.bodies[galilean[k]].name, miss_ratio, jup_geo.elongation_deg, win->best_event.angular_diameter_arcsec);
                }
            } else if (win->active) {
                win->active = false;
                if (!queue_push(&queue, &win->best_event)) break;
            }
        }
        if (queue.stopped || queue.oom) break;

        /* Umbral lunar eclipses (Moon entering Earth's umbral cone).
         * Total immersion occurs when miss <= umbra_radius - R_Moon (umbral
         * magnitude >= 1.0); partial umbral contact when miss < umbra_radius + R_Moon.
         * Earth's umbra spans < 1.5 deg from the anti-solar axis, so gating on
         * elongation >= 170 deg skips ~94% of minutes with an 8.5 deg margin. */
        {
            double miss = 0.0, umbra_radius = 0.0, obs_cos = 0.0;
            bool hit = moon_geo.elongation_deg >= 170.0 && umbra_cone_geometry(&sys.bodies[moon], &sys.bodies[earth],
                &sys.bodies[sun], &sys.bodies[earth], &miss, &umbra_radius, &obs_cos);
            const double moon_r = sys.bodies[moon].radius_m;
            bool active = hit && miss < umbra_radius + moon_r;
            if (active) {
                double miss_ratio = miss / moon_r;
                if (!eclipse_window.active || miss_ratio < eclipse_window.best_score) {
                    double umbral_mag = (umbra_radius + moon_r - miss) / (2.0 * moon_r);
                    bool is_total = miss <= umbra_radius - moon_r;
                    eclipse_window.active = true;
                    eclipse_window.best_score = miss_ratio;
                    eclipse_window.best_event = make_base_event(SOLAR_EVENT_LUNAR_ECLIPSE, t, &sys.bodies[moon],
                        &sys.bodies[earth], 1.0, &moon_geo, miss_ratio);
                    snprintf(eclipse_window.best_event.summary, sizeof(eclipse_window.best_event.summary),
                        "%s lunar eclipse: mag %.2f, umbra miss %.2f R_Moon, %.1f deg from Sun, disc %.1f arcsec",
                        is_total ? "Total" : "Partial", umbral_mag, miss_ratio,
                        moon_geo.elongation_deg, eclipse_window.best_event.angular_diameter_arcsec);
                }
            } else if (eclipse_window.active) {
                eclipse_window.active = false;
                if (!queue_push(&queue, &eclipse_window.best_event)) break;
            }
        }
        if (queue.stopped || queue.oom) break;

        /* Planetary oppositions and close planetary conjunctions sampled every 15 min. */
        if (tick % EVENT_TICKS_PER_QUARTER_HOUR == 0) {
            SolarSkyGeometry opp_geo[5] = {0};
            for (size_t p = 0; p < 5; ++p) {
                const int idx = opp_planets[p];
                if (idx == jupiter) {
                    opp_geo[p] = jup_geo;
                } else if (!sky_geometry_with_sun(&sys, (size_t)idx, (size_t)earth, (size_t)sun, earth_to_sun, d_earth_sun, false, &opp_geo[p])) {
                    ok = false;
                    break;
                }
                const SolarSkyGeometry geo = opp_geo[p];
                WindowExtremum *win = &opp_windows[p];
                if (geo.elongation_deg >= 155.0) {
                    if (!win->active || geo.elongation_deg > win->best_score) {
                        win->active = true;
                        win->best_score = geo.elongation_deg;
                        double metric = geo.elongation_deg;
                        if (idx == saturn) {
                            Vec3d to_earth = vec3d_scale(vec3d_sub(sys.bodies[earth].position_m, sys.bodies[saturn].position_m),
                                1.0 / geo.distance_m);
                            double sin_b = clamp_unit(vec3d_dot(to_earth, sys.bodies[saturn].pole));
                            metric = fabs(asin(sin_b) * degrees);
                        }
                        win->best_event = make_base_event(SOLAR_EVENT_OPPOSITION, t, &sys.bodies[idx],
                            NULL, opp_fovs[p], &geo, metric);
                        if (idx == saturn) {
                            snprintf(win->best_event.summary, sizeof(win->best_event.summary),
                                "Saturn opposition: %.1f deg from Sun, rings tilted %.1f deg, disc %.1f arcsec",
                                geo.elongation_deg, metric, win->best_event.angular_diameter_arcsec);
                        } else {
                            snprintf(win->best_event.summary, sizeof(win->best_event.summary),
                                "%s opposition: %.1f deg from Sun, %.0f%% lit, disc %.1f arcsec",
                                sys.bodies[idx].name, geo.elongation_deg, geo.illuminated_fraction * 100.0,
                                win->best_event.angular_diameter_arcsec);
                        }
                    }
                } else if (win->active) {
                    win->active = false;
                    if (win->best_score >= 165.0 && !queue_push(&queue, &win->best_event)) break;
                }
            }
            if (!ok || queue.stopped || queue.oom) break;

            /* Reuse Venus, Jupiter, Saturn, Mars geometries already computed this step. */
            SolarSkyGeometry conj_geo[5];
            conj_geo[0] = venus_geo;
            conj_geo[1] = jup_geo;
            conj_geo[2] = opp_geo[2]; /* saturn */
            conj_geo[3] = opp_geo[0]; /* mars */
            if (!sky_geometry_with_sun(&sys, (size_t)mercury, (size_t)earth, (size_t)sun, earth_to_sun, d_earth_sun, false, &conj_geo[4])) {
                ok = false;
                break;
            }
            Vec3d conj_dir[5];
            for (size_t i = 0; i < 5; ++i) {
                const int idx = conj_planets[i];
                Vec3d v = vec3d_sub(sys.bodies[idx].position_m, sys.bodies[earth].position_m);
                conj_dir[i] = vec3d_scale(v, 1.0 / conj_geo[i].distance_m);
            }
            size_t pair_index = 0;
            for (size_t i = 0; i < 5; ++i) {
                for (size_t j = i + 1; j < 5; ++j, ++pair_index) {
                    double sep_deg = acos(clamp_unit(vec3d_dot(conj_dir[i], conj_dir[j]))) * degrees;
                    double min_elong = fmin(conj_geo[i].elongation_deg, conj_geo[j].elongation_deg);
                    WindowExtremum *win = &conj_windows[pair_index];
                    if (sep_deg <= 3.0 && min_elong >= 12.0) {
                        if (win->wait_for_descent) {
                            /* After emitting a local minimum, wait until the
                             * pair genuinely closes again (triple conjunction). */
                            if (sep_deg < win->prev_score) {
                                win->wait_for_descent = false;
                            } else {
                                win->prev_score = sep_deg;
                                continue;
                            }
                        }
                        if (!win->active || sep_deg < win->best_score) {
                            win->active = true;
                            win->best_score = sep_deg;
                            double fov = fmin(10.0, fmax(1.0, ceil(sep_deg * 3.0 * 10.0) / 10.0));
                            win->best_event = make_base_event(SOLAR_EVENT_CONJUNCTION, t,
                                &sys.bodies[conj_planets[i]], &sys.bodies[conj_planets[j]],
                                fov, &conj_geo[i], sep_deg);
                            snprintf(win->best_event.summary, sizeof(win->best_event.summary),
                                "%s-%s conjunction: %.2f deg separation, %.1f deg from Sun",
                                sys.bodies[conj_planets[i]].name, sys.bodies[conj_planets[j]].name,
                                sep_deg, conj_geo[i].elongation_deg);
                        } else if (sep_deg >= win->best_score + EVENT_CONJUNCTION_HYSTERESIS_DEG) {
                            /* Clear local minimum passed: emit promptly instead
                             * of holding the pending queue open for months. */
                            win->active = false;
                            win->wait_for_descent = true;
                            if (win->best_score <= 2.5 && !queue_push(&queue, &win->best_event)) break;
                        }
                        win->prev_score = sep_deg;
                    } else {
                        win->wait_for_descent = false;
                        if (win->active) {
                            win->active = false;
                            if (win->best_score <= 2.5 && !queue_push(&queue, &win->best_event)) break;
                        }
                    }
                }
                if (queue.stopped || queue.oom) break;
            }
            if (queue.stopped || queue.oom) break;
        }

        /* No open window can ever emit an event earlier than its current best
         * extremum timestamp, so flush everything strictly before oldest_open. */
        double oldest_open = t;
        for (size_t k = 0; k < 4; ++k)
            if (transit_windows[k].active && transit_windows[k].best_event.elapsed_seconds < oldest_open)
                oldest_open = transit_windows[k].best_event.elapsed_seconds;
        if (eclipse_window.active && eclipse_window.best_event.elapsed_seconds < oldest_open)
            oldest_open = eclipse_window.best_event.elapsed_seconds;
        for (size_t k = 0; k < 5; ++k)
            if (opp_windows[k].active && opp_windows[k].best_event.elapsed_seconds < oldest_open)
                oldest_open = opp_windows[k].best_event.elapsed_seconds;
        for (size_t k = 0; k < 10; ++k)
            if (conj_windows[k].active && conj_windows[k].best_event.elapsed_seconds < oldest_open)
                oldest_open = conj_windows[k].best_event.elapsed_seconds;
        if (!queue_flush_before(&queue, oldest_open)) break;
    }

    if (ok && !queue.stopped && !queue.oom && total_ticks > minute_ticks_end) {
        uint64_t rem_ticks = total_ticks - minute_ticks_end;
        if (batch_active) {
            physics_verlet_batch_step(EVENT_STEP_SECONDS, minute_ticks_end, (size_t)rem_ticks, false);
        } else {
            for (uint64_t s = 0; s < rem_ticks; ++s) {
                physics_step_from_accelerations(sys.bodies, sys.body_count, EVENT_STEP_SECONDS);
            }
        }
        sys.elapsed_seconds = (double)total_ticks * EVENT_STEP_SECONDS;
    }
    if (batch_active) {
        physics_verlet_batch_end(sys.bodies, sys.body_count);
    }
    if (ok && !queue.stopped && !queue.oom) {
        for (size_t i = 0; i < sys.body_count; ++i) {
            Vec3d p = sys.bodies[i].position_m;
            Vec3d v = sys.bodies[i].velocity_mps;
            if (!isfinite(p.x + p.y + p.z) || !isfinite(v.x + v.y + v.z)) {
                ok = false;
                break;
            }
        }
    }

    /* Emit any open window whose clear extremum passed before scan end. */
    if (ok && !queue.stopped && !queue.oom) {
        for (size_t k = 0; k < 4; ++k) {
            if (transit_windows[k].active &&
                transit_windows[k].best_event.elapsed_seconds < sys.elapsed_seconds) {
                (void)queue_push(&queue, &transit_windows[k].best_event);
            }
        }
        if (eclipse_window.active &&
            eclipse_window.best_event.elapsed_seconds < sys.elapsed_seconds) {
            (void)queue_push(&queue, &eclipse_window.best_event);
        }
        const double end_cutoff = sys.elapsed_seconds - 12.0 * 3600.0;
        for (size_t p = 0; p < 5; ++p) {
            if (opp_windows[p].active && opp_windows[p].best_score >= 165.0 &&
                opp_windows[p].best_event.elapsed_seconds < end_cutoff) {
                (void)queue_push(&queue, &opp_windows[p].best_event);
            }
        }
        for (size_t c = 0; c < 10; ++c) {
            if (conj_windows[c].active && conj_windows[c].best_score <= 2.5 &&
                conj_windows[c].best_event.elapsed_seconds < end_cutoff) {
                (void)queue_push(&queue, &conj_windows[c].best_event);
            }
        }
        if (!queue.oom) (void)queue_flush_before(&queue, sys.elapsed_seconds + 1.0);
    }

    bool succeeded = ok && !queue.oom;
    queue_destroy(&queue);
    return succeeded;
}

typedef struct EventCollector {
    SolarEvent *out;
    size_t capacity;
    size_t count;
} EventCollector;

static bool collect_event_callback(const SolarEvent *event, void *user_data)
{
    EventCollector *collector = (EventCollector *)user_data;
    if (collector->count >= collector->capacity) return false;
    collector->out[collector->count++] = *event;
    return collector->count < collector->capacity;
}

bool solar_events_collect(double days, SolarEvent *out, size_t capacity, size_t *out_count)
{
    if (!out || capacity == 0 || !out_count) return false;
    *out_count = 0;
    EventCollector collector = {.out = out, .capacity = capacity, .count = 0};
    if (!solar_events_scan(days, collect_event_callback, &collector)) return false;
    *out_count = collector.count;
    return true;
}
