#include "renderer.h"

#include <math.h>
#include <stdlib.h>
#include <string.h>

#include <rlgl.h>

#include "../sim/constants.h"
#include "render_scale.h"

#define SOLAR_ILLUSTRATIVE_SATELLITE_GAP_UNITS 0.03
#define SOLAR_ILLUSTRATIVE_SMALL_MOON_RADIUS 0.012f

/* Backing pixels per CSS pixel (HiDPI, SPEC A114). Detail budgets, size
 * thresholds and 2D marks are designed in CSS pixels: budgets divide the
 * viewport by this scale, drawn text and marks multiply by it. */
static float pixel_scale = 1.0f;
/* View from Earth (A143): the body the camera sits inside. It is not drawn,
 * labelled, picked or counted as an occluder; -1 when there is none. */
static int observer_body = -1;

void renderer_set_observer(int index)
{
    observer_body = index;
}

void renderer_set_pixel_scale(float scale)
{
    pixel_scale = scale >= 1.0f && scale <= 4.0f ? scale : 1.0f;
}

/* Viewport height in CSS pixels, for every pixel-based budget. */
static double css_viewport_height(void)
{
    return (double)GetRenderHeight() / pixel_scale;
}

static double render_aspect(void)
{
    int height = GetRenderHeight();
    if (height <= 0) return 1.0;
    int width = GetRenderWidth();
    return width > 0 ? (double)width / (double)height : 1.0;
}

Vector3 renderer_relative_vector(Vec3d position, Vec3d origin)
{
    Vec3d vector = vec3d_sub(position, origin);
    return (Vector3){
        (float)vector.x,
        (float)vector.y,
        (float)vector.z,
    };
}

static float body_radius_raw(const Body *body, RenderScaleMode mode)
{
    /* Unknown radii use an explicitly nonphysical wire marker in either view. */
    if (body->radius_quality == PHYSICAL_UNKNOWN) return SOLAR_ILLUSTRATIVE_SMALL_MOON_RADIUS;
    float scaled_radius = meters_to_render_units(body->radius_m);
    if (mode == RENDER_SCALE_REAL) {
        return scaled_radius;
    }

    if (body->kind == BODY_KIND_STAR) {
        return scaled_radius < SOLAR_MIN_VISIBLE_BODY_RADIUS ? SOLAR_MIN_VISIBLE_BODY_RADIUS : scaled_radius;
    }

    if (body->kind == BODY_KIND_MOON) {
        /* Moons remain visible but smaller than planets; this is a visual
         * compromise only, while RENDER_SCALE_REAL keeps physical radii. */
        float moon_radius = SOLAR_ILLUSTRATIVE_PLANET_RADIUS * (float)(body->radius_m / SOLAR_EARTH_RADIUS_M);
        return moon_radius < SOLAR_ILLUSTRATIVE_SMALL_MOON_RADIUS ? SOLAR_ILLUSTRATIVE_SMALL_MOON_RADIUS : moon_radius;
    }

    if (body->kind == BODY_KIND_ASTEROID) {
        return SOLAR_ILLUSTRATIVE_ASTEROID_RADIUS;
    }

    if (body->kind == BODY_KIND_DWARF_PLANET) {
        /* Between an asteroid marker and a planet: Pluto (0.19 Earth radii)
         * reads as smaller than any planet but larger than Vesta. */
        float dwarf_radius = SOLAR_ILLUSTRATIVE_PLANET_RADIUS * (float)(body->radius_m / SOLAR_EARTH_RADIUS_M);
        return dwarf_radius < SOLAR_ILLUSTRATIVE_ASTEROID_RADIUS * 1.5f ? SOLAR_ILLUSTRATIVE_ASTEROID_RADIUS * 1.5f : dwarf_radius;
    }

    return SOLAR_ILLUSTRATIVE_PLANET_RADIUS;
}

/* Outer edge of a planet's drawn rings in metres, or 0 for no rings. */
static double ring_outer_radius_m(BodyId id)
{
    if (id == BODY_ID_SATURN) return SOLAR_SATURN_RING_OUTER_RADIUS_M;
    const RenderRingSystem *system = render_ring_system(id);
    return system ? system->extent_m : 0;
}

static float visual_radius_from(const Body *body, RenderScaleMode mode, float body_radius);

float renderer_body_visual_radius(const Body *body, RenderScaleMode mode)
{
    return visual_radius_from(body, mode, renderer_body_radius(body, mode));
}

static float visual_radius_raw(const Body *body, RenderScaleMode mode)
{
    return visual_radius_from(body, mode, body_radius_raw(body, mode));
}

static float visual_radius_from(const Body *body, RenderScaleMode mode, float body_radius)
{
    (void)mode;
    double rings = ring_outer_radius_m(body->id);
    if (rings <= 0 || !(body->radius_m > 0.0)) return body_radius;
    /* The rings scale with the drawn planet, so they follow a scale morph;
     * in real scale this is exactly their physical outer radius. */
    return body_radius * (float)(rings / body->radius_m);
}

/* How far from its parent's centre a satellite must be drawn so the two
 * drawn spheres (plus a gap) do not touch. A moon that really orbits outside
 * Saturn's rings also clears the drawn rings, so the enlarged ring plane never
 * slices through it (SPEC A115); ring-gap moons such as Pan keep the planet's
 * radius. `true_distance` is the undisplaced distance in render units. */
static double satellite_clearance(const Body *body, const Body *parent, double true_distance, RenderScaleMode mode)
{
    double parent_extent = body_radius_raw(parent, mode);
    /* The ring edge the moon really lies beyond: all drawn rings, or (for a
     * moon inside Jupiter's gossamer rings, made of its own dust) the main
     * rings that set the framing extent. */
    double rings = ring_outer_radius_m(parent->id);
    const RenderRingSystem *table = render_ring_system(parent->id);
    double drawn_outer = table ? table->outer_m : rings;
    if (drawn_outer > 0 && parent->radius_m > 0.0 && true_distance > meters_to_render_units(drawn_outer * RENDER_RING_CLEARANCE_MARGIN))
        parent_extent = body_radius_raw(parent, mode) * drawn_outer / parent->radius_m;
    else if (rings > 0 && true_distance > meters_to_render_units(rings))
        parent_extent = visual_radius_raw(parent, mode);
    return parent_extent + body_radius_raw(body, mode) + SOLAR_ILLUSTRATIVE_SATELLITE_GAP_UNITS;
}

static Vec3d visible_satellite_position(const Body *body, const Body *parent, Vec3d position, Vec3d parent_position, RenderScaleMode mode)
{
    Vec3d relative_position = vec3d_sub(position, parent_position);
    double current_distance = vec3d_length(relative_position);
    if (current_distance <= 0.0) {
        return position;
    }

    double required_distance = satellite_clearance(body, parent, current_distance, mode);

    if (body->id == BODY_ID_MOON) {
        Vec3d expanded = vec3d_scale(relative_position, SOLAR_ILLUSTRATIVE_MOON_DISTANCE_FACTOR);
        if (vec3d_length(expanded) > required_distance) {
            return vec3d_add(parent_position, expanded);
        }
    }

    /* Push every moon out by the clearance rather than onto it (A135):
     * clamping put all moons inside the enlarged planet on one shell, so
     * Europa could be drawn inside Io. Adding the clearance keeps their order
     * and their true spacing; for distant moons it is a small offset. */
    /* A compact system the enlarged planet dwarfs spreads its moons further
     * (A155), still in order. */
    double spread = render_moon_spread_factor(parent->id);
    return vec3d_add(parent_position, vec3d_scale(relative_position, (current_distance * spread + required_distance) / current_distance));
}

/* Fast parent lookup with a 1-entry cache: in moon family scenes hundreds of
 * consecutive moons share one parent, turning O(N^2) scans into O(N). */
static int resolve_parent_hint(const SolarSystem *system, size_t index, BodyId *last_id, int *last_index)
{
    BodyId pid = system->bodies[index].parent_id;
    if (pid == BODY_ID_NONE) return -1;
    if (*last_index >= 0 && (size_t)*last_index < system->body_count && pid == *last_id
        && system->bodies[*last_index].id == pid)
        return *last_index;
    int found = solar_system_parent_index(system, index);
    if (found >= 0) {
        *last_id = pid;
        *last_index = found;
    }
    return found;
}

static Vec3d body_position_raw_with_parent(const SolarSystem *system, size_t body_index, RenderScaleMode mode, int parent_index)
{
    if (system->body_count == 0 || body_index >= system->body_count) {
        return vec3d_zero();
    }

    const Body *body = &system->bodies[body_index];
    Vec3d position = meters_vec_to_render_vec3d(body->position_m);
    if (mode == RENDER_SCALE_REAL || parent_index < 0) {
        return position;
    }

    const Body *parent = &system->bodies[parent_index];
    if (body->kind != BODY_KIND_MOON && parent->kind == BODY_KIND_STAR) return position;
    Vec3d parent_position = meters_vec_to_render_vec3d(parent->position_m);
    return visible_satellite_position(body, parent, position, parent_position, mode);
}

static Vec3d body_position_raw(const SolarSystem *system, size_t body_index, RenderScaleMode mode)
{
    if (system->body_count == 0 || body_index >= system->body_count) {
        return vec3d_zero();
    }
    int parent_index = mode == RENDER_SCALE_REAL ? -1 : solar_system_parent_index(system, body_index);
    return body_position_raw_with_parent(system, body_index, mode, parent_index);
}

/* Trail sample position with the parent already resolved (-1 = none). */
static inline Vec3d trail_point_raw(const SolarSystem *system, const BodyTrails *trails, size_t body_index,
    size_t point_index, RenderScaleMode mode, int parent_index)
{
    if (system->body_count == 0 || body_index >= system->body_count || body_index >= SOLAR_SYSTEM_BODY_CAPACITY) {
        return vec3d_zero();
    }

    Vec3d position = meters_vec_to_render_vec3d(body_trails_point_at(trails, body_index, point_index));
    const Body *body = &system->bodies[body_index];
    if (mode == RENDER_SCALE_REAL) {
        return position;
    }

    if (parent_index < 0 || point_index >= body_trails_point_count(trails, (size_t)parent_index)) {
        return position;
    }

    const Body *parent = &system->bodies[parent_index];
    if (body->kind != BODY_KIND_MOON && parent->kind == BODY_KIND_STAR) return position;
    Vec3d parent_position = meters_vec_to_render_vec3d(body_trails_point_at(trails, (size_t)parent_index, point_index));
    return visible_satellite_position(body, parent, position, parent_position, mode);
}

/* Scale morph (SPEC A125). While the view switches scale, sizes and places
 * asked for in the new mode blend from the old mode's (`progress` 0 -> 1,
 * eased by the caller): radii in log space, since the two scales differ by
 * factors up to thousands, positions linearly. Presentation only; outside a
 * morph (progress 1) every mode draws exactly as before. */
static RenderScaleMode morph_from = RENDER_SCALE_ILLUSTRATIVE;
static float morph_progress = 1.0f;

void renderer_set_scale_morph(RenderScaleMode from, float progress)
{
    morph_from = from;
    morph_progress = progress < 0 ? 0 : progress > 1 ? 1 : progress;
}

static inline bool morphing(RenderScaleMode mode)
{
    return morph_progress < 1.0f && mode != morph_from;
}

static Vec3d blend_place(Vec3d from, Vec3d to)
{
    return vec3d_add(from, vec3d_scale(vec3d_sub(to, from), morph_progress));
}

float renderer_body_radius(const Body *body, RenderScaleMode mode)
{
    float to = body_radius_raw(body, mode);
    if (!morphing(mode)) return to;
    float from = body_radius_raw(body, morph_from);
    if (morph_progress <= 0.0f) return from;
    return from > 0 && to > 0 ? expf(logf(from) + (logf(to) - logf(from)) * morph_progress) : to;
}

static Vec3d body_position_with_parent(const SolarSystem *system, size_t body_index, RenderScaleMode mode, int parent_index)
{
    Vec3d to = body_position_raw_with_parent(system, body_index, mode, parent_index);
    if (!morphing(mode)) return to;
    Vec3d from = body_position_raw_with_parent(system, body_index, morph_from, parent_index);
    return morph_progress <= 0.0f ? from : blend_place(from, to);
}

Vec3d renderer_body_position(const SolarSystem *system, size_t body_index, RenderScaleMode mode)
{
    if (system->body_count == 0 || body_index >= system->body_count) return vec3d_zero();
    int parent_index = mode == RENDER_SCALE_REAL && !morphing(mode) ? -1 : solar_system_parent_index(system, body_index);
    return body_position_with_parent(system, body_index, mode, parent_index);
}

static inline Vec3d trail_point_with_parent(const SolarSystem *system, const BodyTrails *trails, size_t body_index,
    size_t point_index, RenderScaleMode mode, int parent_index)
{
    /* Hot path (every trail sample, every frame): no morph, original code. */
    if (!morphing(mode)) return trail_point_raw(system, trails, body_index, point_index, mode, parent_index);
    Vec3d to = trail_point_raw(system, trails, body_index, point_index, mode, parent_index);
    Vec3d from = trail_point_raw(system, trails, body_index, point_index, morph_from, parent_index);
    return morph_progress <= 0.0f ? from : blend_place(from, to);
}

Vec3d renderer_trail_point_position(const SolarSystem *system, const BodyTrails *trails, size_t body_index, size_t point_index, RenderScaleMode mode)
{
    int parent = body_index < system->body_count ? solar_system_parent_index(system, body_index) : -1;
    return trail_point_with_parent(system, trails, body_index, point_index, mode, parent);
}

/* Heaviest child of `parent_index` (lowest index breaks ties), or if
 * `parent_index` has no children, heaviest other body; -1 when none exists. */
static int corotating_reference_index(const SolarSystem *system, int parent_index)
{
    if (!system || parent_index < 0 || (size_t)parent_index >= system->body_count) return -1;
    int best = -1;
    double best_mass = -1.0;
    for (size_t j = 0; j < system->body_count && j < SOLAR_SYSTEM_BODY_CAPACITY; ++j) {
        if ((int)j == parent_index || solar_system_parent_index(system, j) != parent_index) continue;
        double mass = system->bodies[j].mass_kg;
        if (best < 0 || mass > best_mass) {
            best = (int)j;
            best_mass = mass;
        }
    }
    if (best >= 0) return best;
    for (size_t j = 0; j < system->body_count && j < SOLAR_SYSTEM_BODY_CAPACITY; ++j) {
        if ((int)j == parent_index) continue;
        double mass = system->bodies[j].mass_kg;
        if (best < 0 || mass > best_mass) {
            best = (int)j;
            best_mass = mass;
        }
    }
    return best;
}

/* Shared parent-relative / co-rotating trail transform so cached and uncached
 * paths perform identical operations and remain bit-identical. */
static Vec3d trail_point_transform(const SolarSystem *system, const BodyTrails *trails, Vec3d position,
    size_t point_index, RenderScaleMode mode, RenderTrailFrame frame, int parent, int parent_parent,
    Vec3d p_now, int ref, int ref_parent, Vec3d r_now)
{
    if (frame == RENDER_TRAILS_ABSOLUTE || parent < 0) return position;
    bool parent_fixed = system->bodies[parent].fixed;
    if (frame == RENDER_TRAILS_COROTATING && ref >= 0
        && point_index < body_trails_point_count(trails, (size_t)ref)
        && (parent_fixed || point_index < body_trails_point_count(trails, (size_t)parent))) {
        Vec3d p_then = parent_fixed ? p_now
            : trail_point_with_parent(system, trails, (size_t)parent, point_index, mode, parent_parent);
        Vec3d r_then = trail_point_with_parent(system, trails, (size_t)ref, point_index, mode, ref_parent);
        Vec3d d_then = vec3d_sub(r_then, p_then);
        Vec3d d_now = vec3d_sub(r_now, p_now);
        double len_then = hypot(d_then.x, d_then.z);
        double len_now = hypot(d_now.x, d_now.z);
        if (len_then > 0.0 && len_now > 0.0) {
            /* Exact trig-free XZ rotation mapping parent->ref(then) to
             * parent->ref(now); presentation only, never written to SI state. */
            double ux0 = d_then.x / len_then, uz0 = d_then.z / len_then;
            double ux1 = d_now.x / len_now, uz1 = d_now.z / len_now;
            double cos_a = ux1 * ux0 + uz1 * uz0;
            double sin_a = uz1 * ux0 - ux1 * uz0;
            Vec3d rel = vec3d_sub(position, p_then);
            Vec3d rotated = {cos_a * rel.x - sin_a * rel.z, rel.y, sin_a * rel.x + cos_a * rel.z};
            return vec3d_add(p_now, rotated);
        }
    }
    if (parent_fixed) return position;
    /* Historical parent and child samples share times. Translate the old pair
     * to today's parent location to expose the relative orbit, never its SI state. */
    Vec3d p_then = trail_point_with_parent(system, trails, (size_t)parent, point_index, mode, parent_parent);
    return vec3d_add(vec3d_sub(position, p_then), p_now);
}

/* Resolve parent indices, drawn positions, and co-rotating references in O(N)
 * instead of calling corotating_reference_index per body (O(N^3) on 300-body
 * Saturn). Tie-breaking (lowest index wins) and childless-parent fallback match
 * corotating_reference_index identically. */
void renderer_frame_cache_build(RenderFrameCache *cache, const SolarSystem *system, RenderScaleMode mode)
{
    size_t count = system->body_count < SOLAR_SYSTEM_BODY_CAPACITY ? system->body_count : SOLAR_SYSTEM_BODY_CAPACITY;
    int heaviest_child[SOLAR_SYSTEM_BODY_CAPACITY];
    double heaviest_child_mass[SOLAR_SYSTEM_BODY_CAPACITY];
    int heaviest_body = -1, second_heaviest_body = -1;
    double heaviest_mass = -1.0, second_heaviest_mass = -1.0;

    BodyId last_pid = BODY_ID_NONE;
    int last_pidx = -1;
    for (size_t i = 0; i < count; ++i) {
        cache->parent[i] = resolve_parent_hint(system, i, &last_pid, &last_pidx);
        cache->position[i] = body_position_with_parent(system, i, mode, cache->parent[i]);
        heaviest_child[i] = -1;
        heaviest_child_mass[i] = -1.0;
        double m = system->bodies[i].mass_kg;
        if (heaviest_body < 0 || m > heaviest_mass) {
            second_heaviest_body = heaviest_body;
            second_heaviest_mass = heaviest_mass;
            heaviest_body = (int)i;
            heaviest_mass = m;
        } else if (second_heaviest_body < 0 || m > second_heaviest_mass) {
            second_heaviest_body = (int)i;
            second_heaviest_mass = m;
        }
    }
    for (size_t i = 0; i < count; ++i) {
        int p = cache->parent[i];
        if (p >= 0 && (size_t)p < count && (int)i != p) {
            double m = system->bodies[i].mass_kg;
            if (heaviest_child[p] < 0 || m > heaviest_child_mass[p]) {
                heaviest_child[p] = (int)i;
                heaviest_child_mass[p] = m;
            }
        }
    }
    for (size_t i = 0; i < count; ++i) {
        int p = cache->parent[i];
        if (p < 0 || (size_t)p >= count) {
            cache->corot_ref[i] = -1;
        } else if (heaviest_child[p] >= 0) {
            cache->corot_ref[i] = heaviest_child[p];
        } else {
            cache->corot_ref[i] = (p == heaviest_body) ? second_heaviest_body : heaviest_body;
        }
    }
}

Vec3d renderer_trail_point_cached(const RenderFrameCache *cache, const SolarSystem *system, const BodyTrails *trails,
    size_t body_index, size_t point_index, RenderScaleMode mode, RenderTrailFrame frame)
{
    if (body_index >= system->body_count || body_index >= SOLAR_SYSTEM_BODY_CAPACITY) return vec3d_zero();
    int parent = cache->parent[body_index];
    Vec3d position = trail_point_with_parent(system, trails, body_index, point_index, mode, parent);
    if (frame == RENDER_TRAILS_ABSOLUTE || parent < 0) return position;
    int ref = frame == RENDER_TRAILS_COROTATING ? cache->corot_ref[body_index] : -1;
    return trail_point_transform(system, trails, position, point_index, mode, frame,
        parent, cache->parent[parent], cache->position[parent],
        ref, ref >= 0 ? cache->parent[ref] : -1, ref >= 0 ? cache->position[ref] : vec3d_zero());
}

RenderSystemFrame renderer_system_frame(const SolarSystem *system, size_t selected, RenderScaleMode mode)
{
    RenderSystemFrame frame = {.root_index = selected};
    int parent = solar_system_parent_index(system, selected);
    if (parent >= 0 && system->bodies[parent].kind != BODY_KIND_STAR) frame.root_index = (size_t)parent;
    const Body *root = &system->bodies[frame.root_index];
    Vec3d center = renderer_body_position(system, frame.root_index, mode);
    for (size_t i = 0; i < system->body_count; ++i) {
        if (root->parent_id == BODY_ID_NONE || i == frame.root_index || system->bodies[i].parent_id == root->id) {
            double extent = vec3d_length(vec3d_sub(renderer_body_position(system, i, mode), center))
                + renderer_body_visual_radius(&system->bodies[i], mode);
            frame.radius = fmax(frame.radius, extent);
        }
    }
    return frame;
}

Vec3d renderer_trail_point_in_frame(const SolarSystem *system, const BodyTrails *trails, size_t body_index,
    size_t point_index, RenderScaleMode mode, RenderTrailFrame frame)
{
    if (body_index >= system->body_count || body_index >= SOLAR_SYSTEM_BODY_CAPACITY) return vec3d_zero();
    int parent = solar_system_parent_index(system, body_index);
    Vec3d position = trail_point_with_parent(system, trails, body_index, point_index, mode, parent);
    if (frame == RENDER_TRAILS_ABSOLUTE || parent < 0) return position;
    int parent_parent = solar_system_parent_index(system, (size_t)parent);
    Vec3d p_now = renderer_body_position(system, (size_t)parent, mode);
    int ref = frame == RENDER_TRAILS_COROTATING ? corotating_reference_index(system, parent) : -1;
    int ref_parent = ref >= 0 ? solar_system_parent_index(system, (size_t)ref) : -1;
    Vec3d r_now = ref >= 0 ? renderer_body_position(system, (size_t)ref, mode) : vec3d_zero();
    return trail_point_transform(system, trails, position, point_index, mode, frame,
        parent, parent_parent, p_now, ref, ref_parent, r_now);
}

double renderer_radius_magnification(const Body *body, RenderScaleMode mode)
{
    return body->radius_quality == PHYSICAL_UNKNOWN || body->radius_m <= 0 ? 0
        : (double)body_radius_raw(body, mode) / meters_to_render_units(body->radius_m);
}

Vec3d renderer_vector_tip(const SolarSystem *system, size_t body_index, RenderScaleMode mode, bool acceleration)
{
    const Body *body = &system->bodies[body_index];
    Vec3d direction = acceleration ? body->acceleration_mps2 : body->velocity_mps;
    if (body->fixed) direction = vec3d_zero();
    int parent = solar_system_parent_index(system, body_index);
    if (parent >= 0 && !system->bodies[parent].fixed) direction = vec3d_sub(direction,
        acceleration ? system->bodies[parent].acceleration_mps2 : system->bodies[parent].velocity_mps);
    double length = vec3d_length(direction);
    Vec3d start = renderer_body_position(system, body_index, mode);
    return length > 0 ? vec3d_add(start, vec3d_scale(direction, 4.0 * renderer_body_radius(body, mode) / length)) : start;
}

void renderer_draw_vectors(const SolarSystem *system, size_t selected, RenderScaleMode mode, Vec3d origin)
{
    if (!system || selected >= system->body_count || (int)selected == observer_body) return;
    Vector3 start = renderer_relative_vector(renderer_body_position(system, selected, mode), origin);
    for (int acceleration = 0; acceleration < 2; ++acceleration) {
        Vector3 end = renderer_relative_vector(renderer_vector_tip(system, selected, mode, acceleration != 0), origin);
        Color color = acceleration ? ORANGE : GREEN;
        DrawLine3D(start, end, color);
        DrawSphere(end, renderer_body_radius(&system->bodies[selected], mode) * 0.15f, color);
    }
}

RenderSystemFrame renderer_body_frame(const SolarSystem *system, size_t selected, RenderScaleMode mode)
{
    return (RenderSystemFrame){selected, renderer_body_visual_radius(&system->bodies[selected], mode)};
}

Color renderer_body_color(const Body *body)
{
    switch ((int)body->id) {
        case BODY_ID_SUN:
            return GOLD;
        case BODY_ID_MERCURY:
            return GRAY;
        case BODY_ID_VENUS:
            return BEIGE;
        case BODY_ID_EARTH:
            return BLUE;
        case BODY_ID_MOON:
            return RAYWHITE;
        case BODY_ID_MARS:
            return ORANGE;
        case BODY_ID_PHOBOS:
            return BROWN;
        case BODY_ID_DEIMOS:
            /* Carbonaceous grey-brown (geometric albedo 0.068), matching Phobos. */
            return (Color){132, 120, 108, 255};
        case BODY_ID_VESTA:
            return LIGHTGRAY;
        case BODY_ID_JUPITER:
            return (Color){206, 164, 118, 255};
        case BODY_ID_SATURN:
            return (Color){218, 190, 130, 255};
        case BODY_ID_URANUS: return (Color){139, 211, 220, 255};
        case BODY_ID_NEPTUNE: return (Color){72, 113, 216, 255};
        case BODY_ID_IO: return (Color){230, 205, 94, 255};
        case BODY_ID_EUROPA: return (Color){205, 215, 223, 255};
        case BODY_ID_GANYMEDE: return (Color){164, 152, 129, 255};
        case BODY_ID_CALLISTO: return (Color){130, 145, 160, 255};
        /* Main-scene moons without texture maps keep honest flat colours:
         * Titan's orange haze, Mimas's bright water ice, Uranian moons scaled
         * by measured geometric albedo (Ariel 0.53 -> Umbriel 0.21). */
        case 601: return (Color){224, 226, 230, 255}; /* Mimas (albedo 0.96) */
        case BODY_ID_TITAN: return (Color){214, 168, 92, 255};
        case BODY_ID_ENCELADUS: return (Color){236, 242, 248, 255};
        case 701: return (Color){206, 204, 198, 255}; /* Ariel (albedo 0.53) */
        case 702: return (Color){128, 126, 124, 255}; /* Umbriel (albedo 0.21) */
        case 703: return (Color){172, 164, 156, 255}; /* Titania (albedo 0.27) */
        case 704: return (Color){158, 146, 140, 255}; /* Oberon (albedo 0.23) */
        case 705: return (Color){182, 180, 176, 255}; /* Miranda (albedo 0.32) */
        case BODY_ID_TRITON: return (Color){214, 196, 186, 255};
        case BODY_ID_PLUTO: return (Color){214, 186, 150, 255};
        case BODY_ID_CHARON: return (Color){168, 164, 160, 255};
        /* Main-scene dwarf planets without global textures keep honest
         * geometric-albedo-calibrated flat colours (V16). */
        case BODY_ID_CERES: return (Color){142, 140, 136, 255};
        case BODY_ID_ERIS: return (Color){232, 234, 238, 255};
        case BODY_ID_HAUMEA: return (Color){214, 218, 224, 255};
        case BODY_ID_MAKEMAKE: return (Color){206, 174, 152, 255};
        case BODY_ID_DIDYMOS: return (Color){150, 138, 124, 255};
        case BODY_ID_DIMORPHOS: return (Color){172, 160, 146, 255};
        /* Dark P-type trojans (geometric albedo 0.047): a dim reddish grey. */
        case BODY_ID_PATROCLUS: return (Color){128, 112, 100, 255};
        case BODY_ID_MENOETIUS: return (Color){144, 128, 116, 255};
        case BODY_ID_UNKNOWN:
        case BODY_ID_NONE:
        default:
            break;
    }

    if (body->kind == BODY_KIND_STAR) {
        return GOLD;
    }
    return LIGHTGRAY;
}

const char *renderer_scale_mode_label(RenderScaleMode mode)
{
    switch (mode) {
        case RENDER_SCALE_REAL:
            return "Real scale";
        case RENDER_SCALE_ILLUSTRATIVE:
        default:
            return "Illustrative";
    }
}

size_t renderer_trail_sample_stride(size_t point_count)
{
    if (point_count <= SOLAR_RENDER_MAX_TRAIL_SEGMENTS + 1) {
        return 1;
    }

    size_t segment_count = point_count - 1;
    return (segment_count + SOLAR_RENDER_MAX_TRAIL_SEGMENTS - 2) / (SOLAR_RENDER_MAX_TRAIL_SEGMENTS - 1);
}

size_t renderer_trail_draw_segment_count(size_t point_count)
{
    if (point_count < 2) {
        return 0;
    }

    size_t stride = renderer_trail_sample_stride(point_count);
    size_t segment_count = point_count - 1;
    size_t drawn_segments = segment_count / stride;
    if ((segment_count % stride) != 0) {
        ++drawn_segments;
    }
    return drawn_segments;
}

/* Body-fixed frame -> world: column 0 is the prime meridian (longitude 0),
 * column 1 the north pole, column 2 their cross product, each scaled by the
 * drawn radius, then translated. raylib matrices are column-major: m0-m2 hold
 * column 0, m12-m14 the translation. */
static Matrix body_matrix(RenderOrientation orientation, Vector3 position, float radius)
{
    Vec3d x = orientation.prime_meridian, y = orientation.pole, z = vec3d_cross(x, y);
    Matrix m = {0};
    m.m0 = (float)x.x * radius; m.m1 = (float)x.y * radius; m.m2 = (float)x.z * radius;
    m.m4 = (float)y.x * radius; m.m5 = (float)y.y * radius; m.m6 = (float)y.z * radius;
    m.m8 = (float)z.x * radius; m.m9 = (float)z.y * radius; m.m10 = (float)z.z * radius;
    m.m12 = position.x; m.m13 = position.y; m.m14 = position.z; m.m15 = 1.0f;
    return m;
}

/* Saturn and its rings shadow each other (computed analytically in the
 * shader). Every other draw passes NULL and the shader skips the test. */
typedef struct RingShadow {
    Vector3 ring_normal;
    float radius, ring_inner, ring_outer; /* ring edges in planet radii */
    Texture2D ring_opacity;
    float dust; /* forward-scattering dust fraction (A127); Saturn's icy main rings 0.05 */
    /* Earth's cloud shadows (A161) reuse this geometry: pole as `ring_normal`,
     * radius, and the cloud map as `ring_opacity`. Relief maps (A164) need
     * only the pole; the map travels as `night`. */
    bool clouds, relief;
} RingShadow;

/* raylib allocates MAX_MATERIAL_MAPS (12, an internal config.h value) maps
 * per material and DrawMesh reads all of them, so a private copy needs 12. */
#define RAYLIB_MATERIAL_MAPS 12

typedef enum ShadeMode { SHADE_LIT = 0, SHADE_STAR = 1, SHADE_CLOUDS = 2, SHADE_RING = 3, SHADE_SKY = 4, SHADE_HALO = 5 } ShadeMode;

/* Set this draw's uniforms and maps, then issue it. DrawMesh draws at once
 * (it is not batched), so per-body uniforms take effect immediately. */
static void draw_shaded(const RenderResources *resources, const Mesh *mesh, const Matrix *transform, ShadeMode mode,
    Texture2D surface, Color tint, Vector3 light_direction, Vector3 view_local, RenderAtmosphere atmosphere,
    const Texture2D *night, const RingShadow *rings, float ice_sheen)
{
    float ring_flag = rings && !rings->clouds && !rings->relief ? 1.0f : 0.0f, cloud_flag = rings && rings->clouds ? 1.0f : 0.0f;
    float relief_flag = rings && rings->relief ? 1.0f : 0.0f;
    if (resources->loc_relief >= 0) SetShaderValue(resources->shader, resources->loc_relief, &relief_flag, SHADER_UNIFORM_FLOAT);
    if (resources->loc_ice_sheen >= 0) SetShaderValue(resources->shader, resources->loc_ice_sheen, &ice_sheen, SHADER_UNIFORM_FLOAT);
    SetShaderValue(resources->shader, resources->loc_ring_shadow, &ring_flag, SHADER_UNIFORM_FLOAT);
    if (resources->loc_cloud_shadow >= 0)
        SetShaderValue(resources->shader, resources->loc_cloud_shadow, &cloud_flag, SHADER_UNIFORM_FLOAT);
    if (rings) {
        float normal[3] = {rings->ring_normal.x, rings->ring_normal.y, rings->ring_normal.z};
        float radii[2] = {rings->ring_inner, rings->ring_outer};
        SetShaderValue(resources->shader, resources->loc_body_radius, &rings->radius, SHADER_UNIFORM_FLOAT);
        SetShaderValue(resources->shader, resources->loc_ring_normal, normal, SHADER_UNIFORM_VEC3);
        SetShaderValue(resources->shader, resources->loc_ring_radii, radii, SHADER_UNIFORM_VEC2);
        if (resources->loc_ring_dust >= 0)
            SetShaderValue(resources->shader, resources->loc_ring_dust, &rings->dust, SHADER_UNIFORM_FLOAT);
    }
    float mode_value = (float)mode, night_value = night && relief_flag < 0.5f ? 1.0f : 0.0f;
    float light[3] = {light_direction.x, light_direction.y, light_direction.z};
    float view_loc[3] = {view_local.x, view_local.y, view_local.z};
    float air[4] = {atmosphere.r, atmosphere.g, atmosphere.b, atmosphere.strength};
    SetShaderValue(resources->shader, resources->loc_mode, &mode_value, SHADER_UNIFORM_FLOAT);
    SetShaderValue(resources->shader, resources->loc_light_dir, light, SHADER_UNIFORM_VEC3);
    SetShaderValue(resources->shader, resources->loc_view_local, view_loc, SHADER_UNIFORM_VEC3);
    SetShaderValue(resources->shader, resources->loc_atmosphere, air, SHADER_UNIFORM_VEC4);
    SetShaderValue(resources->shader, resources->loc_night_lights, &night_value, SHADER_UNIFORM_FLOAT);
    /* Work on a private copy of the map array so the shared material in
     * RenderResources stays untouched (it is const here for a reason). */
    MaterialMap maps[RAYLIB_MATERIAL_MAPS];
    memcpy(maps, resources->material.maps, sizeof(maps));
    Material material = resources->material;
    material.maps = maps;
    material.maps[MATERIAL_MAP_ALBEDO].texture = surface;
    material.maps[MATERIAL_MAP_ALBEDO].color = tint;
    material.maps[MATERIAL_MAP_METALNESS].texture = night ? *night : resources->white;
    material.maps[MATERIAL_MAP_NORMAL].texture = rings ? rings->ring_opacity : resources->white;
    DrawMesh(*mesh, material, *transform);
}

/* Ring geometry for the shadow tests, matching the ring mesh (radii in planet
 * radii, plane normal = Saturn's pole). Always filled; returns whether the
 * ring opacity map exists, which only the rings' shadow on Saturn needs. */
/* Index of a planet's table-driven ring system, or -1 (A122, A126). */
static int ring_system_index(BodyId id)
{
    for (size_t k = 0; k < RENDER_RING_SYSTEM_COUNT; ++k) if (render_ring_system_at(k)->planet == id) return (int)k;
    return -1;
}

static Texture2D ring_strip(const RenderResources *resources, int system, RenderScaleMode mode)
{
    return mode == RENDER_SCALE_REAL ? resources->ring_strips[system] : resources->ring_strips_illustrative[system];
}

static bool planet_ring_shadow(const RenderResources *resources, BodyId id, RenderOrientation orientation,
    float radius, RenderScaleMode mode, RingShadow *out)
{
    int faint = ring_system_index(id);
    const RenderRingSystem *table = faint >= 0 ? render_ring_system_at((size_t)faint) : NULL;
    bool ring_map = table ? ring_strip(resources, faint, mode).id != 0 : resources->texture_loaded[RENDER_TEXTURE_SATURN_RING];
    *out = (RingShadow){
        .ring_normal = {(float)orientation.pole.x, (float)orientation.pole.y, (float)orientation.pole.z},
        .radius = radius,
        .ring_inner = table ? (float)(table->inner_m / table->planet_radius_m) : (float)SOLAR_SATURN_RING_VISUAL_INNER_RATIO,
        .ring_outer = table ? (float)(table->outer_m / table->planet_radius_m)
            : (float)(SOLAR_SATURN_RING_OUTER_RADIUS_M / SOLAR_SATURN_RADIUS_M),
        .ring_opacity = !ring_map ? resources->white : table ? ring_strip(resources, faint, mode) : resources->textures[RENDER_TEXTURE_SATURN_RING],
        .dust = table ? (float)table->dust_fraction : 0.05f,
    };
    return ring_map;
}

static Texture2D texture_or_white(const RenderResources *resources, RenderTextureSlot slot)
{
    return slot >= 0 && resources->texture_loaded[slot] ? resources->textures[slot] : resources->white;
}

static Vector3 unit_vector(Vector3 v, Vector3 fallback)
{
    float length = sqrtf(v.x * v.x + v.y * v.y + v.z * v.z);
    return length > 1e-20f ? (Vector3){v.x / length, v.y / length, v.z / length} : fallback;
}

static unsigned char line_alpha_byte(Color color, float alpha);

static void line_vertex(Vector3 position, Color color, float alpha)
{
    rlColor4ub(color.r, color.g, color.b, line_alpha_byte(color, alpha));
    rlVertex3f(position.x, position.y, position.z);
}

/* Adaptive ecliptic-plane reference grid (A67): power-of-ten minor and major
 * lines that cross-fade with zoom, each line split into short pieces so its
 * opacity can fall off with distance from the camera target. */
static unsigned char line_alpha_byte(Color color, float alpha)
{
    return (unsigned char)(color.a * (alpha < 0 ? 0 : alpha > 1 ? 1 : alpha));
}

static void draw_reference_grid(Vec3d origin, double camera_distance, const Camera3D *camera, double aspect)
{
    RenderGridLevels grid = render_grid_levels(camera_distance);
    /* The grid reaches 3.5 camera distances out and fades to nothing well
     * before that, so most of its pieces are transparent or off screen (about
     * 13k vertices a frame in the Saturn overview, as many as every trail).
     * A piece is skipped only when it cannot change a pixel: both endpoint
     * alphas round to zero (the GPU interpolates alpha linearly between
     * them), or both endpoints lie outside one side of the view. */
    Vec3d camera_world = vec3d_add(origin, (Vec3d){camera->position.x, camera->position.y, camera->position.z});
    RenderFrustum view = render_frustum(camera_world,
        (Vec3d){camera->target.x - camera->position.x, camera->target.y - camera->position.y, camera->target.z - camera->position.z},
        (Vec3d){camera->up.x, camera->up.y, camera->up.z}, camera->fovy, aspect, 0.05);
    const int pieces = 6;
    const Color minor_color = {70, 92, 118, 34}, major_color = {92, 120, 150, 72};
    rlBegin(RL_LINES);
    for (int level = 0; level < 2; ++level) {
        double spacing = level ? grid.major_spacing : grid.minor_spacing;
        double strength = level ? 1.0 : grid.minor_alpha;
        if (strength < 0.03) continue;
        Color color = level ? major_color : minor_color;
        /* Cutoff radius beyond which every grid vertex rounds to alpha 0:
         * avoids scanning thousands of invisible lines near decade fades. */
        if (strength * (double)color.a < 1.0) continue;
        double cutoff = grid.radius;
        double lo = 0.2 * grid.radius, hi = grid.radius;
        for (int iter = 0; iter < 8; ++iter) {
            double mid = 0.5 * (lo + hi);
            float a_mid = (float)(strength * render_grid_alpha(mid, grid.radius) * 2.0);
            if (line_alpha_byte(color, a_mid)) lo = mid; else hi = mid;
        }
        cutoff = hi;
        long count = (long)ceil(cutoff / spacing) + 1;
        if (count > 2048) count = 2048;
        double center_x = floor(origin.x / spacing) * spacing, center_z = floor(origin.z / spacing) * spacing;
        double base_ix = floor(center_x / spacing + 0.5), base_iz = floor(center_z / spacing + 0.5);
        /* Slightly below the orbital plane so trails never share its depth. */
        double plane_y = -0.002 * grid.minor_spacing;
        const double cutoff_sq = cutoff * cutoff;
        for (long k = -count; k <= count; ++k) {
            for (int axis = 0; axis < 2; ++axis) {
                /* Minor lines that coincide with a major line are drawn once;
                 * use fmod rather than long long cast so huge coordinates
                 * cannot overflow. */
                if (!level) {
                    double mod10 = fabs(fmod((axis == 0 ? base_ix : base_iz) + (double)k, 10.0));
                    if (mod10 < 0.5 || mod10 > 9.5) continue;
                }
                double coord = (axis == 0 ? center_x : center_z) + (double)k * spacing;
                double perp = coord - (axis == 0 ? origin.x : origin.z);
                double perp_sq = perp * perp;
                if (perp_sq >= cutoff_sq) continue;
                double half_span = sqrt(cutoff_sq - perp_sq);
                double step_t = (2.0 * half_span) / (double)pieces;
                for (int piece = 0; piece < pieces; ++piece) {
                    double t0 = -half_span + step_t * (double)piece;
                    double t1 = -half_span + step_t * (double)(piece + 1);
                    Vec3d a, b;
                    if (axis == 0) {
                        a = (Vec3d){coord, plane_y, origin.z + t0};
                        b = (Vec3d){coord, plane_y, origin.z + t1};
                    } else {
                        a = (Vec3d){origin.x + t0, plane_y, coord};
                        b = (Vec3d){origin.x + t1, plane_y, coord};
                    }
                    double da = sqrt(perp_sq + t0 * t0), db = sqrt(perp_sq + t1 * t1);
                    float alpha_a = (float)(strength * render_grid_alpha(da, grid.radius) * 2.0);
                    float alpha_b = (float)(strength * render_grid_alpha(db, grid.radius) * 2.0);
                    if (!line_alpha_byte(color, alpha_a) && !line_alpha_byte(color, alpha_b)) continue;
                    if (render_frustum_outcode(&view, a) & render_frustum_outcode(&view, b)) continue;
                    line_vertex(renderer_relative_vector(a, origin), color, alpha_a);
                    line_vertex(renderer_relative_vector(b, origin), color, alpha_b);
                }
            }
        }
    }
    rlEnd();
}

/* Approximate on-screen length (pixels) of a body's drawn trail window
 * [first, first + shown): the polyline through up to 128 evenly spaced samples
 * inside that window, measured at the distance of the nearest one. Only used
 * to choose how finely to draw (A97). */
#define TRAIL_PARENT_CACHE_SLOTS 16
#define TRAIL_CACHE_MAX_POINTS (SOLAR_TRAIL_MAX_POINTS + 1)

typedef struct TrailParentSlot {
    int parent;
    int ref;
    bool parent_fixed;
    size_t parent_count;
    size_t ref_count;
    Vec3d p_now;
    Vec3d d_now;
    double len_now;
    double ux1, uz1;
    unsigned char raw_valid[TRAIL_CACHE_MAX_POINTS];
    Vec3d p_raw[TRAIL_CACHE_MAX_POINTS];
    unsigned char p_then_valid[TRAIL_CACHE_MAX_POINTS];
    Vec3d p_then[TRAIL_CACHE_MAX_POINTS];
    unsigned char rot_valid[TRAIL_CACHE_MAX_POINTS]; /* 0 = uncomputed, 1 = fallback, 2 = cos/sin valid */
    double cos_a[TRAIL_CACHE_MAX_POINTS];
    double sin_a[TRAIL_CACHE_MAX_POINTS];
} TrailParentSlot;

typedef struct TrailParentCache {
    TrailParentSlot slots[TRAIL_PARENT_CACHE_SLOTS];
    size_t slot_count;
} TrailParentCache;

/* Static BSS cache (~1 MB) rather than stack so WebAssembly's small stack
 * never overflows during draw_trails. Cleared via slot_count = 0 each call. */
static TrailParentCache trail_parent_cache;

typedef struct TrailBodyDesc {
    const BodyTrail *trail;
    size_t point_count;
    bool is_moon_id;
    bool spread_around_parent;
    double parent_base_r;
    double parent_ring_extent;
    double parent_vis_extent;
    double drawn_outer_limit;
    double ring_limit;
    double body_r;
    double spread;
} TrailBodyDesc;

static TrailBodyDesc trail_body_desc(const SolarSystem *system, const BodyTrails *trails, size_t body_index,
    int parent, RenderScaleMode mode)
{
    TrailBodyDesc desc = {0};
    desc.trail = &trails->trails[body_index];
    desc.point_count = body_trails_point_count(trails, body_index);
    const Body *body = &system->bodies[body_index];
    desc.is_moon_id = body->id == BODY_ID_MOON;
    if (mode != RENDER_SCALE_REAL && !morphing(mode) && parent >= 0) {
        const Body *parent_b = &system->bodies[parent];
        desc.spread_around_parent = !(body->kind != BODY_KIND_MOON && parent_b->kind == BODY_KIND_STAR);
        if (desc.spread_around_parent) {
            double rings = ring_outer_radius_m(parent_b->id);
            const RenderRingSystem *table = render_ring_system(parent_b->id);
            double drawn_outer = table ? table->outer_m : rings;
            desc.parent_base_r = body_radius_raw(parent_b, mode);
            desc.parent_ring_extent = drawn_outer > 0 && parent_b->radius_m > 0.0
                ? desc.parent_base_r * drawn_outer / parent_b->radius_m : desc.parent_base_r;
            desc.parent_vis_extent = visual_radius_raw(parent_b, mode);
            desc.drawn_outer_limit = drawn_outer > 0
                ? meters_to_render_units(drawn_outer * RENDER_RING_CLEARANCE_MARGIN) : 0.0;
            desc.ring_limit = rings > 0 ? meters_to_render_units(rings) : 0.0;
            desc.body_r = body_radius_raw(body, mode);
            desc.spread = render_moon_spread_factor(parent_b->id);
        }
    }
    return desc;
}

static TrailParentSlot *trail_parent_cache_acquire(const RenderFrameCache *cache, const SolarSystem *system,
    const BodyTrails *trails, int parent, int ref, RenderScaleMode mode, RenderTrailFrame frame)
{
    if (parent < 0) return NULL;
    int ref_key = frame == RENDER_TRAILS_COROTATING ? ref : -1;
    for (size_t s = 0; s < trail_parent_cache.slot_count; ++s) {
        TrailParentSlot *slot = &trail_parent_cache.slots[s];
        if (slot->parent == parent && slot->ref == ref_key) return slot;
    }
    if (trail_parent_cache.slot_count >= TRAIL_PARENT_CACHE_SLOTS) return NULL;
    TrailParentSlot *slot = &trail_parent_cache.slots[trail_parent_cache.slot_count++];
    slot->parent = parent;
    slot->ref = ref_key;
    slot->parent_fixed = system->bodies[parent].fixed;
    slot->parent_count = body_trails_point_count(trails, (size_t)parent);
    slot->ref_count = ref_key >= 0 ? body_trails_point_count(trails, (size_t)ref_key) : 0;
    slot->p_now = cache->position[parent];
    slot->d_now = ref_key >= 0 ? vec3d_sub(cache->position[ref_key], slot->p_now) : vec3d_zero();
    slot->len_now = ref_key >= 0 ? hypot(slot->d_now.x, slot->d_now.z) : 0.0;
    slot->ux1 = slot->len_now > 0.0 ? slot->d_now.x / slot->len_now : 0.0;
    slot->uz1 = slot->len_now > 0.0 ? slot->d_now.z / slot->len_now : 0.0;
    if (mode != RENDER_SCALE_REAL && !morphing(mode)) {
        memset(slot->raw_valid, 0, sizeof(slot->raw_valid));
    }
    if (frame != RENDER_TRAILS_ABSOLUTE) {
        memset(slot->p_then_valid, 0, sizeof(slot->p_then_valid));
        if (frame == RENDER_TRAILS_COROTATING && ref_key >= 0) {
            memset(slot->rot_valid, 0, sizeof(slot->rot_valid));
        }
    }
    return slot;
}

static inline Vec3d trail_sample_render(const BodyTrails *trails, size_t body_index, const BodyTrail *trail,
    size_t count, size_t point_index)
{
    if (point_index < trail->count) return meters_vec_to_render_vec3d(trail->points[point_index]);
    if (point_index == trail->count && point_index < count) return meters_vec_to_render_vec3d(trail->latest_position_m);
    return meters_vec_to_render_vec3d(body_trails_point_at(trails, body_index, point_index));
}

static Vec3d trail_slot_p_then(const RenderFrameCache *cache, const SolarSystem *system, const BodyTrails *trails,
    TrailParentSlot *slot, size_t point_index, RenderScaleMode mode)
{
    if (!slot->p_then_valid[point_index]) {
        slot->p_then[point_index] = trail_point_with_parent(system, trails, (size_t)slot->parent, point_index, mode,
            cache->parent[slot->parent]);
        slot->p_then_valid[point_index] = 1;
    }
    return slot->p_then[point_index];
}

/* Equivalent bit-for-bit to renderer_trail_point_cached(), reusing cached
 * historical parent positions and co-rotating rotations across sibling moons. */
static Vec3d trail_point_in_slot(const RenderFrameCache *cache, const SolarSystem *system, const BodyTrails *trails,
    size_t body_index, const TrailBodyDesc *desc, TrailParentSlot *slot, size_t point_index, RenderScaleMode mode,
    RenderTrailFrame frame)
{
    if (!slot || point_index >= TRAIL_CACHE_MAX_POINTS) {
        return renderer_trail_point_cached(cache, system, trails, body_index, point_index, mode, frame);
    }
    int parent = slot->parent;
    Vec3d position;
    if (!morphing(mode) && mode != RENDER_SCALE_REAL && desc->spread_around_parent && point_index < slot->parent_count) {
        position = trail_sample_render(trails, body_index, desc->trail, desc->point_count, point_index);
        if (!slot->raw_valid[point_index]) {
            slot->p_raw[point_index] = trail_sample_render(trails, (size_t)parent, &trails->trails[parent],
                slot->parent_count, point_index);
            slot->raw_valid[point_index] = 1;
        }
        Vec3d parent_pos = slot->p_raw[point_index];
        Vec3d relative = vec3d_sub(position, parent_pos);
        double current_distance = vec3d_length(relative);
        if (current_distance > 0.0) {
            double parent_extent = desc->parent_base_r;
            if (desc->drawn_outer_limit > 0 && current_distance > desc->drawn_outer_limit) {
                parent_extent = desc->parent_ring_extent;
            } else if (desc->ring_limit > 0 && current_distance > desc->ring_limit) {
                parent_extent = desc->parent_vis_extent;
            }
            double required_distance = parent_extent + desc->body_r + SOLAR_ILLUSTRATIVE_SATELLITE_GAP_UNITS;
            if (desc->is_moon_id) {
                Vec3d expanded = vec3d_scale(relative, SOLAR_ILLUSTRATIVE_MOON_DISTANCE_FACTOR);
                if (vec3d_length(expanded) > required_distance) {
                    position = vec3d_add(parent_pos, expanded);
                } else {
                    position = vec3d_add(parent_pos, vec3d_scale(relative,
                        (current_distance * desc->spread + required_distance) / current_distance));
                }
            } else {
                position = vec3d_add(parent_pos, vec3d_scale(relative,
                    (current_distance * desc->spread + required_distance) / current_distance));
            }
        }
    } else if (!morphing(mode)) {
        position = trail_sample_render(trails, body_index, desc->trail, desc->point_count, point_index);
    } else {
        position = trail_point_with_parent(system, trails, body_index, point_index, mode, parent);
    }

    if (frame == RENDER_TRAILS_ABSOLUTE) return position;

    if (frame == RENDER_TRAILS_COROTATING && slot->ref >= 0 && point_index < slot->ref_count
        && (slot->parent_fixed || point_index < slot->parent_count)) {
        if (!slot->rot_valid[point_index]) {
            Vec3d p_then = slot->parent_fixed ? slot->p_now
                : trail_slot_p_then(cache, system, trails, slot, point_index, mode);
            Vec3d r_then = trail_point_with_parent(system, trails, (size_t)slot->ref, point_index, mode,
                cache->parent[slot->ref]);
            Vec3d d_then = vec3d_sub(r_then, p_then);
            double len_then = hypot(d_then.x, d_then.z);
            if (len_then > 0.0 && slot->len_now > 0.0) {
                double ux0 = d_then.x / len_then, uz0 = d_then.z / len_then;
                slot->cos_a[point_index] = slot->ux1 * ux0 + slot->uz1 * uz0;
                slot->sin_a[point_index] = slot->uz1 * ux0 - slot->ux1 * uz0;
                slot->rot_valid[point_index] = 2;
            } else {
                slot->rot_valid[point_index] = 1;
            }
        }
        if (slot->rot_valid[point_index] == 2) {
            Vec3d p_then = slot->parent_fixed ? slot->p_now : slot->p_then[point_index];
            Vec3d rel = vec3d_sub(position, p_then);
            Vec3d rotated = {
                slot->cos_a[point_index] * rel.x - slot->sin_a[point_index] * rel.z,
                rel.y,
                slot->sin_a[point_index] * rel.x + slot->cos_a[point_index] * rel.z,
            };
            return vec3d_add(slot->p_now, rotated);
        }
    }

    if (slot->parent_fixed) return position;
    Vec3d p_then = trail_slot_p_then(cache, system, trails, slot, point_index, mode);
    return vec3d_add(vec3d_sub(position, p_then), slot->p_now);
}

static double trail_path_pixels(const RenderFrameCache *cache, const SolarSystem *system, const BodyTrails *trails,
    size_t body, const TrailBodyDesc *desc, TrailParentSlot *slot, size_t first, size_t shown, RenderScaleMode mode,
    RenderTrailFrame frame, Vec3d camera_world, const Camera3D *camera, double viewport_height)
{
    if (shown < 2) return 0.0;
    const size_t samples = shown < 128 ? shown : 128;
    Vec3d previous = slot
        ? trail_point_in_slot(cache, system, trails, body, desc, slot, first, mode, frame)
        : renderer_trail_point_cached(cache, system, trails, body, first, mode, frame);
    double length = 0, nearest = vec3d_length(vec3d_sub(previous, camera_world));
    for (size_t k = 1; k < samples; ++k) {
        size_t index = first + (shown - 1) * k / (samples - 1);
        Vec3d point = slot
            ? trail_point_in_slot(cache, system, trails, body, desc, slot, index, mode, frame)
            : renderer_trail_point_cached(cache, system, trails, body, index, mode, frame);
        length += vec3d_length(vec3d_sub(point, previous));
        nearest = fmin(nearest, vec3d_length(vec3d_sub(point, camera_world)));
        previous = point;
    }
    double per_pixel = render_world_units_per_pixel(fmax(nearest, 1e-9), camera->fovy, viewport_height);
    return per_pixel > 0 ? length / per_pixel : 0;
}

double renderer_trail_window_pixels(const RenderFrameCache *cache, const SolarSystem *system,
    const BodyTrails *trails, size_t body_index, size_t first, size_t shown, RenderScaleMode mode,
    RenderTrailFrame frame, Vec3d origin, Camera3D camera, double viewport_height)
{
    if (!cache || !system || !trails || body_index >= system->body_count) return 0.0;
    size_t total = body_trails_point_count(trails, body_index);
    if (first >= total || shown < 2 || shown > total - first) return 0.0;
    Vec3d camera_world = vec3d_add(origin, (Vec3d){camera.position.x, camera.position.y, camera.position.z});
    return trail_path_pixels(cache, system, trails, body_index, NULL, NULL, first, shown, mode, frame,
        camera_world, &camera, viewport_height);
}

/* `cache` holds this frame's parents and positions: trails visit up to ~130k
 * samples, so those lookups are resolved once per frame, not per sample. */
/* Measuring a trail's on-screen path length samples up to 128 points per
 * trail, the largest trail cost in a 300-body scene. Each trail is re-measured
 * every TRAIL_EXTENT_REFRESH_FRAMES frames, staggered across bodies, and at
 * once when its history shrinks (reset, new scene) or mode/frame switches.
 * Drawing detail can lag a camera move by a few frames; it never drops below
 * RENDER_TRAIL_MIN_POINTS. */
#define TRAIL_EXTENT_REFRESH_FRAMES 8
static double trail_extent_pixels[SOLAR_SYSTEM_BODY_CAPACITY];
static size_t trail_extent_points[SOLAR_SYSTEM_BODY_CAPACITY];
static bool trail_extent_valid[SOLAR_SYSTEM_BODY_CAPACITY];
static RenderTrailFrame last_trail_frame = RENDER_TRAILS_PARENT;
static RenderScaleMode last_trail_mode = RENDER_SCALE_ILLUSTRATIVE;
static unsigned trail_extent_frame;

/* Two-body period of `body` about `parent` from SI state (s), NAN when
 * unbound: Kepler's third law with a = -mu / 2E. */
#define RENDER_TRAIL_ORBITS 1.5
static double two_body_period_s(const Body *body, const Body *parent)
{
    Vec3d r = vec3d_sub(body->position_m, parent->position_m), v = vec3d_sub(body->velocity_mps, parent->velocity_mps);
    double mu = SOLAR_G * (parent->mass_kg + body->mass_kg), d = vec3d_length(r);
    if (!(d > 0) || !(mu > 0)) return NAN;
    double energy = 0.5 * vec3d_dot(v, v) - mu / d;
    if (!(energy < 0)) return NAN;
    double a = -mu / (2.0 * energy);
    return 2.0 * acos(-1.0) * sqrt(a * a * a / mu);
}

static void emit_own_fade_trail_segment(Vec3d start, Vec3d end, Vec3d origin, Vec3d camera_world,
    Vec3d center, double surface, Color color, float edge, float alpha_a, float alpha_b)
{
    Vec3d seg_a[2], seg_b[2];
    double seg_t0[2], seg_t1[2];
    int parts = render_clip_chord_outside_sphere(start, end, center, surface, seg_a, seg_b, seg_t0, seg_t1);
    for (int p = 0; p < parts; ++p) {
        Vec3d a = seg_a[p], b = seg_b[p];
        float fa = render_own_disc_fade(a, camera_world, center, surface);
        float fb = render_own_disc_fade(b, camera_world, center, surface);
        Vec3d mid = vec3d_scale(vec3d_add(a, b), 0.5);
        float fm = render_own_disc_fade(mid, camera_world, center, surface);
        if (fa < 1.0f || fb < 1.0f || fm < 1.0f) {
            /* Subdivide across the 1.0R..1.6R transition so linear vertex alpha
             * never smears a visible line across the planet's disc face. */
            const int steps = 4;
            Vec3d prev = a;
            double prev_t = seg_t0[p];
            float prev_fade = fa;
            for (int s = 1; s <= steps; ++s) {
                double frac = (double)s / steps;
                Vec3d cur = s == steps ? b : vec3d_add(a, vec3d_scale(vec3d_sub(b, a), frac));
                double cur_t = seg_t0[p] + (seg_t1[p] - seg_t0[p]) * frac;
                float cur_fade = s == steps ? fb : render_own_disc_fade(cur, camera_world, center, surface);
                if (prev_fade > 0.0f || cur_fade > 0.0f) {
                    float aa = alpha_a + (alpha_b - alpha_a) * (float)prev_t;
                    float ab = alpha_a + (alpha_b - alpha_a) * (float)cur_t;
                    line_vertex(renderer_relative_vector(prev, origin), color, aa * edge * prev_fade);
                    line_vertex(renderer_relative_vector(cur, origin), color, ab * edge * cur_fade);
                }
                prev = cur;
                prev_t = cur_t;
                prev_fade = cur_fade;
            }
        } else {
            float aa = alpha_a + (alpha_b - alpha_a) * (float)seg_t0[p];
            float ab = alpha_a + (alpha_b - alpha_a) * (float)seg_t1[p];
            line_vertex(renderer_relative_vector(a, origin), color, aa * edge);
            line_vertex(renderer_relative_vector(b, origin), color, ab * edge);
        }
    }
}

static void draw_trails(const RenderFrameCache *cache, const SolarSystem *system, const BodyTrails *trails,
    RenderScaleMode mode, RenderTrailFrame trail_frame, Vec3d origin, const Camera3D *camera)
{
    Vec3d camera_world = vec3d_add(origin, (Vec3d){camera->position.x, camera->position.y, camera->position.z});
    double viewport_height = css_viewport_height();
    /* Segments wholly outside one side of the view are skipped: around a
     * framed moon, most of a distant moon's history lies off screen, and
     * submitting it vertex by vertex was the largest trail cost. */
    Vec3d forward = {camera->target.x - camera->position.x, camera->target.y - camera->position.y,
        camera->target.z - camera->position.z};
    RenderFrustum view = render_frustum(camera_world, forward, (Vec3d){camera->up.x, camera->up.y, camera->up.z},
        camera->fovy, render_aspect(), 0.05);
    if (trail_frame != last_trail_frame || mode != last_trail_mode) {
        memset(trail_extent_valid, 0, sizeof(trail_extent_valid));
        last_trail_frame = trail_frame;
        last_trail_mode = mode;
    }
    ++trail_extent_frame;
    trail_parent_cache.slot_count = 0;
    rlBegin(RL_LINES);
    for (size_t i = 0; i < system->body_count; ++i) {
        const Body *body = &system->bodies[i];
        if ((body->kind == BODY_KIND_STAR && body->fixed) || (int)i == observer_body) continue;
        size_t point_count = body_trails_point_count(trails, i);
        if (point_count < 2) continue;
        /* A trail drawn about its parent keeps its last 1.5 orbits (A152):
         * after months at speed, a hundred loops of Io are a solid band and
         * the orbit guide already shows the current orbit. Sun-relative moon
         * trails and co-rotating curves keep their whole history. */
        size_t first = 0;
        int parent = cache->parent[i];
        if (trail_frame != RENDER_TRAILS_COROTATING && parent >= 0
            && (trail_frame == RENDER_TRAILS_PARENT || system->bodies[parent].kind == BODY_KIND_STAR)) {
            double period = two_body_period_s(body, &system->bodies[parent]);
            /* Too coarse to trace the orbit: the guide shows it instead. */
            if (render_trail_too_coarse(trails->sample_interval_seconds, period)) continue;
            first = render_trail_first_point(point_count, trails->sample_interval_seconds, period, RENDER_TRAIL_ORBITS);
        }
        size_t shown = point_count - first;
        if (shown < 2) continue;
        /* A trail drawn about its parent lies in the orbit plane: dim it
         * edge-on like the guide it overlaps (A159). */
        float edge = 1.0f;
        if (trail_frame != RENDER_TRAILS_COROTATING && parent >= 0
            && (trail_frame == RENDER_TRAILS_PARENT || system->bodies[parent].kind == BODY_KIND_STAR)) {
            const Body *p = &system->bodies[parent];
            edge = render_edge_on_fade(vec3d_cross(vec3d_sub(body->position_m, p->position_m), vec3d_sub(body->velocity_mps, p->velocity_mps)),
                vec3d_sub(cache->position[parent], camera_world));
        }
        int ref = trail_frame == RENDER_TRAILS_COROTATING ? cache->corot_ref[i] : -1;
        TrailParentSlot *slot = parent >= 0
            ? trail_parent_cache_acquire(cache, system, trails, parent, ref, mode, trail_frame) : NULL;
        TrailBodyDesc desc = trail_body_desc(system, trails, i, parent, mode);
        Color color = renderer_body_color(body);
        color.a = 235;
        /* Draw only as finely as the drawn trail window's on-screen length can show. */
        if (!trail_extent_valid[i] || (i + trail_extent_frame) % TRAIL_EXTENT_REFRESH_FRAMES == 0 || point_count < trail_extent_points[i]) {
            trail_extent_pixels[i] = trail_path_pixels(cache, system, trails, i, &desc, slot, first, shown, mode,
                trail_frame, camera_world, camera, viewport_height);
            trail_extent_points[i] = point_count;
            trail_extent_valid[i] = true;
        }
        size_t stride = render_trail_stride_for_extent(shown, renderer_trail_sample_stride(shown),
            trail_extent_pixels[i]);
        /* The live endpoint is the body's centre: stop the trail at its drawn
         * surface so it never pokes out through the near side. */
        Vec3d center = cache->position[i];
        double surface = body->radius_quality == PHYSICAL_UNKNOWN ? 0 : renderer_body_radius(body, mode);
        /* And fade it where it runs in front of the body's own disc. */
        bool own_fade = surface > 0 && render_projected_radius_pixels(surface,
            vec3d_length(vec3d_sub(center, camera_world)), camera->fovy, viewport_height) >= 3.0;
        /* Adjacent segments share an endpoint. Reuse its render transform;
         * the simulation and synchronized history are immutable while drawing.
         * Opacity follows the sample's age so recent motion reads first. */
        size_t previous = first;
        Vec3d start = trail_point_in_slot(cache, system, trails, i, &desc, slot, first, mode, trail_frame);
        unsigned start_code = render_frustum_outcode(&view, start);
        for (size_t j = first + stride; j < point_count; j += stride) {
            Vec3d end = trail_point_in_slot(cache, system, trails, i, &desc, slot, j, mode, trail_frame);
            unsigned end_code = render_frustum_outcode(&view, end);
            if (!(start_code & end_code)) {
                float alpha_a = render_trail_alpha(previous - first, shown);
                float alpha_b = render_trail_alpha(j - first, shown);
                if (own_fade) {
                    emit_own_fade_trail_segment(start, end, origin, camera_world, center, surface, color, edge, alpha_a, alpha_b);
                } else {
                    Vec3d a = start, b = end;
                    if (render_clip_segment_outside_sphere(&a, &b, center, surface)) {
                        line_vertex(renderer_relative_vector(a, origin), color, alpha_a * edge);
                        line_vertex(renderer_relative_vector(b, origin), color, alpha_b * edge);
                    }
                }
            }
            start = end;
            start_code = end_code;
            previous = j;
        }
        if (previous + 1 < point_count) {
            Vec3d end = trail_point_in_slot(cache, system, trails, i, &desc, slot, point_count - 1, mode, trail_frame);
            if (!(start_code & render_frustum_outcode(&view, end))) {
                float alpha_a = render_trail_alpha(previous - first, shown);
                if (own_fade) {
                    emit_own_fade_trail_segment(start, end, origin, camera_world, center, surface, color, edge, alpha_a, 1.0f);
                } else {
                    Vec3d a = start, b = end;
                    if (render_clip_segment_outside_sphere(&a, &b, center, surface)) {
                        line_vertex(renderer_relative_vector(a, origin), color, alpha_a * edge);
                        line_vertex(renderer_relative_vector(b, origin), color, edge);
                    }
                }
            }
        }
    }
    rlEnd();
}

/* Drawn position of a guide point: the parent's current place plus the
 * conic offset, then the same illustrative spreading as the body itself
 * (renderer_body_position), so a guide always passes through its body.
 * `clearance` >= 0 is that spreading's clearance when it is the same over
 * the whole orbit, saving the per-vertex lookup (identical result). */
static Vec3d orbit_guide_vertex(const SolarSystem *system, int parent_index, const Body *body, const Body *parent,
    Vec3d parent_render, Vec3d offset_m, RenderScaleMode mode, bool spread, double clearance)
{
    Vec3d position = meters_vec_to_render_vec3d(vec3d_add(parent->position_m, offset_m));
    if (morphing(mode)) {
        /* During a scale morph (A125) the bodies are drawn between the two
         * scales' places; the guide follows the same blend so it keeps
         * passing through its body (review fix). */
        Vec3d place[2];
        RenderScaleMode modes[2] = {morph_from, mode};
        for (int k = 0; k < 2; ++k) {
            bool spreads = modes[k] != RENDER_SCALE_REAL && !(body->kind != BODY_KIND_MOON && parent->kind == BODY_KIND_STAR);
            place[k] = spreads ? visible_satellite_position(body, parent, position,
                body_position_raw(system, (size_t)parent_index, modes[k]), modes[k]) : position;
        }
        return morph_progress <= 0.0f ? place[0] : blend_place(place[0], place[1]);
    }
    if (!spread) return position;
    if (clearance >= 0) {
        Vec3d relative = vec3d_sub(position, parent_render);
        double distance = vec3d_length(relative);
        /* Same placement as visible_satellite_position, spread included
         * (Bugbot on #82). */
        if (distance > 0) return vec3d_add(parent_render, vec3d_scale(relative,
            (distance * render_moon_spread_factor(parent->id) + clearance) / distance));
    }
    return visible_satellite_position(body, parent, position, parent_render, mode);
}

/* Screen rectangles that select a body when clicked (A119): visible labels
 * and off-screen markers, rebuilt every frame by the marker and label passes. */
#define CLICK_TARGET_CAPACITY (SOLAR_SYSTEM_BODY_CAPACITY + 64)
typedef struct ClickTarget {
    float x, y, width, height;
    int body;
} ClickTarget;
static ClickTarget click_targets[CLICK_TARGET_CAPACITY];
static size_t click_target_count;
/* One extra slot holds the scale bar's box (A123), set every frame. */
/* Page panels, then the scale bar, then last frame's placed labels (A151):
 * edge markers slide along the edge past all of them. */
#define RENDER_MAX_LABEL_BLOCKERS 24
/* Page panels, the scale bar, the canvas caption, then labels. */
static double blockers[RENDER_MAX_BLOCKERS + 2 + RENDER_MAX_LABEL_BLOCKERS][4];
static double placed_labels[RENDER_MAX_LABEL_BLOCKERS][4];
static int placed_label_count, panel_blocker_count;
static double caption_box[4]; /* the app's canvas caption, if any (A151) */

void renderer_set_caption_box(float x, float y, float width, float height)
{
    caption_box[0] = x; caption_box[1] = y; caption_box[2] = width; caption_box[3] = height;
}
static int blocker_count, page_blocker_count;

float renderer_caption_bottom(float x0, float x1, float bottom)
{
    return (float)render_clear_above((const double (*)[4])blockers, page_blocker_count, x0, x1, bottom);
}

void renderer_set_blockers(const float *rects, int count)
{
    page_blocker_count = count < 0 ? 0 : count > RENDER_MAX_BLOCKERS ? RENDER_MAX_BLOCKERS : count;
    blocker_count = page_blocker_count;
    panel_blocker_count = page_blocker_count;
    for (int k = 0; k < blocker_count; ++k)
        for (int c = 0; c < 4; ++c) blockers[k][c] = rects[k * 4 + c];
}

static void add_click_target(float x, float y, float width, float height, size_t body)
{
    if (click_target_count < CLICK_TARGET_CAPACITY)
        click_targets[click_target_count++] = (ClickTarget){x, y, width, height, (int)body};
}

int renderer_pick_target(Vector2 pointer)
{
    const float pad = 3.0f * pixel_scale;
    for (size_t k = click_target_count; k-- > 0;) {
        const ClickTarget *t = &click_targets[k];
        if (pointer.x >= t->x - pad && pointer.x <= t->x + t->width + pad && pointer.y >= t->y - pad
            && pointer.y <= t->y + t->height + pad) return t->body;
    }
    return -1;
}

void renderer_draw_labels(const SolarSystem *system, RenderScaleMode mode, Vec3d origin,
    const RenderResources *resources, Camera3D camera, size_t selected, int hovered, bool all)
{
    static RenderLabelBox boxes[SOLAR_SYSTEM_BODY_CAPACITY];
    static RenderLabelBox candidates[SOLAR_SYSTEM_BODY_CAPACITY][4];
    static int candidate_counts[SOLAR_SYSTEM_BODY_CAPACITY], owner_disc[SOLAR_SYSTEM_BODY_CAPACITY];
    static RenderLabelDisc active_discs[SOLAR_SYSTEM_BODY_CAPACITY];
    static int disc_slot[SOLAR_SYSTEM_BODY_CAPACITY];
    static size_t occluder_indices[SOLAR_SYSTEM_BODY_CAPACITY];
    static size_t body_of[SOLAR_SYSTEM_BODY_CAPACITY];
    static Vector2 screen[SOLAR_SYSTEM_BODY_CAPACITY];
    static bool on_screen[SOLAR_SYSTEM_BODY_CAPACITY], in_front[SOLAR_SYSTEM_BODY_CAPACITY];
    static double occluder_distance[SOLAR_SYSTEM_BODY_CAPACITY], occluder_radius[SOLAR_SYSTEM_BODY_CAPACITY];
    static int parents[SOLAR_SYSTEM_BODY_CAPACITY];
    const float s = pixel_scale, size = 15.0f * s, spacing = 0.5f * s;
    Font font = resources->label_font_ready ? resources->label_font : GetFontDefault();
    Vector3 forward = unit_vector((Vector3){camera.target.x - camera.position.x, camera.target.y - camera.position.y,
        camera.target.z - camera.position.z}, (Vector3){0, 0, -1});
    float width = (float)GetScreenWidth(), height = (float)GetScreenHeight();
    double viewport_height = (double)height, css_height = viewport_height / s;

    /* Project every body once and collect compact lists of large occluders and
     * visible discs (typically 1-5 bodies instead of scanning 300 per label). */
    size_t body_count = system->body_count < SOLAR_SYSTEM_BODY_CAPACITY ? system->body_count : SOLAR_SYSTEM_BODY_CAPACITY;
    size_t active_disc_count = 0, occluder_count = 0;
    BodyId last_pid = BODY_ID_NONE;
    int last_pidx = -1;
    for (size_t i = 0; i < body_count; ++i) {
        parents[i] = resolve_parent_hint(system, i, &last_pid, &last_pidx);
        Vector3 position = renderer_relative_vector(body_position_with_parent(system, i, mode, parents[i]), origin);
        Vector3 offset = {position.x - camera.position.x, position.y - camera.position.y, position.z - camera.position.z};
        in_front[i] = offset.x * forward.x + offset.y * forward.y + offset.z * forward.z > 0;
        if ((int)i == observer_body) in_front[i] = false;
        screen[i] = in_front[i] ? GetWorldToScreen(position, camera) : (Vector2){-1e6f, -1e6f};
        on_screen[i] = in_front[i] && screen[i].x >= 0 && screen[i].x <= width && screen[i].y >= 0 && screen[i].y <= height;
        occluder_distance[i] = sqrt(offset.x * offset.x + offset.y * offset.y + offset.z * offset.z);
        occluder_radius[i] = system->bodies[i].radius_quality == PHYSICAL_UNKNOWN || (int)i == observer_body ? 0
            : render_projected_radius_pixels(renderer_body_radius(&system->bodies[i], mode), occluder_distance[i], camera.fovy, viewport_height);
        if (in_front[i] && occluder_radius[i] >= 3.0 * s) {
            disc_slot[i] = (int)active_disc_count;
            active_discs[active_disc_count++] = (RenderLabelDisc){screen[i].x, screen[i].y, (float)occluder_radius[i]};
            if (occluder_radius[i] >= 8.0 * s) occluder_indices[occluder_count++] = i;
        } else {
            disc_slot[i] = -1;
        }
    }

    size_t count = 0;
    for (size_t i = 0; i < body_count; ++i) {
        if (!on_screen[i]) continue;
        bool is_hovered = (int)i == hovered;
        if (!all && !is_hovered) continue;
        const Body *body = &system->bodies[i];
        double distance = occluder_distance[i];
        /* Label decisions use CSS pixels; occluders and boxes stay in screen pixels. */
        double radius_px = render_projected_radius_pixels(renderer_body_radius(body, mode), distance, camera.fovy, css_height);
        int parent = parents[i];
        double separation = 1e9;
        if (parent >= 0 && system->bodies[parent].kind != BODY_KIND_STAR)
            separation = hypot(screen[i].x - screen[parent].x, screen[i].y - screen[parent].y) / s;
        /* From Earth (A149) and in Real Scale, moons clear of their parent
         * are named even as points of light. */
        bool sky_moon = observer_body >= 0 && parent >= 0 && (size_t)parent == selected
            && render_sky_moon_wants_label(body->radius_quality != PHYSICAL_UNKNOWN, separation);
        bool real_moon = mode == RENDER_SCALE_REAL && body->kind == BODY_KIND_MOON && parent >= 0
            && system->bodies[parent].kind != BODY_KIND_STAR
            && render_real_moon_wants_label(body->radius_quality != PHYSICAL_UNKNOWN, separation);
        if (!sky_moon && !real_moon
            && !render_body_wants_label(body->kind, i == selected || is_hovered, body->radius_quality != PHYSICAL_UNKNOWN, radius_px, separation))
            continue;
        /* Hidden behind a nearer body that is large on screen: no label. */
        bool hidden = false;
        for (size_t k = 0; k < occluder_count && !hidden; ++k) {
            size_t j = occluder_indices[k];
            if (j == i || occluder_distance[j] >= distance) continue;
            double dx = screen[i].x - screen[j].x, dy = screen[i].y - screen[j].y;
            double r = occluder_radius[j];
            hidden = dx * dx + dy * dy < r * r;
        }
        if (hidden) continue;
        Vector2 text = MeasureTextEx(font, body->name, size, spacing);
        int priority = i == selected ? 1000 : is_hovered ? 950 : body->kind == BODY_KIND_STAR ? 900
            : body->kind == BODY_KIND_PLANET ? 800 - (int)i : body->kind == BODY_KIND_DWARF_PLANET ? 600 - (int)i : 400 - (int)i;
        /* Try above, below, right, then left of the body (outside its ring
         * marker or brackets) so labels clear the clock, panels and discs. */
        double clearance = radius_px;
        if (render_body_wants_ring_marker(body->kind, radius_px)) clearance = fmax(clearance, RENDER_RING_MARKER_RADIUS_PIXELS);
        if (i == selected && render_selection_wants_brackets(radius_px))
            clearance = fmax(clearance, render_selection_bracket_half_size(radius_px));
        if (is_hovered) clearance = fmax(clearance, render_hover_ring_radius(radius_px));
        const float margin = 4.0f * s, pad = (float)clearance * s + 4.0f * s;
        float cx_left = fminf(fmaxf(margin, screen[i].x - text.x / 2), width - text.x - margin);
        float cy_mid = fminf(fmaxf(margin, screen[i].y - text.y / 2), height - text.y - margin);
        int n_cand = 0;
        float y_above = screen[i].y - pad - text.y;
        if (y_above >= margin)
            candidates[count][n_cand++] = (RenderLabelBox){cx_left, y_above, text.x, text.y, priority, false};
        float y_below = screen[i].y + pad;
        if (y_below + text.y <= height - margin)
            candidates[count][n_cand++] = (RenderLabelBox){cx_left, y_below, text.x, text.y, priority, false};
        float x_right = screen[i].x + pad;
        if (x_right + text.x <= width - margin)
            candidates[count][n_cand++] = (RenderLabelBox){x_right, cy_mid, text.x, text.y, priority, false};
        float x_left = screen[i].x - pad - text.x;
        if (x_left >= margin)
            candidates[count][n_cand++] = (RenderLabelBox){x_left, cy_mid, text.x, text.y, priority, false};
        if (n_cand == 0) {
            float y_clamped = fminf(fmaxf(margin, y_above), height - text.y - margin);
            candidates[count][n_cand++] = (RenderLabelBox){cx_left, y_clamped, text.x, text.y, priority, false};
        }
        boxes[count] = candidates[count][0];
        candidate_counts[count] = n_cand;
        owner_disc[count] = disc_slot[i];
        body_of[count++] = i;
    }
    /* Avoid HUD lines, floating panels, scale bar and sky caption, plus
     * other bodies' discs (never hiding a body behind its own disc). */
    double label_rects[RENDER_MAX_BLOCKERS + 2][4];
    int label_rect_count = panel_blocker_count > RENDER_MAX_BLOCKERS + 1 ? RENDER_MAX_BLOCKERS + 1 : panel_blocker_count;
    for (int r = 0; r < label_rect_count; ++r)
        for (int c = 0; c < 4; ++c) label_rects[r][c] = blockers[r][c];
    if (caption_box[2] > 0 && label_rect_count < RENDER_MAX_BLOCKERS + 2) {
        for (int c = 0; c < 4; ++c) label_rects[label_rect_count][c] = caption_box[c];
        ++label_rect_count;
    }
    const RenderLabelObstacles obstacles = {
        (const double (*)[4])label_rects, label_rect_count, active_discs, active_disc_count, 3.0f * s
    };
    render_declutter_labels_with_obstacles(boxes, (const RenderLabelBox (*)[4])candidates, candidate_counts, owner_disc, count, &obstacles);
    placed_label_count = 0;
    for (size_t k = 0; k < count; ++k) {
        if (!boxes[k].visible) continue;
        if (placed_label_count < RENDER_MAX_LABEL_BLOCKERS) {
            double *r = placed_labels[placed_label_count++];
            r[0] = boxes[k].x; r[1] = boxes[k].y; r[2] = boxes[k].width; r[3] = boxes[k].height;
        }
        const Body *body = &system->bodies[body_of[k]];
        Color color = body_of[k] == selected ? (Color){240, 200, 120, 255}
            : (int)body_of[k] == hovered ? (Color){255, 250, 240, 255} : (Color){228, 222, 206, 225};
        /* A 4-offset soft shadow keeps pale text readable over bright discs. */
        const Color shadow = {3, 5, 10, 160};
        const float ox[4] = {-s, s, -s, s}, oy[4] = {-s, -s, s, s};
        for (int sh = 0; sh < 4; ++sh)
            DrawTextEx(font, body->name, (Vector2){boxes[k].x + ox[sh], boxes[k].y + oy[sh]}, size, spacing, shadow);
        DrawTextEx(font, body->name, (Vector2){boxes[k].x, boxes[k].y}, size, spacing, color);
        add_click_target(boxes[k].x, boxes[k].y, boxes[k].width, boxes[k].height, body_of[k]);
    }
}

/* Scale bar (SPEC A123), bottom left of the view: a round distance measured
 * at the depth of the point the camera orbits (the selected body or family),
 * so it reads true there; nearer or farther things scale with perspective.
 * In illustrative scale distances are true but bodies are enlarged, so the
 * bar measures space, not sizes. Its box is an obstacle for edge markers. */
static void draw_scale_bar(Font font, Camera3D camera)
{
    page_blocker_count = page_blocker_count > RENDER_MAX_BLOCKERS ? RENDER_MAX_BLOCKERS : page_blocker_count;
    blocker_count = page_blocker_count;
    const float s = pixel_scale;
    double depth = sqrt(pow(camera.target.x - camera.position.x, 2) + pow(camera.target.y - camera.position.y, 2)
        + pow(camera.target.z - camera.position.z, 2));
    double units_per_pixel = render_world_units_per_pixel(depth, camera.fovy, css_viewport_height());
    double units_per_meter = meters_to_render_units(1.0e9) / 1.0e9;
    RenderScaleBar bar;
    if (!(units_per_meter > 0) || !render_scale_bar(units_per_pixel / units_per_meter, 110.0, &bar)) return;
    const float size = 12.0f * s, spacing = 0.4f * s;
    Vector2 text = MeasureTextEx(font, bar.label, size, spacing);
    float length = (float)bar.pixels * s;
    float width = fmaxf(length, text.x);
    float x = 16.0f * s;
    double clear_bot = render_clear_box_above((const double (*)[4])blockers, page_blocker_count,
        x - 6 * s, x + width + 6 * s, text.y + 18 * s, 4 * s, (double)GetScreenHeight() - 12 * s);
    float baseline = fmaxf(text.y + 16 * s, (float)clear_bot - 6 * s);
    const Color ink = {228, 222, 206, 200};
    DrawLineEx((Vector2){x, baseline}, (Vector2){x + length, baseline}, 1.5f * s, ink);
    DrawLineEx((Vector2){x, baseline - 5 * s}, (Vector2){x, baseline + 1 * s}, 1.5f * s, ink);
    DrawLineEx((Vector2){x + length, baseline - 5 * s}, (Vector2){x + length, baseline + 1 * s}, 1.5f * s, ink);
    DrawTextEx(font, bar.label, (Vector2){x, baseline - 8 * s - text.y}, size, spacing, ink);
    blockers[blocker_count][0] = x - 6 * s;
    blockers[blocker_count][1] = baseline - 12 * s - text.y;
    blockers[blocker_count][2] = width + 12 * s;
    blockers[blocker_count][3] = text.y + 18 * s;
    ++blocker_count;
}

/* Off-screen markers (A119): the Sun, planets, dwarf planets and the
 * selection's parent, when outside the view (or behind the camera), get a
 * chevron and their name at the edge, in the direction to turn toward them.
 * Clicking one flies there. Decluttered like labels; presentation only. */
static void draw_offscreen_markers(const SolarSystem *system, RenderScaleMode mode, const Vector3 *positions,
    int selected_parent, Font font, Camera3D camera, size_t selected)
{
    static RenderLabelBox boxes[SOLAR_SYSTEM_BODY_CAPACITY];
    static size_t body_of[SOLAR_SYSTEM_BODY_CAPACITY];
    static Vector2 tips[SOLAR_SYSTEM_BODY_CAPACITY], directions[SOLAR_SYSTEM_BODY_CAPACITY];
    const float s = pixel_scale, size = 13.0f * s, spacing = 0.4f * s;
    float width = (float)GetScreenWidth(), height = (float)GetScreenHeight();
    Vector3 forward = unit_vector((Vector3){camera.target.x - camera.position.x, camera.target.y - camera.position.y,
        camera.target.z - camera.position.z}, (Vector3){0, 0, -1});
    Vector3 right = unit_vector((Vector3){forward.y * camera.up.z - forward.z * camera.up.y,
        forward.z * camera.up.x - forward.x * camera.up.z, forward.x * camera.up.y - forward.y * camera.up.x}, (Vector3){1, 0, 0});
    Vector3 up = {right.y * forward.z - right.z * forward.y, right.z * forward.x - right.x * forward.z,
        right.x * forward.y - right.y * forward.x};
    /* Bodies large enough on screen to hide another (usually one to three),
     * found once per frame: testing all 300 bodies for every planet cost
     * the Saturn family 3 fps on the throttled phone. */
    static size_t occluder_index[SOLAR_SYSTEM_BODY_CAPACITY];
    static double occluder_distance[SOLAR_SYSTEM_BODY_CAPACITY], occluder_radius[SOLAR_SYSTEM_BODY_CAPACITY];
    static Vector2 occluder_screen[SOLAR_SYSTEM_BODY_CAPACITY];
    size_t occluders = 0;
    for (size_t j = 0; j < system->body_count && j < SOLAR_SYSTEM_BODY_CAPACITY; ++j) {
        if (system->bodies[j].radius_quality == PHYSICAL_UNKNOWN || (int)j == observer_body) continue;
        Vector3 pj = positions[j];
        Vector3 oj = {pj.x - camera.position.x, pj.y - camera.position.y, pj.z - camera.position.z};
        if (oj.x * forward.x + oj.y * forward.y + oj.z * forward.z <= 0) continue;
        double dj = sqrt(oj.x * oj.x + oj.y * oj.y + oj.z * oj.z);
        /* Only Saturn's rings are opaque enough to hide a planet; the faint
         * ring systems are nearly transparent (review fix). */
        double hide = system->bodies[j].id == BODY_ID_SATURN ? renderer_body_visual_radius(&system->bodies[j], mode)
            : renderer_body_radius(&system->bodies[j], mode);
        double rj = render_projected_radius_pixels(hide, dj, camera.fovy, (double)height);
        if (rj < 8.0 * s) continue;
        occluder_index[occluders] = j;
        occluder_distance[occluders] = dj;
        occluder_radius[occluders] = rj;
        occluder_screen[occluders++] = GetWorldToScreen(pj, camera);
    }
    size_t count = 0;
    for (size_t i = 0; i < system->body_count && i < SOLAR_SYSTEM_BODY_CAPACITY; ++i) {
        const Body *body = &system->bodies[i];
        bool major = body->kind == BODY_KIND_STAR || body->kind == BODY_KIND_PLANET || body->kind == BODY_KIND_DWARF_PLANET;
        if (i == selected || (int)i == observer_body || !(major || (int)i == selected_parent)) continue;
        Vector3 position = positions[i];
        Vector3 offset = {position.x - camera.position.x, position.y - camera.position.y, position.z - camera.position.z};
        bool in_front = offset.x * forward.x + offset.y * forward.y + offset.z * forward.z > 0;
        double ax, ay;
        Vector2 unit, tip;
        bool behind_body = false, behind_occluder = false;
        if (in_front) {
            Vector2 at = GetWorldToScreen(position, camera);
            if (at.x >= 0 && at.x <= width && at.y >= 0 && at.y <= height) {
                /* On screen: it has its own marks, unless a nearer body large
                 * on screen hides it (marked at that body's edge, on the side
                 * where it lies: "behind here") or a page panel covers it. */
                double distance = sqrt(offset.x * offset.x + offset.y * offset.y + offset.z * offset.z);
                int occluder = -1;
                double occluder_px = 0;
                Vector2 occluder_at = {0, 0};
                for (size_t k = 0; k < occluders; ++k) {
                    if (occluder_index[k] == i || occluder_distance[k] >= distance) continue;
                    if (occluder_radius[k] <= occluder_px) continue;
                    Vector2 sj = occluder_screen[k];
                    double dx = at.x - sj.x, dy = at.y - sj.y;
                    double r = occluder_radius[k];
                    if (dx * dx + dy * dy < r * r) {
                        occluder = (int)occluder_index[k]; occluder_px = r; occluder_at = sj;
                    }
                }
                int panel = -1;
                /* Page panels and the scale bar only: a label is not a panel. */
                for (int b = 0; b < panel_blocker_count && panel < 0; ++b)
                    if (at.x >= blockers[b][0] && at.x <= blockers[b][0] + blockers[b][2] && at.y >= blockers[b][1]
                        && at.y <= blockers[b][1] + blockers[b][3]) panel = b;
                if (occluder >= 0) {
                    double ux = at.x - occluder_at.x, uy = at.y - occluder_at.y, ul = hypot(ux, uy);
                    unit = ul > 1e-6 ? (Vector2){(float)(ux / ul), (float)(uy / ul)} : (Vector2){0, -1};
                    tip = (Vector2){occluder_at.x + unit.x * (float)(occluder_px + 16.0 * s),
                        occluder_at.y + unit.y * (float)(occluder_px + 16.0 * s)};
                    behind_occluder = true;
                } else if (panel >= 0) {
                    /* Under a page panel: marked just outside the panel edge
                     * nearest to it that faces into the view, pointing in. */
                    const double *r = blockers[panel];
                    double edges[4] = {r[0] > 1 ? at.x - r[0] : 1e30, r[0] + r[2] < width - 1 ? r[0] + r[2] - at.x : 1e30,
                        r[1] > 1 ? at.y - r[1] : 1e30, r[1] + r[3] < height - 1 ? r[1] + r[3] - at.y : 1e30};
                    int e = 0;
                    for (int k = 1; k < 4; ++k) if (edges[k] < edges[e]) e = k;
                    if (edges[e] >= 1e29) continue;
                    const float gap = 8.0f * s;
                    if (e == 0) { tip = (Vector2){(float)r[0] - gap, at.y}; unit = (Vector2){1, 0}; }
                    else if (e == 1) { tip = (Vector2){(float)(r[0] + r[2]) + gap, at.y}; unit = (Vector2){-1, 0}; }
                    else if (e == 2) { tip = (Vector2){at.x, (float)r[1] - gap}; unit = (Vector2){0, 1}; }
                    else { tip = (Vector2){at.x, (float)(r[1] + r[3]) + gap}; unit = (Vector2){0, -1}; }
                } else {
                    continue; /* visible: its own dot, ring and label serve */
                }
                ax = tip.x - width / 2.0; ay = tip.y - height / 2.0;
                behind_body = true;
            }
        }
        if (!behind_body) {
            double dx = offset.x * right.x + offset.y * right.y + offset.z * right.z;
            double dy = -(offset.x * up.x + offset.y * up.y + offset.z * up.z);
            render_edge_anchor(dx, dy, width / 2.0, height / 2.0, 18.0 * s, &ax, &ay);
            double length = hypot(ax, ay);
            unit = length > 0 ? (Vector2){(float)(ax / length), (float)(ay / length)} : (Vector2){0, 1};
            tip = (Vector2){width / 2.0f + (float)ax, height / 2.0f + (float)ay};
        }
        Vector2 text = MeasureTextEx(font, body->name, size, spacing);
        /* The name sits inward of a view/panel edge chevron, or outward from
         * an occluding body's limb so it never crosses that disc. */
        float text_dir = behind_occluder ? 1.0f : -1.0f;
        float cx = tip.x + text_dir * unit.x * (12.0f * s + text.x / 2), cy = tip.y + text_dir * unit.y * (10.0f * s + text.y / 2);
        int priority = body->kind == BODY_KIND_STAR ? 900 : (int)i == selected_parent ? 850
            : body->kind == BODY_KIND_PLANET ? 800 - (int)i : 600 - (int)i;
        boxes[count] = (RenderLabelBox){cx - text.x / 2 - 4 * s, cy - text.y / 2 - 2 * s, text.x + 8 * s, text.y + 4 * s, priority, false};
        /* Slide along the edge past page panels floating over the canvas. */
        bool side = fabs(ax) / fmax(width / 2.0 - 18.0 * s, 1) >= fabs(ay) / fmax(height / 2.0 - 18.0 * s, 1);
        for (int pass = 0; pass < 2; ++pass) {
            for (int k = 0; k < blocker_count; ++k) {
                double shift = render_slide_past(boxes[count].x, boxes[count].y, boxes[count].width, boxes[count].height,
                    blockers[k], side, 8.0 * s, side ? height - 8.0 * s : width - 8.0 * s);
                if (side) { boxes[count].y += (float)shift; tip.y += (float)shift; }
                else { boxes[count].x += (float)shift; tip.x += (float)shift; }
            }
        }
        tips[count] = tip;
        directions[count] = unit;
        body_of[count++] = i;
    }
    /* Place in priority order. A marker that would overlap one already placed
     * (or a page panel) steps along its edge, alternating sides, until it
     * fits: every off-screen planet stays reachable instead of being hidden. */
    static size_t order[SOLAR_SYSTEM_BODY_CAPACITY];
    static bool sides[SOLAR_SYSTEM_BODY_CAPACITY];
    for (size_t k = 0; k < count; ++k) order[k] = k;
    for (size_t a = 1; a < count; ++a)
        for (size_t b = a; b > 0 && boxes[order[b]].priority > boxes[order[b - 1]].priority; --b) {
            size_t t = order[b]; order[b] = order[b - 1]; order[b - 1] = t;
        }
    for (size_t k = 0; k < count; ++k) {
        float tx = tips[k].x - width / 2.0f, ty = tips[k].y - height / 2.0f;
        sides[k] = fabsf(tx) / fmaxf(width / 2.0f - 18.0f * s, 1) >= fabsf(ty) / fmaxf(height / 2.0f - 18.0f * s, 1);
    }
    for (size_t n = 0; n < count; ++n) {
        size_t k = order[n];
        RenderLabelBox start = boxes[k];
        float step = (sides[k] ? start.height : start.width) + 4.0f * s;
        boxes[k].visible = false;
        /* Enough steps to walk the whole edge in both directions. */
        int attempts = 2 * (int)ceilf((sides[k] ? height : width) / step) + 1;
        for (int attempt = 0; attempt < attempts && !boxes[k].visible; ++attempt) {
            float offset = step * (float)((attempt + 1) / 2) * (attempt % 2 ? 1.0f : -1.0f);
            RenderLabelBox trial = start;
            if (sides[k]) trial.y += offset; else trial.x += offset;
            if (trial.x < 4 * s || trial.y < 4 * s || trial.x + trial.width > width - 4 * s || trial.y + trial.height > height - 4 * s)
                continue;
            bool clear = true;
            for (size_t m = 0; m < n && clear; ++m) {
                const RenderLabelBox *o = &boxes[order[m]];
                clear = !o->visible || trial.x >= o->x + o->width || trial.x + trial.width <= o->x
                    || trial.y >= o->y + o->height || trial.y + trial.height <= o->y;
            }
            for (int b = 0; b < blocker_count && clear; ++b)
                clear = trial.x >= blockers[b][0] + blockers[b][2] || trial.x + trial.width <= blockers[b][0]
                    || trial.y >= blockers[b][1] + blockers[b][3] || trial.y + trial.height <= blockers[b][1];
            Vector2 trial_tip = tips[k];
            if (sides[k]) trial_tip.y += offset; else trial_tip.x += offset;
            for (size_t occ = 0; occ < occluders && clear; ++occ) {
                float r = (float)occluder_radius[occ] + 4.0f * s;
                if (render_rect_overlaps_circle(trial.x, trial.y, trial.width, trial.height,
                        occluder_screen[occ].x, occluder_screen[occ].y, r))
                    clear = false;
                if (clear && hypot(trial_tip.x - occluder_screen[occ].x, trial_tip.y - occluder_screen[occ].y) < r)
                    clear = false;
            }
            if (clear) {
                tips[k] = trial_tip;
                boxes[k] = trial;
                boxes[k].visible = true;
            }
        }
    }
    for (size_t k = 0; k < count; ++k) {
        if (!boxes[k].visible) continue;
        const Body *body = &system->bodies[body_of[k]];
        Color color = renderer_body_color(body);
        Color ink = {(unsigned char)((color.r + 2 * 228) / 3), (unsigned char)((color.g + 2 * 222) / 3),
            (unsigned char)((color.b + 2 * 206) / 3), 230};
        /* A chevron pointing out of the view, toward the body. */
        Vector2 u = directions[k], n = {-u.y, u.x}, tip = tips[k];
        Vector2 back = {tip.x - u.x * 8.0f * s, tip.y - u.y * 8.0f * s};
        DrawLineEx((Vector2){back.x + n.x * 5.0f * s, back.y + n.y * 5.0f * s}, tip, 1.5f * s, ink);
        DrawLineEx((Vector2){back.x - n.x * 5.0f * s, back.y - n.y * 5.0f * s}, tip, 1.5f * s, ink);
        DrawRectangleRec((Rectangle){boxes[k].x, boxes[k].y, boxes[k].width, boxes[k].height}, (Color){10, 12, 18, 150});
        DrawTextEx(font, body->name, (Vector2){boxes[k].x + 4 * s, boxes[k].y + 2 * s}, size, spacing, ink);
        add_click_target(boxes[k].x, boxes[k].y, boxes[k].width, boxes[k].height, body_of[k]);
        /* The chevron itself is clickable too. */
        add_click_target(tip.x - 10.0f * s, tip.y - 10.0f * s, 20.0f * s, 20.0f * s, body_of[k]);
    }
}

void renderer_draw_markers(const SolarSystem *system, RenderScaleMode mode, Vec3d origin,
    const RenderResources *resources, Camera3D camera, size_t selected, int hovered)
{
    click_target_count = 0;
    Font font = resources->label_font_ready ? resources->label_font : GetFontDefault();
    draw_scale_bar(font, camera);
    /* Edge markers step past the names in view (labels draw after markers,
     * so last frame's are used): through the telescope a "Sun >" chevron
     * must not land on Ganymede. */
    /* Page panels and the scale bar decide whether a body is under a panel;
     * the canvas caption (the view from Earth's) and labels only make edge
     * markers slide past (Bugbot on #80). */
    panel_blocker_count = blocker_count;
    if (caption_box[2] > 0) {
        for (int c = 0; c < 4; ++c) blockers[blocker_count][c] = caption_box[c];
        ++blocker_count;
    }
    for (int k = 0; k < placed_label_count; ++k)
        for (int c = 0; c < 4; ++c) blockers[blocker_count + k][c] = placed_labels[k][c];
    blocker_count += placed_label_count;
    placed_label_count = 0; /* refilled if labels draw this frame */
    static Vector3 marker_positions[SOLAR_SYSTEM_BODY_CAPACITY];
    size_t body_count = system->body_count < SOLAR_SYSTEM_BODY_CAPACITY ? system->body_count : SOLAR_SYSTEM_BODY_CAPACITY;
    BodyId last_pid = BODY_ID_NONE;
    int last_pidx = -1;
    int selected_parent = -1;
    for (size_t i = 0; i < body_count; ++i) {
        int parent = resolve_parent_hint(system, i, &last_pid, &last_pidx);
        if (i == selected) selected_parent = parent;
        marker_positions[i] = renderer_relative_vector(body_position_with_parent(system, i, mode, parent), origin);
    }
    draw_offscreen_markers(system, mode, marker_positions, selected_parent, font, camera, selected);
    Vector3 forward = unit_vector((Vector3){camera.target.x - camera.position.x, camera.target.y - camera.position.y,
        camera.target.z - camera.position.z}, (Vector3){0, 0, -1});
    double viewport_height = css_viewport_height();
    const float s = pixel_scale;
    for (size_t i = 0; i < body_count; ++i) {
        const Body *body = &system->bodies[i];
        bool is_selected = i == selected, is_hovered = (int)i == hovered;
        if ((int)i == observer_body) continue;
        if (!is_selected && !is_hovered && body->kind != BODY_KIND_PLANET && body->kind != BODY_KIND_DWARF_PLANET) continue;
        Vector3 position = marker_positions[i];
        Vector3 offset = {position.x - camera.position.x, position.y - camera.position.y, position.z - camera.position.z};
        if (offset.x * forward.x + offset.y * forward.y + offset.z * forward.z <= 0) continue;
        double distance = sqrt(offset.x * offset.x + offset.y * offset.y + offset.z * offset.z);
        double radius_px = body->radius_quality == PHYSICAL_UNKNOWN ? 0
            : render_projected_radius_pixels(renderer_body_radius(body, mode), distance, camera.fovy, viewport_height);
        Vector2 at = GetWorldToScreen(position, camera);
        if (is_hovered && !is_selected) {
            /* The body under the pointer: a brighter ring just outside it. */
            float ring = (float)render_hover_ring_radius(radius_px) * s;
            DrawRing(at, ring - 0.75f * s, ring + 0.75f * s, 0, 360, 48, (Color){255, 250, 240, 210});
        } else if (render_body_wants_ring_marker(body->kind, radius_px) && !is_selected) {
            /* A thin ring in the body's colour: findable, but quieter than
             * the dot it surrounds. */
            Color ring = renderer_body_color(body);
            ring.a = 120;
            DrawRing(at, (float)(RENDER_RING_MARKER_RADIUS_PIXELS - 0.6) * s,
                (float)(RENDER_RING_MARKER_RADIUS_PIXELS + 0.6) * s, 0, 360, 40, ring);
        }
        if (is_selected && render_selection_wants_brackets(radius_px)) {
            /* Four amber corner brackets, the instrument's one accent colour
             * (DESIGN.md), outside the drawn disc at every zoom. */
            float half = (float)render_selection_bracket_half_size(radius_px) * s;
            float arm = fminf(9.0f * s, half * 0.45f);
            const Color amber = {240, 200, 120, 235};
            for (int corner = 0; corner < 4; ++corner) {
                float sx = corner & 1 ? 1.0f : -1.0f, sy = corner & 2 ? 1.0f : -1.0f;
                Vector2 tip = {at.x + sx * half, at.y + sy * half};
                DrawLineEx(tip, (Vector2){tip.x - sx * arm, tip.y}, 1.5f * s, amber);
                DrawLineEx(tip, (Vector2){tip.x, tip.y - sy * arm}, 1.5f * s, amber);
            }
        }
    }
}

int renderer_pick_body(const SolarSystem *system, RenderScaleMode mode, Vec3d origin, Camera3D camera, Vector2 pointer)
{
    static RenderPickCandidate candidates[SOLAR_SYSTEM_BODY_CAPACITY];
    Vector3 forward = unit_vector((Vector3){camera.target.x - camera.position.x, camera.target.y - camera.position.y,
        camera.target.z - camera.position.z}, (Vector3){0, 0, -1});
    double viewport_height = css_viewport_height();
    size_t count = system->body_count < SOLAR_SYSTEM_BODY_CAPACITY ? system->body_count : SOLAR_SYSTEM_BODY_CAPACITY;
    BodyId last_pid = BODY_ID_NONE;
    int last_pidx = -1;
    for (size_t i = 0; i < count; ++i) {
        const Body *body = &system->bodies[i];
        /* The static slot must be overwritten, not skipped: a stale entry
         * from an earlier frame would make the observer pickable (Bugbot). */
        if ((int)i == observer_body) { candidates[i] = (RenderPickCandidate){.kind = body->kind, .in_front = false}; continue; }
        int parent = mode == RENDER_SCALE_REAL && !morphing(mode) ? -1 : resolve_parent_hint(system, i, &last_pid, &last_pidx);
        Vector3 position = renderer_relative_vector(body_position_with_parent(system, i, mode, parent), origin);
        Vector3 offset = {position.x - camera.position.x, position.y - camera.position.y, position.z - camera.position.z};
        bool in_front = offset.x * forward.x + offset.y * forward.y + offset.z * forward.z > 0;
        Vector2 at = in_front ? GetWorldToScreen(position, camera) : (Vector2){0, 0};
        double distance = sqrt(offset.x * offset.x + offset.y * offset.y + offset.z * offset.z);
        float radius = body->radius_quality == PHYSICAL_UNKNOWN ? 0
            : (float)render_projected_radius_pixels(renderer_body_radius(body, mode), distance, camera.fovy, viewport_height);
        /* Picking works in CSS pixels, like its slop. */
        candidates[i] = (RenderPickCandidate){at.x / pixel_scale, at.y / pixel_scale, radius, body->kind, in_front};
    }
    return render_pick_body(candidates, count, pointer.x / pixel_scale, pointer.y / pixel_scale);
}

/* Everything the drawing phases share in one frame, computed once: camera
 * geometry, the light source, and each body's camera-relative position,
 * drawn radius and distance. */
typedef struct FrameContext {
    const SolarSystem *system;
    const BodyTrails *trails;
    const RenderResources *resources;
    const RenderView *view;
    RenderScaleMode mode;
    RenderTrailFrame trail_frame;
    Vec3d origin;
    Camera3D camera;
    Vector3 forward;
    double camera_distance, viewport_height;
    int star; /* index of the light source, or -1 (lit from the camera) */
    Vector3 star_position;
    RenderFrameCache cache;
    Vector3 position[SOLAR_SYSTEM_BODY_CAPACITY];
    float radius[SOLAR_SYSTEM_BODY_CAPACITY];
    float visual_radius[SOLAR_SYSTEM_BODY_CAPACITY];
    double distance[SOLAR_SYSTEM_BODY_CAPACITY];
    float dot_size[SOLAR_SYSTEM_BODY_CAPACITY];
    unsigned char behind[SOLAR_SYSTEM_BODY_CAPACITY];
    unsigned char draws_as_dot[SOLAR_SYSTEM_BODY_CAPACITY];
    size_t known_bodies[SOLAR_SYSTEM_BODY_CAPACITY];
    size_t known_body_count;
} FrameContext;

static bool body_draws_as_dot(const FrameContext *ctx, size_t i, float *dot_size_out);

static void frame_context_build(FrameContext *ctx)
{
    Camera3D camera = ctx->view->camera;
    ctx->camera = camera;
    Vector3 to_camera = {camera.position.x - camera.target.x, camera.position.y - camera.target.y, camera.position.z - camera.target.z};
    ctx->camera_distance = sqrt(to_camera.x * to_camera.x + to_camera.y * to_camera.y + to_camera.z * to_camera.z);
    ctx->forward = unit_vector((Vector3){-to_camera.x, -to_camera.y, -to_camera.z}, (Vector3){0, 0, -1});
    ctx->viewport_height = css_viewport_height();
    renderer_frame_cache_build(&ctx->cache, ctx->system, ctx->mode);
    ctx->star = -1;
    ctx->known_body_count = 0;
    size_t count = ctx->system->body_count < SOLAR_SYSTEM_BODY_CAPACITY ? ctx->system->body_count : SOLAR_SYSTEM_BODY_CAPACITY;
    for (size_t i = 0; i < count; ++i) {
        const Body *body = &ctx->system->bodies[i];
        ctx->position[i] = renderer_relative_vector(ctx->cache.position[i], ctx->origin);
        ctx->radius[i] = renderer_body_radius(body, ctx->mode);
        ctx->visual_radius[i] = visual_radius_from(body, ctx->mode, ctx->radius[i]);
        Vector3 d = {ctx->position[i].x - camera.position.x, ctx->position[i].y - camera.position.y, ctx->position[i].z - camera.position.z};
        ctx->distance[i] = sqrt(d.x * d.x + d.y * d.y + d.z * d.z);
        double depth = d.x * ctx->forward.x + d.y * ctx->forward.y + d.z * ctx->forward.z;
        ctx->behind[i] = depth < -(double)ctx->visual_radius[i] ? 1 : 0;
        float ds = 0.0f;
        ctx->draws_as_dot[i] = !ctx->behind[i] && (int)i != observer_body && body_draws_as_dot(ctx, i, &ds) ? 1 : 0;
        ctx->dot_size[i] = ds;
        if (ctx->star < 0 && body->kind == BODY_KIND_STAR) ctx->star = (int)i;
        if (body->kind != BODY_KIND_STAR && body->radius_quality != PHYSICAL_UNKNOWN)
            ctx->known_bodies[ctx->known_body_count++] = i;
    }
    /* Lessons without a star (the two-sphere contact demo) are lit from the camera. */
    ctx->star_position = ctx->star >= 0 ? ctx->position[ctx->star] : camera.position;
}

/* Camera position relative to body i's drawn centre, subtracted in double
 * before float cast so View from Earth and Real Scale keep full precision. */
static Vector3 body_view_local(const FrameContext *ctx, size_t i)
{
    Vec3d camera_world = vec3d_add(ctx->origin, (Vec3d){ctx->camera.position.x, ctx->camera.position.y, ctx->camera.position.z});
    Vec3d vl = vec3d_sub(camera_world, ctx->cache.position[i]);
    return (Vector3){(float)vl.x, (float)vl.y, (float)vl.z};
}

static bool body_behind_camera(const FrameContext *ctx, size_t i, float extent)
{
    Vector3 position = ctx->position[i];
    Vector3 offset = {position.x - ctx->camera.position.x, position.y - ctx->camera.position.y, position.z - ctx->camera.position.z};
    double depth = offset.x * ctx->forward.x + offset.y * ctx->forward.y + offset.z * ctx->forward.z;
    return depth < -(double)extent;
}

static bool frustum_culls_sphere(const RenderFrustum *frustum, Vec3d center, double radius)
{
    double x = center.x - frustum->apex.x, y = center.y - frustum->apex.y, z = center.z - frustum->apex.z;
    for (int k = 0; k < 4; ++k) {
        const Vec3d *n = &frustum->normal[k];
        if (x * n->x + y * n->y + z * n->z > radius) return true;
    }
    return false;
}

/* Unit vector from body i toward the light source. */
static Vector3 light_toward_star(const FrameContext *ctx, size_t i)
{
    Vector3 p = ctx->position[i];
    return unit_vector((Vector3){ctx->star_position.x - p.x, ctx->star_position.y - p.y, ctx->star_position.z - p.z},
        (Vector3){0, 1, 0});
}

static double body_pixels(const FrameContext *ctx, size_t i, float radius)
{
    return render_projected_radius_pixels(radius, ctx->distance[i], ctx->camera.fovy, ctx->viewport_height);
}

/* Orbit guides (SPEC A107): each body's osculating two-body ellipse about
 * its parent, from this frame's SI state. Presentation only; nothing here is
 * stored or fed back. The polyline starts at the body's own eccentric anomaly
 * so a vertex sits exactly on the body, and E advances by a fixed rotation
 * (two multiplies per vertex instead of cos/sin). When the camera is close to
 * the orbit, an even step would leave long chords that visibly miss the body,
 * so the spacing is cubic in the parameter: dense at the body, coarse on the
 * far side, which is also farthest from the camera. */
typedef struct GuideDisc {
    size_t body;
    Vec3d center, dir;
    double radius, distance, sin_limit_sq;
} GuideDisc;

static inline float crossing_disc_fade(Vec3d point, Vec3d camera, const GuideDisc *discs, size_t count, size_t skip_body)
{
    float fade = 1.0f;
    for (size_t d = 0; d < count; ++d) {
        if (discs[d].body == skip_body) continue;
        Vec3d to_point = vec3d_sub(point, camera);
        double along = vec3d_dot(to_point, discs[d].dir);
        if (along <= 0.0 || along >= discs[d].distance) continue;
        double len2 = vec3d_dot(to_point, to_point);
        double perp2 = len2 - along * along;
        if (perp2 >= len2 * discs[d].sin_limit_sq) continue;
        float f = render_own_disc_fade(point, camera, discs[d].center, discs[d].radius);
        if (f < fade) fade = f;
        if (fade <= 0.0f) return 0.0f;
    }
    return fade;
}

static inline unsigned orbit_frustum_outcode(const RenderFrustum *frustum, Vec3d point)
{
    double x = point.x - frustum->apex.x, y = point.y - frustum->apex.y, z = point.z - frustum->apex.z;
    unsigned code = 0;
    for (unsigned k = 0; k < 4; ++k) {
        const Vec3d *n = &frustum->normal[k];
        if (x * n->x + y * n->y + z * n->z > 0.0) code |= 1u << k;
    }
    return code;
}

static void draw_orbit_guides(const FrameContext *ctx)
{
    const SolarSystem *system = ctx->system;
    Vec3d camera_world = vec3d_add(ctx->origin, (Vec3d){ctx->camera.position.x, ctx->camera.position.y, ctx->camera.position.z});
    double aspect = render_aspect();
    RenderFrustum view = render_frustum(camera_world,
        (Vec3d){ctx->forward.x, ctx->forward.y, ctx->forward.z},
        (Vec3d){ctx->camera.up.x, ctx->camera.up.y, ctx->camera.up.z}, ctx->camera.fovy,
        aspect, 0.05);
    /* Corner rays of the widened view pyramid, used to cull orbits whose inner
     * radius strictly encloses the pyramid slice through their orbital plane. */
    const double pi = 3.14159265358979323846;
    double safe_fovy = ctx->camera.fovy > 0.0 && ctx->camera.fovy < 180.0 ? ctx->camera.fovy : 45.0;
    double tan_y = tan(safe_fovy * pi / 360.0) * 1.05;
    double tan_x = tan_y * aspect;
    Vec3d fwd_v = {ctx->forward.x, ctx->forward.y, ctx->forward.z};
    Vec3d up_v = {ctx->camera.up.x, ctx->camera.up.y, ctx->camera.up.z};
    Vec3d side_v = vec3d_cross(fwd_v, up_v);
    double side_len = vec3d_length(side_v);
    if (!(side_len > 0.0)) {
        side_v = vec3d_cross(fwd_v, fabs(fwd_v.y) < 0.9 ? (Vec3d){0, 1, 0} : (Vec3d){1, 0, 0});
        side_len = vec3d_length(side_v);
    }
    Vec3d right_v = side_len > 0.0 ? vec3d_scale(side_v, 1.0 / side_len) : (Vec3d){1, 0, 0};
    Vec3d true_up_v = vec3d_cross(right_v, fwd_v);
    Vec3d corner_rays[4] = {
        vec3d_add(fwd_v, vec3d_add(vec3d_scale(right_v, -tan_x), vec3d_scale(true_up_v, -tan_y))),
        vec3d_add(fwd_v, vec3d_add(vec3d_scale(right_v,  tan_x), vec3d_scale(true_up_v, -tan_y))),
        vec3d_add(fwd_v, vec3d_add(vec3d_scale(right_v,  tan_x), vec3d_scale(true_up_v,  tan_y))),
        vec3d_add(fwd_v, vec3d_add(vec3d_scale(right_v, -tan_x), vec3d_scale(true_up_v,  tan_y))),
    };

    /* Large on-screen body discs (radius >= 8 CSS px): fade sibling/parent
     * orbit guides that cross in front of a framed planet or moon disc. */
    GuideDisc discs[16];
    size_t disc_count = 0;
    for (size_t j = 0; j < system->body_count && j < SOLAR_SYSTEM_BODY_CAPACITY && disc_count < 16; ++j) {
        const Body *other = &system->bodies[j];
        if ((int)j == observer_body || other->radius_quality == PHYSICAL_UNKNOWN) continue;
        Vec3d pos = ctx->cache.position[j];
        Vec3d to = vec3d_sub(pos, camera_world);
        double dist = vec3d_length(to);
        if (!(dist > ctx->radius[j])) continue;
        if (vec3d_dot(to, fwd_v) <= 0.0) continue;
        if (render_projected_radius_pixels(ctx->radius[j], dist, ctx->camera.fovy, ctx->viewport_height) < 8.0) continue;
        double sin_lim = 1.6 * ctx->radius[j] / dist;
        discs[disc_count++] = (GuideDisc){j, pos, vec3d_scale(to, 1.0 / dist), ctx->radius[j], dist, sin_lim * sin_lim};
    }
    bool scale_morph = morphing(ctx->mode);
    rlBegin(RL_LINES);
    for (size_t i = 0; i < system->body_count && i < SOLAR_SYSTEM_BODY_CAPACITY; ++i) {
        const Body *body = &system->bodies[i];
        int parent_index = ctx->cache.parent[i];
        if (body->kind == BODY_KIND_STAR || parent_index < 0 || (int)i == observer_body) continue;
        const Body *parent = &system->bodies[parent_index];
        Vec3d r = vec3d_sub(body->position_m, parent->position_m);
        Vec3d v = vec3d_sub(body->velocity_mps, parent->velocity_mps);
        RenderOrbitGuide guide;
        if (!render_orbit_guide(r, v, SOLAR_G * (parent->mass_kg + body->mass_kg), &guide)) continue;

        /* Screen size: the semi-major axis at the parent's distance, scaled
         * by how far the illustrative view spreads this body from its parent. */
        Vec3d parent_render = ctx->cache.position[parent_index];
        double true_distance = meters_to_render_units(vec3d_length(r));
        double drawn_distance = vec3d_length(vec3d_sub(ctx->cache.position[i], parent_render));
        double spread_factor = true_distance > 0 ? drawn_distance / true_distance : 1.0;
        double a_units = meters_to_render_units(guide.semi_major_m) * spread_factor;
        double parent_distance = fmax(vec3d_length(vec3d_sub(parent_render, camera_world)), 1e-12);
        double a_pixels = render_projected_radius_pixels(a_units, parent_distance, ctx->camera.fovy, ctx->viewport_height);
        /* Faint guides (moons of unknown size, hundreds in the Saturn and
         * Jupiter families) are drawn at half detail: at 7% opacity a
         * coarser chord is invisible, and they dominate the vertex count. */
        bool faint = body->radius_quality == PHYSICAL_UNKNOWN && i != ctx->view->selected;
        int segments = a_pixels >= RENDER_ORBIT_GUIDE_MIN_PIXELS ? render_orbit_guide_segments(faint
            ? fmax(a_pixels * 0.5, RENDER_ORBIT_GUIDE_MIN_PIXELS) : a_pixels) : 0;
        if (!segments) continue;

        bool spread = ctx->mode != RENDER_SCALE_REAL && !(body->kind != BODY_KIND_MOON && parent->kind == BODY_KIND_STAR);
        /* Illustrative spreading pushes every moon out by its clearance
         * (A135), so every guide follows it. The clearance depends on the
         * distance only where an orbit crosses a ring edge; otherwise it is
         * one number for the whole orbit. The Moon's eightfold expansion
         * keeps the full per-vertex form. */
        double clearance = -1.0;
        double min_clearance = 0.0, max_clearance = 0.0;
        if (spread) {
            double apoapsis = meters_to_render_units(guide.semi_major_m * (1.0 + guide.eccentricity));
            double at_apoapsis = satellite_clearance(body, parent, apoapsis, ctx->mode);
            min_clearance = at_apoapsis;
            max_clearance = at_apoapsis;
            if (body->id != BODY_ID_MOON) {
                double periapsis = meters_to_render_units(guide.semi_major_m * (1.0 - guide.eccentricity));
                double at_periapsis = satellite_clearance(body, parent, periapsis, ctx->mode);
                if (at_periapsis < min_clearance) min_clearance = at_periapsis;
                if (at_periapsis > max_clearance) max_clearance = at_periapsis;
                /* Equal unless the orbit crosses a ring edge, where the two
                 * differ by a whole ring extent; the tolerance only absorbs
                 * rounding. */
                if (fabs(at_periapsis - at_apoapsis) <= 1e-9 * at_periapsis) clearance = at_periapsis;
            }
        }
        /* Frustum-cull the bounding sphere and oriented orbital rectangle
         * before trig, colour/fade evaluation, and vertex emission. */
        double apo_true = meters_to_render_units(guide.semi_major_m * (1.0 + guide.eccentricity));
        double spread_mult = spread ? render_moon_spread_factor(parent->id) : 1.0;
        double bound_r = fmax(a_units * (1.0 + guide.eccentricity),
            spread ? apo_true * spread_mult + fmax(max_clearance, drawn_distance) : apo_true);
        if (frustum_culls_sphere(&view, parent_render, bound_r)) continue;
        double a_true = meters_to_render_units(guide.semi_major_m);
        double b_true = meters_to_render_units(guide.semi_minor_m);
        Vec3d parent_delta = {0.0, 0.0, 0.0};
        double parent_shift = 0.0;
        if (!scale_morph && (!spread || body->id != BODY_ID_MOON)) {
            Vec3d parent_raw_render = meters_vec_to_render_vec3d(parent->position_m);
            parent_delta = vec3d_sub(parent_raw_render, parent_render);
            parent_shift = vec3d_length(parent_delta);
            double pad_units = (spread ? max_clearance : 0.0) + parent_shift * spread_mult;
            if (render_frustum_culls_ellipse(&view, parent_render, guide.periapsis, guide.ahead,
                a_true, b_true, guide.eccentricity, spread_mult, pad_units)) continue;
        }
        double peri_min = a_true * (1.0 - guide.eccentricity) * spread_mult
            + (spread ? min_clearance : 0.0) - parent_shift * spread_mult;
        if (!scale_morph && (!spread || body->id != BODY_ID_MOON) && peri_min > 0.0) {
            /* If the entire view pyramid slices the orbital plane strictly
             * inside the orbit's inner radius, no segment can cross the view. */
            double hole_r = peri_min * 0.90;
            double hole_r2 = hole_r * hole_r;
            Vec3d plane_n = vec3d_cross(guide.periapsis, guide.ahead);
            double d0 = vec3d_dot(vec3d_sub(camera_world, parent_render), plane_n);
            if (d0 != 0.0) {
                bool inside_hole = true;
                for (int rc = 0; rc < 4; ++rc) {
                    double rn = vec3d_dot(corner_rays[rc], plane_n);
                    if (d0 * rn >= 0.0) { inside_hole = false; break; }
                    double t = -d0 / rn;
                    Vec3d q = vec3d_add(camera_world, vec3d_scale(corner_rays[rc], t));
                    Vec3d dq = vec3d_sub(q, parent_render);
                    if (vec3d_dot(dq, dq) >= hole_r2) { inside_hole = false; break; }
                }
                if (inside_hole) continue;
            }
        }

        /* When zoomed onto an inner moon (e.g. Pan), distant irregular moons
         * around the same parent have a huge a_units / parent_distance, yet the
         * moons themselves sit far off-screen. Only use dense u^3 cubic
         * sampling when the body sits in/near view and close to the camera;
         * off-screen faint unknown-radius moons also drop to a coarse curve. */
        bool body_near_view = !frustum_culls_sphere(&view, ctx->cache.position[i],
            fmax((double)ctx->radius[i] * 8.0, 0.05 * a_units));
        if (faint && !body_near_view && segments > 48) segments = 48;

        /* Planets read first, then dwarf planets and moons; markers of
         * unknown size (mostly tiny irregular moons) stay faint, so a 291-moon
         * family is a haze of paths, not a scribble. Small guides fade in. */
        float alpha = body->kind == BODY_KIND_PLANET ? 0.34f : body->kind == BODY_KIND_DWARF_PLANET ? 0.28f
            : body->radius_quality == PHYSICAL_UNKNOWN ? 0.07f : 0.22f;
        if (i == ctx->view->selected) alpha = 0.5f;
        alpha *= (float)fmin(1.0, (a_pixels - RENDER_ORBIT_GUIDE_MIN_PIXELS) / 24.0 + 0.15);
        alpha *= render_edge_on_fade(vec3d_cross(guide.periapsis, guide.ahead), vec3d_sub(parent_render, camera_world));
        Color color = renderer_body_color(body);

        /* Pre-filter large discs to only those whose fade cone and depth range
         * can intersect this orbit's bounding shell around its parent. */
        Vec3d own_center = ctx->cache.position[i];
        double own_radius = body->radius_quality == PHYSICAL_UNKNOWN ? 0 : ctx->radius[i];
        bool own_fade = own_radius > 0 && body_pixels(ctx, i, ctx->radius[i]) >= 3.0;
        GuideDisc orbit_discs[16];
        size_t orbit_disc_count = 0;
        double orbit_min_disc_r2 = own_fade ? own_radius * own_radius : 1e30;
        if (disc_count > 0) {
            Vec3d to_orbit = vec3d_sub(parent_render, camera_world);
            double to_orbit_len2 = vec3d_dot(to_orbit, to_orbit);
            double min_cam_dist = fmax(peri_min - parent_distance, 0.0);
            for (size_t d = 0; d < disc_count; ++d) {
                if (discs[d].body == i) continue;
                double orbit_along = vec3d_dot(to_orbit, discs[d].dir);
                if (orbit_along - bound_r >= discs[d].distance || orbit_along + bound_r <= 0.0) continue;
                if (discs[d].sin_limit_sq < 0.9) {
                    double cos_lim = sqrt(1.0 - discs[d].sin_limit_sq);
                    if (min_cam_dist * cos_lim >= discs[d].distance) continue;
                    double perp2 = fmax(to_orbit_len2 - orbit_along * orbit_along, 0.0);
                    double max_along = fmin(discs[d].distance, orbit_along + bound_r);
                    double tan_lim = sqrt(discs[d].sin_limit_sq) / cos_lim;
                    double allow = bound_r + max_along * tan_lim;
                    if (perp2 > allow * allow) continue;
                }
                orbit_discs[orbit_disc_count++] = discs[d];
                double r2 = discs[d].radius * discs[d].radius;
                if (r2 < orbit_min_disc_r2) orbit_min_disc_r2 = r2;
            }
        }
        bool has_disc_fade = own_fade || orbit_disc_count > 0;

        /* The body's eccentric anomaly from its perifocal coordinates:
         * x = a (cos E - e), y = b sin E. */
        double cos0 = vec3d_dot(r, guide.periapsis) / guide.semi_major_m + guide.eccentricity;
        double sin0 = vec3d_dot(r, guide.ahead) / guide.semi_minor_m;
        double norm = hypot(cos0, sin0);
        cos0 = norm > 0 ? cos0 / norm : 1.0;
        sin0 = norm > 0 ? sin0 / norm : 0.0;
        double e0 = atan2(sin0, cos0);
        double body_a_pixels = render_projected_radius_pixels(a_units,
            fmax((double)ctx->distance[i], 1e-12), ctx->camera.fovy, ctx->viewport_height);
        bool close = a_pixels > 2500.0 && body_near_view
            && (body_a_pixels > 2500.0 || (double)ctx->distance[i] < 0.25 * a_units);
        double step_cos = cos(2 * pi / segments), step_sin = sin(2 * pi / segments);
        /* Close-up cubic loop starts at u = -1 (E = e0 - pi, opposite side). */
        double c = close ? -cos0 : cos0, s = close ? -sin0 : sin0;
        bool fast_vertex = !scale_morph && body->id != BODY_ID_MOON && (!spread || clearance >= 0.0);
        Vec3d u_axis = vec3d_scale(guide.periapsis, a_true);
        Vec3d v_axis = vec3d_scale(guide.ahead, b_true);
        double ecc = guide.eccentricity;
        double fast_clear = clearance >= 0.0 ? clearance : 0.0;

        Vec3d previous;
        if (fast_vertex) {
            double ce = c - ecc;
            Vec3d rel = {parent_delta.x + u_axis.x * ce + v_axis.x * s,
                parent_delta.y + u_axis.y * ce + v_axis.y * s,
                parent_delta.z + u_axis.z * ce + v_axis.z * s};
            if (spread) {
                double d_rel = sqrt(rel.x * rel.x + rel.y * rel.y + rel.z * rel.z);
                if (d_rel > 0.0) {
                    double sc = (d_rel * spread_mult + fast_clear) / d_rel;
                    rel.x *= sc; rel.y *= sc; rel.z *= sc;
                }
            }
            previous = (Vec3d){parent_render.x + rel.x, parent_render.y + rel.y, parent_render.z + rel.z};
        } else {
            previous = orbit_guide_vertex(system, parent_index, body, parent, parent_render,
                render_orbit_guide_point(&guide, c, s), ctx->mode, spread, clearance);
        }
        unsigned previous_code = orbit_frustum_outcode(&view, previous);
        bool prev_fade_valid = false;
        float previous_fade = 1.0f;
        for (int k = 1; k <= segments; ++k) {
            if (close) {
                /* u in [-1, 1] around the orbit; E - E0 = pi u^3 is dense at the
                 * body (u = 0, the two ends meet on the far side). */
                double u = -1.0 + 2.0 * k / segments;
                double e = e0 + pi * u * u * u;
                c = cos(e); s = sin(e);
            } else {
                double next_c = c * step_cos - s * step_sin;
                s = s * step_cos + c * step_sin;
                c = next_c;
            }
            Vec3d point;
            if (fast_vertex) {
                double ce = c - ecc;
                Vec3d rel = {parent_delta.x + u_axis.x * ce + v_axis.x * s,
                    parent_delta.y + u_axis.y * ce + v_axis.y * s,
                    parent_delta.z + u_axis.z * ce + v_axis.z * s};
                if (spread) {
                    double d_rel = sqrt(rel.x * rel.x + rel.y * rel.y + rel.z * rel.z);
                    if (d_rel > 0.0) {
                        double sc = (d_rel * spread_mult + fast_clear) / d_rel;
                        rel.x *= sc; rel.y *= sc; rel.z *= sc;
                    }
                }
                point = (Vec3d){parent_render.x + rel.x, parent_render.y + rel.y, parent_render.z + rel.z};
            } else {
                point = orbit_guide_vertex(system, parent_index, body, parent, parent_render,
                    render_orbit_guide_point(&guide, c, s), ctx->mode, spread, clearance);
            }
            unsigned code = orbit_frustum_outcode(&view, point);
            if (!(code & previous_code)) {
                if (has_disc_fade && !prev_fade_valid) {
                    previous_fade = own_fade ? render_own_disc_fade(previous, camera_world, own_center, own_radius) : 1.0f;
                    if (orbit_disc_count > 0 && previous_fade > 0.0f)
                        previous_fade = fminf(previous_fade, crossing_disc_fade(previous, camera_world, orbit_discs, orbit_disc_count, i));
                }
                float fade = 1.0f;
                if (has_disc_fade) {
                    fade = own_fade ? render_own_disc_fade(point, camera_world, own_center, own_radius) : 1.0f;
                    if (orbit_disc_count > 0 && fade > 0.0f)
                        fade = fminf(fade, crossing_disc_fade(point, camera_world, orbit_discs, orbit_disc_count, i));
                }
                bool check_mid = false;
                if (has_disc_fade) {
                    Vec3d seg = vec3d_sub(point, previous);
                    check_mid = previous_fade < 1.0f || fade < 1.0f || vec3d_dot(seg, seg) > orbit_min_disc_r2;
                }
                if (check_mid) {
                    Vec3d mid = vec3d_scale(vec3d_add(previous, point), 0.5);
                    float mid_fade = own_fade ? render_own_disc_fade(mid, camera_world, own_center, own_radius) : 1.0f;
                    if (orbit_disc_count > 0 && mid_fade > 0.0f)
                        mid_fade = fminf(mid_fade, crossing_disc_fade(mid, camera_world, orbit_discs, orbit_disc_count, i));
                    if (previous_fade > 0.0f || mid_fade > 0.0f) {
                        line_vertex(renderer_relative_vector(previous, ctx->origin), color, alpha * previous_fade);
                        line_vertex(renderer_relative_vector(mid, ctx->origin), color, alpha * mid_fade);
                    }
                    if (mid_fade > 0.0f || fade > 0.0f) {
                        line_vertex(renderer_relative_vector(mid, ctx->origin), color, alpha * mid_fade);
                        line_vertex(renderer_relative_vector(point, ctx->origin), color, alpha * fade);
                    }
                } else if (previous_fade > 0.0f || fade > 0.0f) {
                    line_vertex(renderer_relative_vector(previous, ctx->origin), color, alpha * previous_fade);
                    line_vertex(renderer_relative_vector(point, ctx->origin), color, alpha * fade);
                }
                previous_fade = fade;
                prev_fade_valid = has_disc_fade;
            } else {
                prev_fade_valid = false;
            }
            previous = point;
            previous_code = code;
        }
    }
    rlEnd();
}

/* Small-body cloud (SPEC A121): the GPU moves every sampled body along its
 * heliocentric conic for today's date (see the vertex shader); here only the
 * Sun's place, the scale and the time are set. Additive, depth-tested, no
 * depth writes: planets hide what lies behind them. Presentation only. */
static void draw_belt(const FrameContext *ctx)
{
    const RenderResources *resources = ctx->resources;
    if (ctx->star < 0 || !resources->belt_mesh_count) return;
    float au = meters_to_render_units(SOLAR_AU_METERS);
    /* In CSS pixels, like every other budget, so HiDPI does not change it. */
    float focal = (float)(ctx->viewport_height / (2.0 * tan(ctx->camera.fovy * DEG2RAD / 2.0)));
    Vec3d camera_world = vec3d_add(ctx->origin, (Vec3d){ctx->camera.position.x, ctx->camera.position.y, ctx->camera.position.z});
    Vec3d sun_world = ctx->cache.position[ctx->star];
    RenderFrustum view = render_frustum(camera_world,
        (Vec3d){ctx->forward.x, ctx->forward.y, ctx->forward.z},
        (Vec3d){ctx->camera.up.x, ctx->camera.up.y, ctx->camera.up.z}, ctx->camera.fovy,
        render_aspect(), 0.05);
    double sun_along = vec3d_dot(vec3d_sub(sun_world, camera_world),
        (Vec3d){ctx->forward.x, ctx->forward.y, ctx->forward.z});

    bool prepared = false;
    for (int k = 0; k < resources->belt_mesh_count; ++k) {
        const Mesh *mesh = &resources->belt_meshes[k];
        float max_apo_au = 0.0f, max_a_au = 0.0f;
        if (render_belt_get_mesh_bounds(mesh->vaoId, mesh->indices, &max_apo_au, &max_a_au)) {
            double bound_r = (double)max_apo_au * (double)au * 1.005;
            if (frustum_culls_sphere(&view, sun_world, bound_r)) continue;
            if (sun_along > bound_r) {
                double min_w = (sun_along - bound_r) * 0.999;
                if ((double)max_a_au * (double)au * (double)focal / min_w <= 24.9) continue;
            }
        }
        if (!prepared) {
            float days = (float)ctx->view->days_since_epoch;
            float sun[3] = {ctx->star_position.x, ctx->star_position.y, ctx->star_position.z};
            float viewport[2] = {(float)GetRenderWidth(), (float)GetRenderHeight()};
            float size = 1.4f * pixel_scale;
            SetShaderValue(resources->belt_shader, resources->loc_belt_days, &days, SHADER_UNIFORM_FLOAT);
            SetShaderValue(resources->belt_shader, resources->loc_belt_sun, sun, SHADER_UNIFORM_VEC3);
            SetShaderValue(resources->belt_shader, resources->loc_belt_au, &au, SHADER_UNIFORM_FLOAT);
            SetShaderValue(resources->belt_shader, resources->loc_belt_viewport, viewport, SHADER_UNIFORM_VEC2);
            SetShaderValue(resources->belt_shader, resources->loc_belt_size, &size, SHADER_UNIFORM_FLOAT);
            SetShaderValue(resources->belt_shader, resources->loc_belt_focal, &focal, SHADER_UNIFORM_FLOAT);
            rlDrawRenderBatchActive();
            prepared = true;
        }
        DrawMesh(*mesh, resources->belt_material, (Matrix){1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1});
    }
}

/* Phase 1. Milky Way backdrop: a huge inside-out sphere centred on the camera,
 * drawn first without writing depth, so everything else draws over it and it
 * never moves as the camera translates (stars are effectively at infinity).
 * It is a real all-sky map, oriented into simulation axes (SPEC A117). */
/* Constellation lines (SPEC A124) on a sphere just inside the sky's, centred
 * on the camera like it, so they sit on the map's stars at infinity. The 743
 * unit endpoint pairs are constant and cached once (avoiding 17,832 trig calls
 * per frame). */
#define CONSTELLATION_CACHE_CAPACITY 1024
static void draw_constellations(const FrameContext *ctx)
{
    static Vector3 unit[CONSTELLATION_CACHE_CAPACITY * 2];
    static size_t count;
    static bool ready;
    if (!ready) {
        size_t total = render_constellation_count();
        count = total < CONSTELLATION_CACHE_CAPACITY ? total : CONSTELLATION_CACHE_CAPACITY;
        for (size_t k = 0; k < count; ++k) {
            Vec3d a, b;
            render_constellation_segment(k, &a, &b);
            unit[k * 2 + 0] = (Vector3){(float)a.x, (float)a.y, (float)a.z};
            unit[k * 2 + 1] = (Vector3){(float)b.x, (float)b.y, (float)b.z};
        }
        ready = true;
    }
    const float radius = ctx->view->far_plane * 0.45f;
    const Vector3 c = ctx->camera.position;
    const Vector3 f = ctx->forward;
    rlBegin(RL_LINES);
    rlColor4ub(120, 150, 205, 70);
    for (size_t k = 0; k < count; ++k) {
        Vector3 a = unit[k * 2 + 0], b = unit[k * 2 + 1];
        /* Segments wholly behind the camera hemisphere can never enter view. */
        if (a.x * f.x + a.y * f.y + a.z * f.z <= 0.0f && b.x * f.x + b.y * f.y + b.z * f.z <= 0.0f) continue;
        rlVertex3f(c.x + radius * a.x, c.y + radius * a.y, c.z + radius * a.z);
        rlVertex3f(c.x + radius * b.x, c.y + radius * b.y, c.z + radius * b.z);
    }
    rlEnd();
    rlDrawRenderBatchActive();
}

/* Catalogue stars (SPEC A165) and telescopic faint stars (C9) on a sphere
 * around the eye, just inside the constellation lines; added to the sky map,
 * whose own stars are blurred at a few pixels per degree, they keep every star
 * a sharp point at any zoom. Faint stars (6.0 < V <= 8.0) draw ONLY below 15 deg
 * vertical field so wide scenes keep the 921-star 60 fps budget. */
static void draw_stars(const FrameContext *ctx)
{
    const RenderResources *resources = ctx->resources;
    if (!resources->star_shader.id || !resources->star_mesh.vertexCount) return;
    float eye[3] = {ctx->camera.position.x, ctx->camera.position.y, ctx->camera.position.z};
    float radius = ctx->view->far_plane * 0.44f;
    float viewport[2] = {(float)GetRenderWidth(), (float)GetRenderHeight()};
    float star_gain = ctx->camera.fovy < 15.0f
        ? 1.0f + 2.5f * fminf(1.0f, (15.0f - ctx->camera.fovy) / 13.0f)
        : 1.0f;
    SetShaderValue(resources->star_shader, resources->loc_star_eye, eye, SHADER_UNIFORM_VEC3);
    SetShaderValue(resources->star_shader, resources->loc_star_radius, &radius, SHADER_UNIFORM_FLOAT);
    SetShaderValue(resources->star_shader, resources->loc_star_viewport, viewport, SHADER_UNIFORM_VEC2);
    SetShaderValue(resources->star_shader, resources->loc_star_pixel_scale, &pixel_scale, SHADER_UNIFORM_FLOAT);
    if (resources->loc_star_gain >= 0)
        SetShaderValue(resources->star_shader, resources->loc_star_gain, &star_gain, SHADER_UNIFORM_FLOAT);
    /* The table is brightest first: draw the prefix the field calls for. */
    Mesh stars = resources->star_mesh;
    stars.triangleCount = (int)(render_star_draw_count(ctx->camera.fovy) * 2);
    rlDrawRenderBatchActive();
    BeginBlendMode(BLEND_ADDITIVE);
    Matrix identity = {1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1};
    DrawMesh(stars, resources->star_material, identity);
    if (ctx->camera.fovy < (float)RENDER_FAINT_STAR_DRAW_MAX_FOVY && resources->faint_star_mesh_num > 0
        && resources->faint_star_mag_centi) {
        double limit = render_star_limit_magnitude(ctx->camera.fovy);
        size_t remaining = render_faint_star_draw_count(resources->faint_star_mag_centi,
            resources->faint_star_total, limit);
        for (int m = 0; m < resources->faint_star_mesh_num && remaining > 0; ++m) {
            size_t chunk_stars = resources->faint_star_counts[m];
            size_t take = remaining < chunk_stars ? remaining : chunk_stars;
            if (take == 0) break;
            Mesh faint = resources->faint_star_meshes[m];
            faint.triangleCount = (int)(take * 2);
            DrawMesh(faint, resources->star_material, identity);
            remaining -= take;
        }
    }
    EndBlendMode();
}

static void draw_backdrop(const FrameContext *ctx)
{
    const RenderResources *resources = ctx->resources;
    if (!resources->ready || !resources->texture_loaded[RENDER_TEXTURE_STARS]) {
        rlDisableDepthMask();
        if (resources->ready) {
            rlDisableBackfaceCulling();
            draw_stars(ctx);
            rlEnableBackfaceCulling();
        }
        if (ctx->view->show_constellations) draw_constellations(ctx);
        rlEnableDepthMask();
        return;
    }
    rlDrawRenderBatchActive();
    rlDisableDepthMask();
    rlDisableBackfaceCulling();
    /* The map is the real sky in galactic coordinates; oriented, its stars
     * and the Milky Way sit in their true directions (A117). */
    Matrix sky = body_matrix(render_sky_orientation(), ctx->camera.position, ctx->view->far_plane * 0.5f);
    draw_shaded(resources, &resources->sphere_detailed, &sky, SHADE_SKY, resources->textures[RENDER_TEXTURE_STARS],
        WHITE, (Vector3){0, 1, 0}, (Vector3){0, 0, 0}, (RenderAtmosphere){0}, NULL, NULL, 0.0f);
    draw_stars(ctx);
    if (ctx->view->show_constellations) draw_constellations(ctx);
    rlEnableBackfaceCulling();
    rlEnableDepthMask();
}

/* Phase 2. Reference grid: it writes no depth, so every body drawn later
 * covers it even where the plane passes through the body's centre; the grid
 * reads as a background reference rather than slicing planets in half. */
static void draw_grid(const FrameContext *ctx)
{
    rlDrawRenderBatchActive();
    rlDisableDepthMask();
    if (ctx->view->show_grid)
        draw_reference_grid(ctx->origin, ctx->camera_distance, &ctx->camera, render_aspect());
    rlDrawRenderBatchActive();
    rlEnableDepthMask();
}

/* The unknown-radius wire marker (V25): the same 4-ring, 4-slice line sphere
 * as raylib's DrawSphereWires, whose unit vertices are computed once here.
 * DrawSphereWires evaluates sinf/cosf for every vertex and pushes a matrix
 * that rlVertex3f then applies to each one; with 275 unknown-radius moons in
 * the Saturn scene that was a tenth of the frame on a throttled phone. */
#define WIRE_MARKER_RINGS 4
#define WIRE_MARKER_SLICES 4
#define WIRE_MARKER_VERTICES ((WIRE_MARKER_RINGS + 2) * WIRE_MARKER_SLICES * 6)

static void draw_wire_marker(Vector3 center, float radius, Color color)
{
    static Vector3 unit[WIRE_MARKER_VERTICES];
    static bool ready;
    if (!ready) {
        size_t n = 0;
        for (int i = 0; i < WIRE_MARKER_RINGS + 2; ++i) {
            for (int j = 0; j < WIRE_MARKER_SLICES; ++j) {
                /* Ring latitude and slice longitude of each line end, in
                 * DrawSphereWires's order: (i, j)-(i+1, j+1), (i+1, j+1)-(i+1, j),
                 * (i+1, j)-(i, j). */
                const int ends[6][2] = {{i, j}, {i + 1, j + 1}, {i + 1, j + 1}, {i + 1, j}, {i + 1, j}, {i, j}};
                for (int k = 0; k < 6; ++k) {
                    float latitude = (float)DEG2RAD * (270.0f + (180.0f / (float)(WIRE_MARKER_RINGS + 1)) * (float)ends[k][0]);
                    float longitude = (float)DEG2RAD * (360.0f * (float)ends[k][1] / (float)WIRE_MARKER_SLICES);
                    unit[n++] = (Vector3){cosf(latitude) * sinf(longitude), sinf(latitude), cosf(latitude) * cosf(longitude)};
                }
            }
        }
        ready = true;
    }
    rlBegin(RL_LINES);
    rlColor4ub(color.r, color.g, color.b, color.a);
    for (size_t n = 0; n < WIRE_MARKER_VERTICES; ++n)
        rlVertex3f(center.x + radius * unit[n].x, center.y + radius * unit[n].y, center.z + radius * unit[n].z);
    rlEnd();
}

/* Eclipse casters for body i (SPEC A111): up to RENDER_MAX_SHADOW_CASTERS
 * bodies of its own family (its parent, its moons, its siblings) whose
 * spheres block part of the Sun as seen from body i in the true SI geometry.
 * Each is placed as a copy of that geometry scaled by body i's drawn/true
 * radius around its drawn centre, so an eclipse shows exactly when one really
 * happens, at its true size relative to the body, even when illustrative
 * scale enlarges bodies relative to their spacing. Presentation only. */
static void set_eclipse_casters(const FrameContext *ctx, size_t i)
{
    const RenderResources *resources = ctx->resources;
    float casters[RENDER_MAX_SHADOW_CASTERS * 4] = {0};
    float scores[RENDER_MAX_SHADOW_CASTERS];
    int count = 0;
    float sun_radius = 0;
    if (ctx->star >= 0 && resources->loc_occluders >= 0 && ctx->system->bodies[i].radius_m > 0) {
        const SolarSystem *system = ctx->system;
        const Body *body = &system->bodies[i];
        double sun_distance = vec3d_length(vec3d_sub(body->position_m, system->bodies[ctx->star].position_m));
        sun_radius = sun_distance > 0 ? (float)(system->bodies[ctx->star].radius_m / sun_distance) : 0;
        /* Drawn radius per true metre: 1 render unit per its metres in real
         * scale, larger for an enlarged illustrative body. */
        double scale = ctx->radius[i] / body->radius_m;
        int parent = ctx->cache.parent[i];
        for (size_t kb = 0; kb < ctx->known_body_count; ++kb) {
            size_t j = ctx->known_bodies[kb];
            if (j == i) continue;
            const Body *other = &system->bodies[j];
            int other_parent = ctx->cache.parent[j];
            bool family = other_parent == (int)i || parent == (int)j
                || (parent >= 0 && other_parent == parent && system->bodies[parent].kind != BODY_KIND_STAR);
            if (!family) continue;
            RenderEclipseCaster caster;
            if (!render_eclipse_caster(body->position_m, body->radius_m, other->position_m, other->radius_m,
                    system->bodies[ctx->star].position_m, system->bodies[ctx->star].radius_m, scale, &caster)) continue;
            float gap = (float)caster.gap;
            int slot = count < RENDER_MAX_SHADOW_CASTERS ? count++ : -1;
            if (slot < 0) {
                /* Keep the casters closest to the shadow line. */
                slot = 0;
                for (int k = 1; k < RENDER_MAX_SHADOW_CASTERS; ++k) if (scores[k] > scores[slot]) slot = k;
                if (gap >= scores[slot]) continue;
            }
            scores[slot] = gap;
            /* Body-local offset directly: avoids float32 cancellation against
             * large world coordinates in Real Scale and View from Earth. */
            casters[slot * 4 + 0] = (float)caster.offset.x;
            casters[slot * 4 + 1] = (float)caster.offset.y;
            casters[slot * 4 + 2] = (float)caster.offset.z;
            casters[slot * 4 + 3] = (float)caster.radius;
        }
    }
    float count_value = (float)count;
    if (resources->loc_occluder_count >= 0)
        SetShaderValue(resources->shader, resources->loc_occluder_count, &count_value, SHADER_UNIFORM_FLOAT);
    if (resources->loc_sun_radius >= 0)
        SetShaderValue(resources->shader, resources->loc_sun_radius, &sun_radius, SHADER_UNIFORM_FLOAT);
    if (count && resources->loc_occluders >= 0)
        SetShaderValueV(resources->shader, resources->loc_occluders, casters, SHADER_UNIFORM_VEC4, count);
}

/* One-bounce light for body i (SPEC A162): its parent's sunlit disc as a
 * second light source, or, for Saturn, its rings' sunlit face. Strength from
 * the true SI geometry (source size, distance and lit phase seen from the
 * body); direction in render space, so illustrative spreading stays
 * consistent with what is drawn. Presentation only. */
static void set_planetshine(const FrameContext *ctx, size_t i, RenderOrientation orientation)
{
    const RenderResources *resources = ctx->resources;
    if (resources->loc_shine < 0) return;
    const SolarSystem *system = ctx->system;
    const Body *body = &system->bodies[i];
    float shine[4] = {0, 1, 0, 0}, color[3] = {1, 1, 1};
    int parent = ctx->cache.parent[i];
    if (ctx->star >= 0 && parent >= 0 && parent != ctx->star && system->bodies[parent].radius_quality != PHYSICAL_UNKNOWN) {
        const Body *source = &system->bodies[parent];
        Vec3d sun = system->bodies[ctx->star].position_m;
        Vec3d to_sun = vec3d_sub(sun, source->position_m), to_body = vec3d_sub(body->position_m, source->position_m);
        double ds = vec3d_length(to_sun), db = vec3d_length(to_body);
        if (ds > 0 && db > 0) {
            /* Lit fraction of the source's disc seen from the body:
             * (1 + cos a) / 2, a the Sun-source-body angle. */
            double lit = 0.5 * (1.0 + vec3d_dot(to_sun, to_body) / (ds * db));
            RenderShineSource tint = render_shine_source(source->id);
            Vector3 toward = unit_vector((Vector3){ctx->position[parent].x - ctx->position[i].x,
                ctx->position[parent].y - ctx->position[i].y, ctx->position[parent].z - ctx->position[i].z}, (Vector3){0, 1, 0});
            shine[0] = toward.x; shine[1] = toward.y; shine[2] = toward.z;
            shine[3] = render_planetshine_exposure(tint.bond_albedo, source->radius_m, db, lit);
            color[0] = tint.r; color[1] = tint.g; color[2] = tint.b;
        }
    } else if (body->id == BODY_ID_SATURN && ctx->star >= 0) {
        /* The rings light the hemisphere on their sunlit side. */
        Vector3 sun = light_toward_star(ctx, i);
        Vector3 pole = {(float)orientation.pole.x, (float)orientation.pole.y, (float)orientation.pole.z};
        float elevation = sun.x * pole.x + sun.y * pole.y + sun.z * pole.z;
        float side = elevation >= 0 ? 1.0f : -1.0f;
        shine[0] = pole.x * side; shine[1] = pole.y * side; shine[2] = pole.z * side;
        shine[3] = render_ringshine_exposure(elevation);
        color[0] = 1.0f; color[1] = 0.9f; color[2] = 0.72f;
    }
    SetShaderValue(resources->shader, resources->loc_shine, shine, SHADER_UNIFORM_VEC4);
    SetShaderValue(resources->shader, resources->loc_shine_color, color, SHADER_UNIFORM_VEC3);
}

/* Sub-pixel bodies and small unknown-radius markers become round dots drawn
 * in a batched depth-mask-off pass so their transparent quad corners never
 * punch square holes in trails, orbit guides, rings, halos or Sun glow. */
static bool body_draws_as_dot(const FrameContext *ctx, size_t i, float *dot_size_out)
{
    const RenderResources *resources = ctx->resources;
    const Body *body = &ctx->system->bodies[i];
    float radius = ctx->radius[i];
    if (!resources->ready) return false;
    double px = body_pixels(ctx, i, radius);
    if (body->kind != BODY_KIND_STAR && px < RENDER_MESH_MIN_RADIUS_PIXELS) {
        if (dot_size_out)
            *dot_size_out = (float)(RENDER_DOT_PIXELS * render_world_units_per_pixel(ctx->distance[i], ctx->camera.fovy, ctx->viewport_height));
        return true;
    }
    if (body->radius_quality == PHYSICAL_UNKNOWN && !render_marker_draws_wire(px)) {
        if (dot_size_out)
            *dot_size_out = (float)(render_marker_dot_pixels(px) * render_world_units_per_pixel(ctx->distance[i], ctx->camera.fovy, ctx->viewport_height));
        return true;
    }
    return false;
}

/* Phase 3. Opaque bodies. Each mesh draw costs dozens of WebGL calls, so
 * bodies behind the camera are skipped and sub-pixel bodies are deferred to
 * the batched dot pass in draw_translucent_layers. */
static void draw_opaque_bodies(const FrameContext *ctx)
{
    const SolarSystem *system = ctx->system;
    const RenderResources *resources = ctx->resources;
    for (size_t i = 0; i < system->body_count; ++i) {
        const Body *body = &system->bodies[i];
        if ((int)i == observer_body || ctx->behind[i] || ctx->draws_as_dot[i]) continue;
        Vector3 position = ctx->position[i];
        float radius = ctx->radius[i];
        if (body->radius_quality == PHYSICAL_UNKNOWN || !resources->ready) {
            /* Unknown radius: an explicitly nonphysical wire marker (V25). */
            if (body->radius_quality == PHYSICAL_UNKNOWN) draw_wire_marker(position, radius, renderer_body_color(body));
            else DrawSphere(position, radius, renderer_body_color(body));
            continue;
        }
        RenderTextureSlot slot = render_texture_for_body(body->id);
        bool textured = slot >= 0 && resources->texture_loaded[slot];
        RenderOrientation orientation = render_body_orientation(body->id, ctx->view->orientation_days);
        Matrix transform = body_matrix(orientation, position, radius);
        Vector3 view_local = body_view_local(ctx, i);
        const Mesh *mesh = textured || body->kind != BODY_KIND_MOON ? &resources->sphere_detailed : &resources->sphere_simple;
        Color tint = textured ? WHITE : renderer_body_color(body);
        if ((int)i == ctx->star) {
            draw_shaded(resources, mesh, &transform, SHADE_STAR, texture_or_white(resources, slot), tint,
                (Vector3){0, 1, 0}, view_local, (RenderAtmosphere){0}, NULL, NULL, 0.0f);
            continue;
        }
        bool city_lights = body->id == BODY_ID_EARTH && resources->texture_loaded[RENDER_TEXTURE_EARTH_NIGHT];
        /* Ring shadows on Saturn and Uranus only: optically thin dusty rings
         * (Jupiter, Neptune; render_ring_system_adds_light) block almost no
         * sunlight and must not cast heavy illustrative stripes. */
        int ring_sys = ring_system_index(body->id);
        bool casts_ring_shadow = body->id == BODY_ID_SATURN
            || (ring_sys >= 0 && !render_ring_system_adds_light(render_ring_system_at((size_t)ring_sys)));
        RingShadow saturn_rings;
        bool ringed = casts_ring_shadow
            && planet_ring_shadow(resources, body->id, orientation, radius, ctx->mode, &saturn_rings);
        /* Earth's clouds shade the ground: the same geometry slots carry
         * the pole and the cloud map (A161). */
        if (body->id == BODY_ID_EARTH && resources->texture_loaded[RENDER_TEXTURE_EARTH_CLOUDS]) {
            saturn_rings = (RingShadow){.radius = radius,
                .ring_normal = {(float)orientation.pole.x, (float)orientation.pole.y, (float)orientation.pole.z},
                .ring_opacity = resources->textures[RENDER_TEXTURE_EARTH_CLOUDS], .clouds = true};
            ringed = true;
        }
        /* Measured relief (A164): the map rides in the city-lights slot. */
        RenderTextureSlot relief = render_relief_for_body(body->id);
        const Texture2D *second_map = city_lights ? &resources->textures[RENDER_TEXTURE_EARTH_NIGHT] : NULL;
        if (relief >= 0 && resources->texture_loaded[relief] && textured && !ringed) {
            saturn_rings = (RingShadow){.radius = radius, .ring_opacity = resources->white,
                .ring_normal = {(float)orientation.pole.x, (float)orientation.pole.y, (float)orientation.pole.z}, .relief = true};
            ringed = true;
            second_map = &resources->textures[relief];
        }
        set_eclipse_casters(ctx, i);
        set_planetshine(ctx, i, orientation);
        draw_shaded(resources, mesh, &transform, SHADE_LIT, texture_or_white(resources, slot), tint, light_toward_star(ctx, i),
            view_local, render_atmosphere_for_body(body->id), second_map, ringed ? &saturn_rings : NULL,
            render_icy_sheen_for_body(body->id));
    }
    rlDrawRenderBatchActive();
}

/* Phase 4. Translucent layers, after every opaque surface: they test depth but
 * do not write it, so they blend over bodies without hiding each other.
 * Sub-pixel dot billboards first (batched cleanly without depth-write cutouts),
 * then rings and clouds, then trails (additive), then atmospheric halos. */
static void draw_translucent_layers(const FrameContext *ctx)
{
    const SolarSystem *system = ctx->system;
    const RenderResources *resources = ctx->resources;
    rlDisableDepthMask();
    Texture2D dot_tex = resources->dot.id ? resources->dot : resources->white;
    for (size_t i = 0; i < system->body_count; ++i) {
        if (ctx->draws_as_dot[i])
            DrawBillboard(ctx->camera, dot_tex, ctx->position[i], ctx->dot_size[i], renderer_body_color(&system->bodies[i]));
    }
    rlDrawRenderBatchActive();
    for (size_t i = 0; i < system->body_count; ++i) {
        const Body *body = &system->bodies[i];
        if (body->radius_quality == PHYSICAL_UNKNOWN || (int)i == observer_body || ctx->behind[i]) continue;
        int faint_rings = ring_system_index(body->id);
        /* Faint rings need their opacity strip: without it they are not drawn
         * (a flat tinted annulus would misrepresent near-transparent dust). */
        bool saturn = body->id == BODY_ID_SATURN || (faint_rings >= 0 && resources->ring_meshes[faint_rings].vertexCount
            && ring_strip(resources, faint_rings, ctx->mode).id);
        bool clouds = body->id == BODY_ID_EARTH && resources->texture_loaded[RENDER_TEXTURE_EARTH_CLOUDS];
        if (!saturn && !clouds) continue;
        float visual_radius = ctx->visual_radius[i];
        if (body_pixels(ctx, i, visual_radius) < RENDER_MESH_MIN_RADIUS_PIXELS * 2) continue;
        Vector3 position = ctx->position[i];
        float radius = ctx->radius[i];
        Vector3 view_local = body_view_local(ctx, i);
        RenderOrientation orientation = render_body_orientation(body->id, ctx->view->orientation_days);
        if (saturn) {
            /* Rings lie in Saturn's equatorial plane; seen edge-on or from
             * below they must stay visible, so both faces are drawn. Their
             * outer extent matches renderer_body_visual_radius (framing).
             * Saturn's shadow on them needs only geometry, so it is cast even
             * when the ring map is missing. */
            RingShadow planet_shadow;
            bool ring_map = planet_ring_shadow(resources, body->id, orientation, radius, ctx->mode, &planet_shadow);
            Matrix ring_transform = body_matrix(orientation, position, radius);
            rlDisableBackfaceCulling();
            bool adds_light = faint_rings >= 0 && render_ring_system_adds_light(render_ring_system_at((size_t)faint_rings));
            Color ring_tint = !ring_map ? (Color){205, 184, 145, 150}
                : faint_rings >= 0 && render_ring_system_at((size_t)faint_rings)->planet == BODY_ID_URANUS
                    ? (Color){158, 162, 168, 255} : WHITE;
            if (adds_light) BeginBlendMode(BLEND_ADDITIVE);
            draw_shaded(resources, faint_rings >= 0 ? &resources->ring_meshes[faint_rings] : &resources->ring, &ring_transform, SHADE_RING,
                faint_rings >= 0 ? ring_strip(resources, faint_rings, ctx->mode) : texture_or_white(resources, RENDER_TEXTURE_SATURN_RING),
                ring_tint, light_toward_star(ctx, i), view_local, (RenderAtmosphere){0}, NULL, &planet_shadow, 0.0f);
            if (adds_light) EndBlendMode();
            rlEnableBackfaceCulling();
        }
        if (clouds) {
            set_eclipse_casters(ctx, i);
            Matrix cloud_transform = body_matrix(orientation, position, radius * 1.012f);
            draw_shaded(resources, &resources->sphere_detailed, &cloud_transform, SHADE_CLOUDS,
                resources->textures[RENDER_TEXTURE_EARTH_CLOUDS], WHITE, light_toward_star(ctx, i), view_local,
                render_atmosphere_for_body(body->id), NULL, NULL, 0.0f);
        }
    }

    BeginBlendMode(BLEND_ADDITIVE);
    if (ctx->view->show_belt) draw_belt(ctx);
    if (ctx->view->show_orbits) draw_orbit_guides(ctx);
    if (!ctx->view->hide_trails) draw_trails(&ctx->cache, system, ctx->trails, ctx->mode, ctx->trail_frame, ctx->origin, &ctx->camera);
    /* Atmospheric halos: a shell a few percent above each body with air, so
     * the limb glows like Earth seen from orbit. Bodies too small on screen to
     * show a limb are skipped. */
    for (size_t i = 0; i < system->body_count; ++i) {
        const Body *body = &system->bodies[i];
        RenderAtmosphere air = render_atmosphere_for_body(body->id);
        if (air.strength <= 0 || body->radius_quality == PHYSICAL_UNKNOWN || (int)i == observer_body) continue;
        if (body_behind_camera(ctx, i, ctx->radius[i] * 1.035f)) continue;
        if (body_pixels(ctx, i, ctx->radius[i]) < 6.0) continue;
        /* Giant planets have no surface to frame their air against; a softer
         * halo keeps them from looking blurred. */
        if (body->id == BODY_ID_JUPITER || body->id == BODY_ID_SATURN
            || body->id == BODY_ID_URANUS || body->id == BODY_ID_NEPTUNE)
            air.strength *= 0.55f;
        set_eclipse_casters(ctx, i);
        Matrix halo = body_matrix(render_body_orientation(body->id, ctx->view->orientation_days), ctx->position[i], ctx->radius[i] * 1.035f);
        draw_shaded(resources, &resources->sphere_detailed, &halo, SHADE_HALO, resources->white, WHITE, light_toward_star(ctx, i),
            body_view_local(ctx, i), air, NULL, NULL, 0.0f);
    }
    EndBlendMode();
}

static Color scaled_color(Color color, float scale)
{
    return (Color){(unsigned char)(color.r * scale), (unsigned char)(color.g * scale), (unsigned char)(color.b * scale), color.a};
}

/* Phase 5. The Sun's halo, split into a permanent inner K-corona radial glow
 * (~1.0-2.2 R_sun) for close-ups and total solar eclipses, plus a distance-fading
 * wide glare layer for stellar and wide-field From Earth solar presence. */
static void draw_sun_glow(const FrameContext *ctx)
{
    if (ctx->star < 0) return;
    bool from_earth = observer_body >= 0;
    double reference = from_earth ? ctx->distance[ctx->star] : ctx->camera_distance;
    float sun_radius = ctx->radius[ctx->star];
    float corona_size = sun_radius * 4.4f;
    Texture2D corona = ctx->resources->corona.id ? ctx->resources->corona : ctx->resources->glow;
    float size = render_sun_glare_size(sun_radius, reference, ctx->camera.fovy, from_earth);
    float glare = render_sun_glare_strength(body_pixels(ctx, (size_t)ctx->star, sun_radius));
    Color wide_tint = from_earth ? (Color){150, 120, 86, 255} : (Color){110, 92, 70, 255};
    BeginBlendMode(BLEND_ADDITIVE);
    DrawBillboard(ctx->camera, corona, ctx->star_position, corona_size, scaled_color((Color){255, 240, 210, 255}, 0.68f));
    DrawBillboard(ctx->camera, ctx->resources->glow, ctx->star_position, size, scaled_color(WHITE, glare));
    DrawBillboard(ctx->camera, ctx->resources->glow, ctx->star_position, size * 4.0f, scaled_color(wide_tint, glare));
    EndBlendMode();
}

void renderer_draw_solar_system(const SolarSystem *system, const BodyTrails *trails, RenderScaleMode mode,
    RenderTrailFrame trail_frame, Vec3d origin, const RenderResources *resources, const RenderView *view)
{
    /* Several KB of per-body data: static rather than on the small WASM stack. */
    static FrameContext ctx;
    ctx = (FrameContext){.system = system, .trails = trails, .resources = resources, .view = view, .mode = mode,
        .trail_frame = trail_frame, .origin = origin};
    frame_context_build(&ctx);

    draw_backdrop(&ctx);
    draw_grid(&ctx);
    draw_opaque_bodies(&ctx);
    if (!resources->ready) {
        /* Flat-colour fallback: trails still draw, just without the
         * translucent layers that need the shader. */
        rlDisableDepthMask();
        draw_trails(&ctx.cache, system, trails, mode, trail_frame, origin, &ctx.camera);
        rlDrawRenderBatchActive();
        rlEnableDepthMask();
        return;
    }
    draw_translucent_layers(&ctx);
    draw_sun_glow(&ctx);
    rlDrawRenderBatchActive();
    rlEnableDepthMask();
}

int renderer_navigation_neighbor(const SolarSystem *system, size_t index, RenderNavigation direction)
{
    if (index >= system->body_count) return -1;
    int parent = solar_system_parent_index(system, index);
    if (direction == RENDER_NAV_UP) return parent;
    BodyId last_pid = BODY_ID_NONE;
    int last_pidx = -1;
    /* Children of `of` in catalog order, skipping unknown-radius markers. */
    int first_child = -1;
    for (size_t i = 0; i < system->body_count && first_child < 0; ++i)
        if (system->bodies[i].radius_quality != PHYSICAL_UNKNOWN
            && resolve_parent_hint(system, i, &last_pid, &last_pidx) == (int)index)
            first_child = (int)i;
    if (direction == RENDER_NAV_DOWN || (parent < 0 && direction == RENDER_NAV_NEXT)) return first_child;
    if (parent < 0) {
        /* Left from a parentless body wraps to its last child. */
        for (size_t i = system->body_count; i-- > 0;)
            if (system->bodies[i].radius_quality != PHYSICAL_UNKNOWN
                && resolve_parent_hint(system, i, &last_pid, &last_pidx) == (int)index)
                return (int)i;
        return -1;
    }
    size_t n = system->body_count;
    for (size_t k = 1; k < n; ++k) {
        size_t i = direction == RENDER_NAV_NEXT ? (index + k) % n : (index + n - k) % n;
        if (system->bodies[i].radius_quality != PHYSICAL_UNKNOWN
            && resolve_parent_hint(system, i, &last_pid, &last_pidx) == parent)
            return (int)i;
    }
    return -1;
}
