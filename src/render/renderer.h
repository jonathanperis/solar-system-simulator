#ifndef SOLAR_RENDERER_H
#define SOLAR_RENDERER_H

#include <stddef.h>

#include <raylib.h>

#include "../app/body_trails.h"
#include "../sim/solar_system.h"
#include "scene_style.h"

#define SOLAR_RENDER_MAX_TRAIL_SEGMENTS 1024

typedef enum RenderScaleMode {
    RENDER_SCALE_ILLUSTRATIVE,
    RENDER_SCALE_REAL
} RenderScaleMode;

typedef enum RenderTrailFrame { RENDER_TRAILS_ABSOLUTE, RENDER_TRAILS_PARENT, RENDER_TRAILS_COROTATING } RenderTrailFrame;

typedef struct RenderSystemFrame {
    size_t root_index;
    double radius;
} RenderSystemFrame;

/* GPU resources for the cinematic renderer (SPEC A64-A67). Create them after
 * InitWindow (they need a GL context) and unload them before CloseWindow.
 * Every texture is optional: a missing map falls back to a lit body colour. */
typedef struct RenderResources {
    Shader shader;
    int loc_mode, loc_light_dir, loc_view_local, loc_atmosphere, loc_night_lights;
    int loc_body_radius, loc_ring_normal, loc_ring_radii, loc_ring_shadow, loc_ring_dust;
    int loc_occluders, loc_occluder_count, loc_sun_radius;
    int loc_shine, loc_shine_color, loc_cloud_shadow, loc_relief, loc_ice_sheen; /* A161, A162, A164, C9 */
    /* Small-body cloud (A121): its own point shader and up to
     * RENDER_BELT_MESHES meshes of quads (16-bit indices cap a mesh). */
    Shader belt_shader;
    int loc_belt_days, loc_belt_sun, loc_belt_au, loc_belt_viewport, loc_belt_size, loc_belt_focal;
    Mesh belt_meshes[4];
    int belt_mesh_count;
    size_t belt_count;
    Material belt_material;
    /* Bright stars (A165) and chunked telescopic faint stars (6.0 < V <= 8.0, C9):
     * each faint chunk stays <= 16,000 quads to respect 16-bit WebGL indices. */
    Shader star_shader;
    int loc_star_eye, loc_star_radius, loc_star_viewport, loc_star_pixel_scale, loc_star_gain;
    Mesh star_mesh;
    Mesh faint_star_meshes[8];
    size_t faint_star_counts[8];
    int faint_star_mesh_num;
    size_t faint_star_total;
    short *faint_star_mag_centi;
    Material star_material;
    Mesh sphere_detailed, sphere_simple, ring;
    /* Faint ring systems (A122, A126), indexed like render_ring_system_at:
     * mesh, real-scale coverage strip, illustrative strip. */
    Mesh ring_meshes[RENDER_RING_SYSTEM_COUNT];
    Texture2D ring_strips[RENDER_RING_SYSTEM_COUNT], ring_strips_illustrative[RENDER_RING_SYSTEM_COUNT];
    Material material;
    Texture2D textures[RENDER_TEXTURE_COUNT];
    bool texture_loaded[RENDER_TEXTURE_COUNT];
    Texture2D white, glow, corona, dot;
    Font label_font;
    bool label_font_ready;
    int max_texture_size;
    bool ready;
} RenderResources;

/* Per-frame view: the raylib camera (in origin-relative render units), the
 * spin-model clock in TDB days since J2000, the far clip distance, whether
 * the reference grid and orbit guides are shown, and the selected body (its
 * guide is drawn brighter). */
typedef struct RenderView {
    Camera3D camera;
    double orientation_days;
    float far_plane;
    bool show_grid;
    bool show_orbits;
    size_t selected;
    bool show_belt;        /* small-body cloud (A121): dated scenes only */
    double days_since_epoch; /* scene time for the belt, days after JD 2461200.5 */
    bool show_constellations; /* IAU stick figures on the sky (A124) */
    /* From Earth (A147) months of moon trails pile into a band across the
     * planet; the orbit guides already show the current orbits. */
    bool hide_trails;
} RenderView;

/* View from Earth (A143): the body containing the camera (-1 for none) is
 * neither drawn nor labelled, picked or counted as an occluder. */
void renderer_set_observer(int index);

bool renderer_resources_init(RenderResources *resources);
void renderer_resources_unload(RenderResources *resources);
/* Decode bundled JPEG/PNG bytes into a texture slot; false keeps the fallback. */
bool renderer_load_texture_memory(RenderResources *resources, RenderTextureSlot slot,
    const unsigned char *bytes, size_t length);
/* Load every slot from `directory`; returns how many textures loaded. */
int renderer_load_textures_from_directory(RenderResources *resources, const char *directory);
int renderer_loaded_texture_count(const RenderResources *resources);
/* Decode the small-body sample (assets/belt/small_bodies.bin) and upload its
 * meshes; false keeps the cloud off. */
bool renderer_load_belt_memory(RenderResources *resources, const unsigned char *bytes, size_t length);
/* Decode the telescopic faint-star catalogue (assets/sky/stars_faint.bin) into
 * chunked star meshes (<= 16,000 quads each); false leaves faint stars off. */
bool renderer_load_faint_stars_memory(RenderResources *resources, const unsigned char *bytes, size_t length);

RenderSystemFrame renderer_system_frame(const SolarSystem *system, size_t selected, RenderScaleMode mode);
RenderSystemFrame renderer_body_frame(const SolarSystem *system, size_t selected, RenderScaleMode mode);

const char *renderer_scale_mode_label(RenderScaleMode mode);
Color renderer_body_color(const Body *body);
Vec3d renderer_body_position(const SolarSystem *system, size_t body_index, RenderScaleMode mode);
Vec3d renderer_trail_point_position(const SolarSystem *system, const BodyTrails *trails, size_t body_index, size_t point_index, RenderScaleMode mode);
Vec3d renderer_trail_point_in_frame(const SolarSystem *system, const BodyTrails *trails, size_t body_index,
    size_t point_index, RenderScaleMode mode, RenderTrailFrame frame);
/* Per-frame lookups the trail drawer would otherwise repeat for every stored
 * sample: each body's parent index (a scan of the body list), its co-rotating
 * reference body, and its drawn position. Build once per frame;
 * renderer_trail_point_cached returns exactly what
 * renderer_trail_point_in_frame would. */
typedef struct RenderFrameCache {
    int parent[SOLAR_SYSTEM_BODY_CAPACITY];
    int corot_ref[SOLAR_SYSTEM_BODY_CAPACITY];
    Vec3d position[SOLAR_SYSTEM_BODY_CAPACITY];
} RenderFrameCache;
void renderer_frame_cache_build(RenderFrameCache *cache, const SolarSystem *system, RenderScaleMode mode);
Vec3d renderer_trail_point_cached(const RenderFrameCache *cache, const SolarSystem *system, const BodyTrails *trails,
    size_t body_index, size_t point_index, RenderScaleMode mode, RenderTrailFrame frame);
Vec3d renderer_vector_tip(const SolarSystem *system, size_t body_index, RenderScaleMode mode, bool acceleration);
double renderer_radius_magnification(const Body *body, RenderScaleMode mode);
void renderer_draw_vectors(const SolarSystem *system, size_t selected, RenderScaleMode mode, Vec3d origin);
size_t renderer_trail_sample_stride(size_t point_count);
size_t renderer_trail_draw_segment_count(size_t point_count);
/* Approximate on-screen path length (pixels) of a trail's drawn window
 * [first, first + shown), used by A97 adaptive trail stride. */
double renderer_trail_window_pixels(const RenderFrameCache *cache, const SolarSystem *system,
    const BodyTrails *trails, size_t body_index, size_t first, size_t shown, RenderScaleMode mode,
    RenderTrailFrame frame, Vec3d origin, Camera3D camera, double viewport_height);
/* Scale morph (SPEC A125): blend drawing in the other mode from `from`'s
 * sizes and places; progress 1 (the default) ends it. */
void renderer_set_scale_morph(RenderScaleMode from, float progress);
float renderer_body_radius(const Body *body, RenderScaleMode mode);
float renderer_body_visual_radius(const Body *body, RenderScaleMode mode);
Vector3 renderer_relative_vector(Vec3d position, Vec3d origin);
/* Name labels in screen space (call after EndMode3D): the Sun, planets, the
 * selected body, and moons of a zoomed-in family, decluttered by priority. */
/* Backing pixels per CSS pixel (1 natively; the browser's devicePixelRatio,
 * capped at 2). Presentation only. */
void renderer_set_pixel_scale(float scale);
/* Screen-space markers after the 3D pass (SPEC A108): rings around dot-sized
 * planets, corner brackets on the selected body and a ring on the body under
 * the pointer (`hovered`, -1 for none; A118). Presentation only. */
void renderer_draw_markers(const SolarSystem *system, RenderScaleMode mode, Vec3d origin,
    const RenderResources *resources, Camera3D camera, size_t selected, int hovered);
/* The body whose label or off-screen marker (A119) covers a screen point in
 * the last drawn frame, or -1. Clicks try this before renderer_pick_body. */
int renderer_pick_target(Vector2 pointer);
/* Rectangles (x, y, width, height in screen pixels) of page panels floating
 * over the canvas; off-screen markers slide past them (A119). */
#define RENDER_MAX_BLOCKERS 12
void renderer_set_blockers(const float *rects, int count);
/* Lowest screen y that text spanning [x0, x1] may reach without running
 * under a page panel (A145); `bottom` when none crosses it. */
float renderer_caption_bottom(float x0, float x1, float bottom);
/* The app's own canvas caption box in screen pixels (width 0 for none):
 * edge markers slide past it, a frame later (A151). */
void renderer_set_caption_box(float x, float y, float width, float height);
/* Keyboard hopping (SPEC A120): the sibling after/before `index` (bodies of
 * the same parent with a known radius, wrapping), its parent, or its first
 * child; -1 when there is none. A parentless body's siblings are its children. */
typedef enum RenderNavigation { RENDER_NAV_NEXT, RENDER_NAV_PREVIOUS, RENDER_NAV_UP, RENDER_NAV_DOWN } RenderNavigation;
int renderer_navigation_neighbor(const SolarSystem *system, size_t index, RenderNavigation direction);
/* The body under a screen point (click to select, SPEC A112), or -1. */
int renderer_pick_body(const SolarSystem *system, RenderScaleMode mode, Vec3d origin, Camera3D camera, Vector2 pointer);
/* Body names. With `all` false (labels hidden) only the hovered body is
 * named; the hovered body is always named, like the selection (A118). */
void renderer_draw_labels(const SolarSystem *system, RenderScaleMode mode, Vec3d origin,
    const RenderResources *resources, Camera3D camera, size_t selected, int hovered, bool all);
void renderer_draw_solar_system(const SolarSystem *system, const BodyTrails *trails, RenderScaleMode mode,
    RenderTrailFrame trail_frame, Vec3d origin, const RenderResources *resources, const RenderView *view);

#endif
