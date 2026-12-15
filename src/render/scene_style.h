#ifndef SOLAR_SCENE_STYLE_H
#define SOLAR_SCENE_STYLE_H

/* Presentation policy for the cinematic renderer (SPEC A64-A68).
 *
 * Everything here decides how SI state *looks*: which map a body wears, how
 * its spin axis is drawn, how trails and the grid fade. Nothing here may feed
 * back into src/sim (V1, V10). Like render_scale.h, this header is raylib-free
 * so every rule can be unit-tested without opening a window or a GL context. */

#include <stdbool.h>
#include <stddef.h>

#include "../sim/body.h"
#include "../sim/vec3d.h"

/* Texture slots, in load order. Files live in assets/textures/ (native) and
 * are copied to the site's textures/ folder for the browser (A65). */
typedef enum RenderTextureSlot {
    RENDER_TEXTURE_NONE = -1,
    RENDER_TEXTURE_SUN = 0,
    RENDER_TEXTURE_MERCURY = 1,
    RENDER_TEXTURE_VENUS = 2,
    RENDER_TEXTURE_EARTH_DAY = 3,
    RENDER_TEXTURE_EARTH_NIGHT = 4,
    RENDER_TEXTURE_EARTH_CLOUDS = 5,
    RENDER_TEXTURE_MOON = 6,
    RENDER_TEXTURE_MARS = 7,
    RENDER_TEXTURE_JUPITER = 8,
    RENDER_TEXTURE_SATURN = 9,
    RENDER_TEXTURE_SATURN_RING = 10,
    RENDER_TEXTURE_URANUS = 11,
    RENDER_TEXTURE_NEPTUNE = 12,
    RENDER_TEXTURE_STARS = 13,
    /* Moon and small-world maps: USGS mosaics, public domain (A109). */
    RENDER_TEXTURE_PHOBOS = 14,
    RENDER_TEXTURE_VESTA = 15,
    RENDER_TEXTURE_IO = 16,
    RENDER_TEXTURE_EUROPA = 17,
    RENDER_TEXTURE_GANYMEDE = 18,
    RENDER_TEXTURE_CALLISTO = 19,
    RENDER_TEXTURE_ENCELADUS = 20,
    RENDER_TEXTURE_TETHYS = 21,
    RENDER_TEXTURE_DIONE = 22,
    RENDER_TEXTURE_RHEA = 23,
    RENDER_TEXTURE_IAPETUS = 24,
    RENDER_TEXTURE_TRITON = 25,
    RENDER_TEXTURE_PLUTO = 26,
    RENDER_TEXTURE_CHARON = 27,
    /* Relief (tangent-space normal) maps from measured topography (A164, C9). */
    RENDER_TEXTURE_MOON_RELIEF = 28,
    RENDER_TEXTURE_MARS_RELIEF = 29,
    RENDER_TEXTURE_MERCURY_RELIEF = 30,
    RENDER_TEXTURE_VESTA_RELIEF = 31,
    RENDER_TEXTURE_COUNT = 32
} RenderTextureSlot;

/* File name (no directory) of a slot, or NULL for an invalid slot. */
const char *render_texture_file(RenderTextureSlot slot);
/* The surface map a body wears, or RENDER_TEXTURE_NONE for bodies without a
 * source-backed map (they stay honest lit colours rather than borrowed art). */
RenderTextureSlot render_texture_for_body(BodyId id);
/* The relief map a body wears (SPEC A164, C9: LOLA, MOLA, MESSENGER and Dawn
 * heights as tangent-space normals, built by tools/relief_maps.py), or
 * RENDER_TEXTURE_NONE. */
RenderTextureSlot render_relief_for_body(BodyId id);
/* Subtle icy specular sheen strength (0 = none): Europa and Enceladus wear
 * young water-ice crusts that catch specular glint; other bodies stay 0. */
float render_icy_sheen_for_body(BodyId id);

/* Atmosphere rim glow: tint (0-1 RGB) and strength (0 = airless). */
typedef struct RenderAtmosphere {
    float r, g, b, strength;
} RenderAtmosphere;
RenderAtmosphere render_atmosphere_for_body(BodyId id);

/* Planetshine (SPEC A162): a body as a secondary light source for its moons.
 * `bond_albedo` is the fraction of sunlight it sends back (NASA planetary
 * fact sheets; 0.1 for bodies without a listed value), `r, g, b` the reflected
 * light's approximate linear colour. */
typedef struct RenderShineSource {
    float bond_albedo, r, g, b;
} RenderShineSource;
RenderShineSource render_shine_source(BodyId id);
/* Exposure of one-bounce light on a moon from a source of `bond_albedo` and
 * radius `source_radius_m` at `distance_m`, with `lit_fraction` of its disc
 * sunlit as seen from the moon. The irradiance relative to direct sunlight is
 * E = (2/3) A (R/d)^2 k (a Lambert sphere's full-phase factor 2/3); earthshine
 * on the Moon is ~1e-4, Jupiter-shine on Io ~1e-2. Shown honestly it would be
 * black next to sunlight, so E is mapped logarithmically: 0 below 1e-6, a
 * smooth rise to 0.035 (linear light) at 1e-2 and above. The ordering is
 * physical; the exposure is presentation. */
float render_planetshine_exposure(double bond_albedo, double source_radius_m, double distance_m, double lit_fraction);
/* Ringshine on Saturn's night side: the rings' sunlit face brightens with the
 * sine of the Sun's elevation above the ring plane; 0.03 from 0.45 (27
 * degrees, near the maximum tilt), smoothly to 0 edge-on. */
float render_ringshine_exposure(double sun_elevation_sine);

/* Spin orientation in simulation axes (+Y = ecliptic north, see
 * orbit_ecliptic_to_simulation). `pole` is the body's IAU north pole and
 * `prime_meridian` points from the centre through longitude 0 on its equator.
 * Both are unit vectors and perpendicular. `known` is false for bodies without
 * an IAU model; they get +Y / +X so they still draw upright. */
typedef struct RenderOrientation {
    Vec3d pole;
    Vec3d prime_meridian;
    double spin_rate_degrees_per_day; /* dW/dt; negative = retrograde about the IAU pole */
    bool known;
} RenderOrientation;
/* IAU WGCCRE 2015 rotation model at `days_since_j2000` (TDB days, d in the
 * report). Periodic correction terms are included for Neptune, Triton, Phobos,
 * Tethys, and Rhea. */
RenderOrientation render_body_orientation(BodyId id, double days_since_j2000);
/* Orientation of the Milky Way backdrop sphere (SPEC A117). The map is an
 * all-sky image in galactic coordinates, longitude increasing leftward from
 * the Galactic Centre at its middle, south galactic pole at the top; this
 * frame (prime meridian toward the Galactic Centre, pole toward the south
 * galactic pole, from their ICRF directions) puts every star of the map in
 * its true direction, so the backdrop is the real sky. */
RenderOrientation render_sky_orientation(void);

/* Opacity of trail point `index` of `count` (0 = oldest): old history fades
 * toward a floor so recent motion reads first without hiding the past. */
float render_trail_alpha(size_t index, size_t count);
/* Opacity of the reference grid at `distance` render units from its centre,
 * fading to zero at `half_width` so distant lines cannot alias into moiré. */
float render_grid_alpha(double distance, double half_width);
/* Adaptive reference grid for a camera `camera_distance` render units from
 * its target: minor lines every `minor_spacing`, major lines every ten minor
 * lines, both powers of ten so they read as round distances. As the camera
 * zooms out the minor lines fade (`minor_alpha` 1 -> 0) and are replaced by
 * the next decade, so the grid never jumps or crowds into moire. Lines fade
 * out by `radius`. */
typedef struct RenderGridLevels {
    double minor_spacing, major_spacing, minor_alpha, radius;
} RenderGridLevels;
RenderGridLevels render_grid_levels(double camera_distance);

/* Apparent radius in pixels of a sphere `radius` units across seen from
 * `distance` units away through a perspective camera with vertical field of
 * view `fovy_degrees` on a viewport `viewport_height` pixels tall. Bodies
 * smaller than a pixel are drawn as small dots instead of full meshes:
 * a mesh draw costs dozens of WebGL calls, and most of the 115 Jovian moons
 * are sub-pixel in the overview. Returns 0 for degenerate input. */
double render_projected_radius_pixels(double radius, double distance, double fovy_degrees, double viewport_height);
#define RENDER_MESH_MIN_RADIUS_PIXELS 0.75
/* An unknown-radius wire marker (V25) needs room to read as a wire sphere.
 * Below RENDER_WIRE_MARKER_MIN_RADIUS_PIXELS its 144-vertex wireframe is a
 * blob a few pixels wide (the Saturn overview has 275 of them, more vertices
 * than every trail together), so it becomes a dot render_marker_dot_pixels
 * wide: about the blob's size, never smaller than any other dot. */
#define RENDER_WIRE_MARKER_MIN_RADIUS_PIXELS 3.0
bool render_marker_draws_wire(double radius_pixels);
double render_marker_dot_pixels(double radius_pixels);
/* World size of one screen pixel at `distance` (the inverse of the pinhole
 * projection above). Sub-pixel bodies are drawn as dots RENDER_DOT_PIXELS
 * wide in this many world units, so they stay visible but tiny. */
double render_world_units_per_pixel(double distance, double fovy_degrees, double viewport_height);
#define RENDER_DOT_PIXELS 2.5

/* Sample stride for drawing a trail of `point_count` samples whose on-screen
 * path length is about `extent_pixels`: roughly one drawn point every
 * RENDER_TRAIL_PIXELS_PER_POINT pixels (never fewer than
 * RENDER_TRAIL_MIN_POINTS), and never finer than `base_stride`, the renderer's
 * fixed segment budget. A Jovian moon's trail seen from Saturn spans a few
 * pixels and needs a handful of points, not a thousand. A 4 px chord on a
 * curve of radius 20 px strays 0.1 px from the arc, below what a 1 px line
 * shows; finer budgets (2 px, a 24-point floor) cost the 300-trail Saturn
 * scene a third of its frame rate on a throttled phone (SPEC A97). */
#define RENDER_TRAIL_PIXELS_PER_POINT 4.0
#define RENDER_TRAIL_MIN_POINTS 12
size_t render_trail_stride_for_extent(size_t point_count, size_t base_stride, double extent_pixels);

/* The four side planes of the camera's view pyramid, for skipping trail
 * segments that cannot appear on screen (presentation only). A segment is
 * invisible when both endpoints lie outside the same plane, i.e. when their
 * outcodes share a bit; that test never hides a visible segment, it only
 * misses some invisible ones. The planes pass through the camera, so a point
 * behind it is always outside at least one. `margin` widens the view (0.05
 * is 5%) so a line's width at the screen edge is never cut. */
typedef struct RenderFrustum {
    Vec3d apex;
    Vec3d normal[4];
} RenderFrustum;
RenderFrustum render_frustum(Vec3d apex, Vec3d forward, Vec3d up, double fovy_degrees, double aspect, double margin);
unsigned render_frustum_outcode(const RenderFrustum *frustum, Vec3d point);
/* Conservative oriented-ellipse frustum cull: tests the 4 bounding corners
 * C +/- ((a * spread + pad) * periapsis) +/- ((b * spread + pad) * ahead)
 * where C = focus - (e * a * spread) * periapsis. Since every true or
 * illustrative-spread ellipse point lies in that convex rectangle, all four
 * corners sharing a frustum outcode bit guarantees zero false culls even when
 * the camera sits inside the parent-centered bounding sphere. */
bool render_frustum_culls_ellipse(const RenderFrustum *frustum, Vec3d focus, Vec3d periapsis, Vec3d ahead,
    double semi_major_units, double semi_minor_units, double eccentricity, double spread_factor, double pad_units);

/* Trim a trail segment a->b to the part outside a body's drawn sphere, so a
 * trail meets the planet's surface instead of running to its centre and
 * poking out of it. Returns false when the whole segment lies inside. Assumes
 * at most one endpoint is inside, which holds for a body's own trail. */
bool render_clip_segment_outside_sphere(Vec3d *a, Vec3d *b, Vec3d center, double radius);

/* Trim a segment a->b to the part(s) outside a sphere, even when both
 * endpoints lie outside it and the chord pierces through. Writes 0, 1 or 2
 * outside sub-segments with parameter bounds t0, t1 in [0, 1]; returns the
 * number of outside segments. Used only when own_fade is active. */
int render_clip_chord_outside_sphere(Vec3d a, Vec3d b, Vec3d center, double radius,
    Vec3d out_a[2], Vec3d out_b[2], double t0[2], double t1[2]);

/* Opacity factor for a point of a body's own trail or orbit guide seen from
 * `camera`: 0 where the point lies in front of the body's drawn disc, rising
 * smoothly to 1 at 1.6 disc radii (angular). The path really does pass in
 * front of the body there, but drawn over the framed disc it reads as a line
 * stabbing into the planet. Points beyond the body's centre (hidden by depth)
 * and points away from the disc are untouched. Presentation only. */
float render_own_disc_fade(Vec3d point, Vec3d camera, Vec3d center, double radius);

/* Opacity factor for an orbit guide or trail whose orbit plane has normal
 * `orbit_normal`, seen along `view` (camera toward the parent). Seen edge-on
 * an ellipse collapses onto a line where its near and far halves, the trail
 * and the guide all stack, so additive lines pile up into a bright streak
 * (Saturn's moons over the edge-on rings, the planets' orbits in the view
 * from Earth). The factor is 0.3 edge-on, rising to 1 once the plane is
 * tilted 20 degrees toward the eye; zero vectors give 1. */
float render_edge_on_fade(Vec3d orbit_normal, Vec3d view);

/* Orbit guides (SPEC A107): the closed two-body conic (Kepler ellipse)
 * through a body's current parent-relative position and velocity, drawn as a
 * faint full orbit so the shape of every path reads at a glance. This is the
 * osculating orbit: it is what the body would follow if only its parent pulled
 * on it, so perturbations make it drift slowly; the trail is the measured
 * path. Presentation only, recomputed from SI state every frame and never
 * written back (V10).
 *
 * `periapsis` and `ahead` are unit vectors in the orbit plane: toward
 * periapsis and 90 degrees further along the motion. A point at eccentric
 * anomaly E sits at a (cos E - e) periapsis + b sin E ahead from the focus
 * (the parent), with b = a sqrt(1 - e^2). Meters. */
typedef struct RenderOrbitGuide {
    double semi_major_m, semi_minor_m, eccentricity;
    Vec3d periapsis, ahead;
} RenderOrbitGuide;
/* Fills `out` and returns true for a bound, non-degenerate orbit; open
 * (parabolic/hyperbolic), radial or massless cases return false and are not
 * drawn. mu = G (M_parent + m_body) in m^3/s^2. */
bool render_orbit_guide(Vec3d relative_position_m, Vec3d relative_velocity_mps, double mu, RenderOrbitGuide *out);
/* Focus-relative point (meters) at eccentric anomaly E, given cos E and
 * sin E: the renderer steps E with a rotation instead of calling cos/sin for
 * every vertex (WebAssembly trig is slow). */
Vec3d render_orbit_guide_point(const RenderOrbitGuide *guide, double cos_e, double sin_e);
/* Segments for a guide whose semi-major axis spans `semi_major_pixels` on
 * screen: about one per RENDER_ORBIT_GUIDE_PIXELS_PER_SEGMENT of
 * circumference within [MIN, MAX]; 0 when the orbit is too small to show a
 * shape (it would be a smudge over the body's dot). */
#define RENDER_ORBIT_GUIDE_MIN_PIXELS 6.0
/* A chord s pixels long on a curve of radius R strays s^2 / 8R from it: 10 px
 * chords stay within a quarter pixel once an orbit is 50 px across. */
#define RENDER_ORBIT_GUIDE_PIXELS_PER_SEGMENT 10.0
#define RENDER_ORBIT_GUIDE_MIN_SEGMENTS 24
#define RENDER_ORBIT_GUIDE_MAX_SEGMENTS 360
int render_orbit_guide_segments(double semi_major_pixels);

/* Eclipse shadows (SPEC A111). Seen from a surface point, an occluding sphere
 * of angular radius `occluder_radius` sits `separation` radians from the
 * Sun's centre, whose disc has angular radius `sun_radius`. Returns the
 * fraction of sunlight it removes: 1 in the umbra, 0 outside the penumbra,
 * a smooth ramp between, and at most (rho / sigma)^2 when the occluder is
 * smaller than the Sun (an annular eclipse). The lighting shader evaluates the
 * same expression; keep the two identical. */
double render_eclipse_fraction(double separation, double occluder_radius, double sun_radius);
#define RENDER_MAX_SHADOW_CASTERS 4
/* A caster for the shader, from true SI geometry (SPEC A111): `offset` is
 * the caster's position relative to the receiver and `radius` its radius,
 * both times `scale` (the receiver's drawn radius per true metre), so the
 * shader sees an exact scaled copy of the real configuration around the
 * drawn receiver. Returns false when the caster is not sunward or its shadow
 * cylinder, widened by the penumbra, misses the receiver; `gap` (scaled) says
 * how clearly it misses (more negative = nearer the shadow line). */
typedef struct RenderEclipseCaster {
    Vec3d offset;
    double radius, gap;
} RenderEclipseCaster;
bool render_eclipse_caster(Vec3d receiver_m, double receiver_radius_m, Vec3d caster_m, double caster_radius_m,
    Vec3d sun_m, double sun_radius_m, double scale, RenderEclipseCaster *out);

/* Screen markers (SPEC A108), drawn after the 3D scene. A planet or dwarf
 * planet smaller than RENDER_RING_MARKER_MAX_RADIUS_PIXELS on screen gets a
 * thin ring around its dot so it can be found among the stars; the selected
 * body gets four corner brackets `render_selection_bracket_half_size` pixels
 * from its centre (always outside its drawn disc). */
#define RENDER_RING_MARKER_MAX_RADIUS_PIXELS 4.0
#define RENDER_RING_MARKER_RADIUS_PIXELS 7.0
#define RENDER_SELECTION_MIN_HALF_PIXELS 13.0
/* Brackets around a body already filling much of the view only add noise;
 * the amber label and the inspector name it. */
#define RENDER_SELECTION_MAX_RADIUS_PIXELS 90.0
bool render_selection_wants_brackets(double radius_pixels);
/* Radius (CSS pixels) of the ring around the body under the pointer (A118):
 * always clear of the drawn disc and at least a ring marker's size. */
double render_hover_ring_radius(double radius_pixels);
bool render_body_wants_ring_marker(BodyKind kind, double radius_pixels);
double render_selection_bracket_half_size(double radius_pixels);

/* Click to select (SPEC A112). Each candidate is a body's projected centre,
 * its drawn radius in pixels, its kind and whether it is in front of the
 * camera. A click picks the body whose disc contains the pointer (the one
 * nearest its centre if several do); otherwise the body whose edge is within
 * RENDER_PICK_SLOP_PIXELS, where a planet beats a moon closer than 3 px of it
 * in score. Returns -1 when nothing is near. */
typedef struct RenderPickCandidate {
    float x, y, radius_pixels;
    BodyKind kind;
    bool in_front;
} RenderPickCandidate;
#define RENDER_PICK_SLOP_PIXELS 14.0f
int render_pick_body(const RenderPickCandidate *candidates, size_t count, float x, float y);
/* How far down text spanning [x0, x1] may reach (A145): `bottom`, or the top
 * of the highest page panel (x, y, width, height in screen pixels) that
 * crosses that span and reaches below its top. */
/* First trail point to draw when a trail circles its parent (A152): enough
 * evenly spaced samples (`interval_s` apart) for `periods` orbits of
 * `period_s`, plus the live endpoint; 0 (the whole trail) when the orbit is
 * unbound or the spacing unknown. */
size_t render_trail_first_point(size_t point_count, double interval_s, double period_s, double periods);
/* True when samples `interval_s` apart give fewer than 12 per orbit of
 * `period_s` (A152): the trail would draw a polygon, so it gives way to the
 * orbit guide. False when the period is unknown. */
bool render_trail_too_coarse(double interval_s, double period_s);
double render_clear_above(const double (*rects)[4], int count, double x0, double x1, double bottom);
/* Lift a bottom-aligned box [x0, x1] x [bottom - height, bottom] above any
 * panel in `rects` it crosses and overlaps, keeping `gap` pixels clear. */
double render_clear_box_above(const double (*rects)[4], int count, double x0, double x1,
    double height, double gap, double bottom);

/* Resolution governor (SPEC A116). The browser draws at up to 2 backing
 * pixels per CSS pixel; a phone GPU that cannot fill that many pixels would
 * stutter. After a warm-up of RENDER_GOVERNOR_WARMUP_SECONDS, frames slower
 * than RENDER_GOVERNOR_SLOW_FRAME_SECONDS add their time to a debt that fast
 * frames pay back at twice the rate; RENDER_GOVERNOR_DEBT_SECONDS of debt
 * lowers the scale by 0.5 (never below 1). It never climbs back, so it cannot
 * oscillate. Frames over RENDER_GOVERNOR_STALL_SECONDS are stalls (hidden
 * tab, debugger) and are ignored: the app's own stall bound
 * (SOLAR_APP_STALL_FRAME_SECONDS), so a device running at 2 fps still counts.
 * A CPU-bound run (Saturn family at top speed) can also trip it: sharpness is
 * traded for frame rate, never simulation time. */
#define RENDER_GOVERNOR_WARMUP_SECONDS 3.0f
#define RENDER_GOVERNOR_SLOW_FRAME_SECONDS (1.0f / 48.0f)
#define RENDER_GOVERNOR_DEBT_SECONDS 2.0f
#define RENDER_GOVERNOR_STALL_SECONDS 1.0f
typedef struct RenderResolutionGovernor {
    float scale, elapsed_seconds, debt_seconds;
} RenderResolutionGovernor;
void render_resolution_governor_init(RenderResolutionGovernor *governor, float max_scale);
float render_resolution_governor_update(RenderResolutionGovernor *governor, float frame_seconds);

/* Off-screen markers (SPEC A119): a body outside the view is marked at the
 * edge, where the direction toward it (dx right, dy down, in any units) leaves
 * the rectangle of half-size (half_width, half_height) shrunk by `inset`.
 * Writes the point relative to the view's centre. No direction (a body dead
 * behind the camera) points down. */
void render_edge_anchor(double dx, double dy, double half_width, double half_height, double inset, double *x, double *y);

/* Slide an off-screen marker's box (x, y, w, h) along the view edge it sits
 * on until it clears `blocker` (the rectangle of a page panel floating over
 * the canvas), staying within [lo, hi] on the sliding axis. `vertical` slides
 * along a left or right edge. Returns the offset applied (0 when clear or when
 * no position fits). */
double render_slide_past(double x, double y, double w, double h, const double blocker[4], bool vertical,
    double lo, double hi);

/* Small-body cloud (SPEC A121): a sample of the atlas's heliocentric orbits
 * (tools/belt_sample.py writes assets/belt/small_bodies.bin) drawn as points
 * that move on their two-body conics about the Sun, the same model as the
 * atlas (catalog_coordinate). Presentation only: never part of the N-body
 * state, the CSV or the inspector. Angles in radians; `mean_anomaly0` at the
 * scene epoch (JD 2461200.5). */
#define RENDER_BELT_CAPACITY (4u * 16383u)
typedef enum RenderBeltKind {
    RENDER_BELT_MAIN = 0, RENDER_BELT_TROJAN = 1, RENDER_BELT_NEAR_EARTH = 2, RENDER_BELT_OUTER = 3, RENDER_BELT_MARS_CROSSER = 4
} RenderBeltKind;
typedef struct RenderBeltBody {
    float a_au, e, inclination, node, periapsis, mean_anomaly0;
    unsigned char kind;
} RenderBeltBody;
/* Decode the sample file; returns the number of bodies, 0 for a bad header,
 * truncated data or more than `capacity` records. */
size_t render_belt_decode(const unsigned char *bytes, size_t length, RenderBeltBody *out, size_t capacity);
/* Mean motion (rad/day) of a heliocentric orbit with semi-major axis `a_au`. */
double render_belt_mean_motion(double a_au);
/* Heliocentric position in simulation axes (AU) `days` after the scene
 * epoch. The vertex shader in render_resources.c computes the same thing in
 * single precision; keep the two identical. */
Vec3d render_belt_position(const RenderBeltBody *body, double days);
/* Precompute static 3D perifocal basis vectors in simulation axes (AU):
 * P = a * R_sim * (1, 0, 0), Q = a * sqrt(1 - e^2) * R_sim * (0, 1, 0).
 * Used at mesh load time so belt_vertex_shader skips static trig & sqrt. */
void render_belt_basis(const RenderBeltBody *body, float out_p[3], float out_q[3]);
/* Per-mesh radial bounds registry shared between render_resources.c (upload)
 * and renderer.c (CPU frustum/density culling) without modifying renderer.h. */
void render_belt_set_mesh_bounds(unsigned int vao_id, const void *sentinel, float max_apoapsis_au, float max_a_au);
bool render_belt_get_mesh_bounds(unsigned int vao_id, const void *sentinel, float *max_apoapsis_au, float *max_a_au);
void render_belt_clear_mesh_bounds(unsigned int vao_id, const void *sentinel);

/* Faint ring systems (SPEC A122, A126) from the NASA NSSDC ring fact sheets:
 * each ring's mean radius, width and normal optical depth. Uranus's ten
 * narrow rings, Neptune's Galle, Le Verrier, Lassell and Adams rings (the
 * Adams arcs and Arago, without a depth, are not modelled) and Jupiter's halo,
 * main and gossamer rings. Saturn keeps its texture map. Presentation only. */
typedef struct RenderRing {
    const char *name;
    double radius_m, width_m, optical_depth;
} RenderRing;
typedef struct RenderRingSystem {
    BodyId planet;
    double planet_radius_m, inner_m, outer_m; /* the strip and mesh span */
    /* Extent used for framing and moon clearance: the main rings. Jupiter's
     * gossamer rings are dust from Amalthea and Thebe, which orbit inside
     * them, so they do not count. */
    double extent_m;
    /* Fraction of the rings' light from fine dust, which scatters forward:
     * it sets the backlit glow (SPEC A127). Approximate, from the Voyager and
     * Galileo photometry (Jupiter's rings are dust; Neptune's 20-70 %, 0.5
     * drawn; Uranus's narrow rings are dust-poor). */
    double dust_fraction;
    const RenderRing *rings;
    size_t count;
    unsigned char rgb[3];
} RenderRingSystem;
#define RENDER_RING_SYSTEM_COUNT 3
/* A moon counts as beyond a planet's drawn rings only past this factor of
 * their outer edge: Thebe's eccentric orbit straddles Jupiter's gossamer edge
 * (the ring is its own dust), and must not flip between clearances each
 * revolution (review fix). */
#define RENDER_RING_CLEARANCE_MARGIN 1.1
const RenderRingSystem *render_ring_system_at(size_t index);
/* The table-driven ring system of a planet, or NULL (Saturn has its map). */
const RenderRingSystem *render_ring_system(BodyId planet);
/* Dusty rings (dust fraction at least one half: Jupiter's, Neptune's) are
 * optically thin: they scatter sunlight toward the eye but block almost none
 * of what lies behind (tau ~ 1e-6 to 1e-4). They are drawn additively, so the
 * illustrative opacity boost can brighten but never lays a dark veil over the
 * grid, stars or planet. Uranus's dark, dense narrow rings keep alpha blending. */
bool render_ring_system_adds_light(const RenderRingSystem *system);
/* Real scale: area coverage, so a 2 km ring fills a fifth of a 10 km texel
 * and the rings are as faint as they really are. */
#define RENDER_RING_STRIP_WIDTH 1024
void render_ring_strip(const RenderRingSystem *system, unsigned char *rgba);
/* Illustrative scale: every ring fills the texels it touches at opacity
 * 0.12 (log10 tau + 7.5), times 0.35 for rings wider than two texels, within
 * [0.03, 0.85]. Narrow dense rings read as lines about a pixel wide; broad
 * dusty rings stay ghostly. A render-only widening, like enlarged bodies. */
#define RENDER_RING_ILLUSTRATIVE_WIDTH 128
void render_ring_strip_illustrative(const RenderRingSystem *system, unsigned char *rgba);

/* Scale bar (SPEC A123): given metres per pixel at the camera target's depth
 * and the widest bar wanted (pixels), the longest round distance that fits:
 * 1, 2 or 5 times a power of ten in km, or in AU once that is at least
 * 0.1 AU. Fills the bar's true length, its width in pixels and a label with
 * grouped digits ("100 000 km", "2 AU"). False for degenerate input. */
typedef struct RenderScaleBar {
    double length_m, pixels;
    char label[32];
} RenderScaleBar;
bool render_scale_bar(double meters_per_pixel, double max_pixels, RenderScaleBar *out);

/* Constellation lines (SPEC A124): the IAU stick figures (d3-celestial,
 * BSD 3-Clause, tools/constellations.py) as unit directions in simulation
 * axes. Presentation only. */
size_t render_constellation_count(void);
bool render_constellation_segment(size_t index, Vec3d *a, Vec3d *b);

/* Bright-star catalogue (SPEC A165): the 5,044 stars to visual magnitude 6
 * from d3-celestial (BSD 3-Clause, tools/stars.py), as unit ICRF directions
 * in simulation axes with V magnitude and B-V colour index. */
size_t render_star_count(void);
bool render_star(size_t index, Vec3d *direction, float *magnitude, float *bv);
/* Faintest magnitude drawn for a vertical field of `fovy_degrees`: 4.5 from
 * 30 degrees up (the sky map already carries the faint stars as a glow, and
 * each catalogue point costs fill rate: drawing all 5,044 halved a software
 * renderer's frame rate), rising smoothly in log field to 8.0 at 1 degree and
 * below, so a narrowing telescope field reveals faint stars down to V = 8.0. */
double render_star_limit_magnitude(double fovy_degrees);
/* How many catalogue stars (stored brightest first) reach that limit. */
size_t render_star_draw_count(double fovy_degrees);

/* Faint telescopic star catalogue (6.0 < V <= 8.0, "SST2" 24-bit RA/Dec
 * binary in assets/sky/stars_faint.bin; legacy "SSTF" 16-bit also decoded).
 * Chunked into <= 16,000-quad meshes (<= 64,000 vertices) to stay within
 * 16-bit WebGL vertex indices, and drawn only when vertical field of view is
 * below 15 degrees so wide views keep 921 stars. */
#define RENDER_FAINT_STAR_CHUNK_CAPACITY 16000u
#define RENDER_FAINT_STAR_MAX_CHUNKS 8u
#define RENDER_FAINT_STAR_CAPACITY (RENDER_FAINT_STAR_CHUNK_CAPACITY * RENDER_FAINT_STAR_MAX_CHUNKS)
#define RENDER_FAINT_STAR_DRAW_MAX_FOVY 15.0

typedef struct RenderFaintStar {
    Vec3d direction;
    float magnitude, bv;
    short mag_centi;
} RenderFaintStar;

bool render_faint_stars_header(const unsigned char *bytes, size_t length, size_t capacity, size_t *out_count);
size_t render_faint_stars_decode(const unsigned char *bytes, size_t length, RenderFaintStar *out, size_t capacity);
int render_faint_star_chunks(size_t total, size_t chunk_capacity, size_t *chunk_counts, int max_chunks);
size_t render_faint_star_draw_count(const short *mag_centi, size_t total, double limit_magnitude);
/* How a star is drawn: a soft point `radius_px` CSS pixels in half-width with
 * peak `intensity` (0-1) and colour `r, g, b` (0-1). Flux follows Pogson's
 * scale, 10^(-0.4 m); size and intensity grow with its logarithm (log10 of
 * the flux over a 6th-magnitude star, 0 to ~3), so Sirius is a clear disc and
 * the faintest stars a dim pixel. Colour: B-V to temperature (Ballesteros
 * 2012), then to an approximate blackbody RGB, half-way to white because
 * stars look nearly white to the eye. Presentation only. */
typedef struct RenderStarLook {
    float radius_px, intensity, r, g, b;
} RenderStarLook;
RenderStarLook render_star_look(float magnitude, float bv);
/* Blackbody colour (0-1 RGB, the brightest channel 1) of `kelvin`, from
 * Tanner Helland's fit to the CIE colour-matching tables (1000-40000 K). */
void render_blackbody_rgb(double kelvin, float rgb[3]);

/* Name labels drawn in the canvas (presentation only). The Sun, planets and
 * dwarf planets are always named; the selected body always is; moons and small bodies are
 * named once their family is zoomed in (at least
 * RENDER_LABEL_MIN_SEPARATION_PIXELS from their parent on screen), when they
 * are drawn at least RENDER_LABEL_MIN_RADIUS_PIXELS across and have a known
 * size (unknown-radius wire markers stay unnamed unless selected). */
#define RENDER_LABEL_MIN_SEPARATION_PIXELS 36.0
#define RENDER_LABEL_MIN_RADIUS_PIXELS 2.0
/* The view from Earth (A149): a moon of the target is labelled however small
 * its disc, once it is `parent_separation_pixels` clear of the planet. */
bool render_sky_moon_wants_label(bool known_radius, double parent_separation_pixels);
/* Real scale: moons with a known radius that stand clear of their parent
 * are labelled even as points of light, consistent with From Earth. */
bool render_real_moon_wants_label(bool known_radius, double parent_separation_pixels);
/* Illustrative spreading of a compact moon system (A155): the factor a moon's
 * true distance is multiplied by, past its enlarged parent's clearance. Mars
 * (Phobos and Deimos within seven Mars radii) gets 40, so the pair reads as
 * two orbits; others 1 (Earth's Moon keeps its own eightfold rule).
 * Presentation only. */
double render_moon_spread_factor(BodyId parent);
bool render_body_wants_label(BodyKind kind, bool selected, bool known_radius, double radius_pixels,
    double parent_separation_pixels);

/* A label's screen rectangle and importance. render_declutter_labels keeps
 * the most important labels and hides any label that would overlap one
 * already placed, so a crowded inner solar system stays readable. */
typedef struct RenderLabelBox {
    float x, y, width, height;
    int priority;
    bool visible;
} RenderLabelBox;
/* Sets `visible`; a rejected label's priority is overwritten with INT_MIN. */
void render_declutter_labels(RenderLabelBox *boxes, size_t count);

typedef struct RenderLabelDisc {
    float x, y, radius;
} RenderLabelDisc;

typedef struct RenderLabelObstacles {
    const double (*rects)[4];
    int rect_count;
    const RenderLabelDisc *discs;
    size_t disc_count;
    float disc_margin;
} RenderLabelObstacles;

bool render_rect_overlaps_circle(float x, float y, float width, float height, float cx, float cy, float radius);
/* Priority-ordered declutter that also rejects or flips labels clear of fixed
 * screen obstacles (HUD, panels, scale bar) and other bodies' discs (except
 * `owner_disc[i]`, or -1 for none). `candidates` may be NULL. */
void render_declutter_labels_with_obstacles(RenderLabelBox *boxes, const RenderLabelBox (*candidates)[4],
    const int *candidate_counts, const int *owner_disc, size_t count, const RenderLabelObstacles *obstacles);

/* Julian date of the J2000.0 epoch (2000 January 1, 12:00 TDB). */
#define RENDER_J2000_JD 2451545.0

/* Strength of the Sun's glare billboards for a disc `disc_pixels` in radius
 * on screen. Glare is what an eye or camera makes of an unresolved point too
 * bright to image; once the disc is resolved it would only veil the view, so
 * the glare fades from full strength at 16 px to a tenth at 300 px (smooth in
 * log size). Presentation only. */
float render_sun_glare_strength(double disc_pixels);
/* Normalized glow intensity at fraction `r` (0 = centre, 1 = edge) of the
 * Sun's halo billboard; 0 at and beyond the edge. */
float render_glow_intensity(double r);
/* Normalized inner K-corona intensity at fraction `r` (0 = centre, 1 = edge
 * at 2.2 R_sun) of the permanent solar corona billboard; 0 at and beyond 1. */
float render_sun_corona_intensity(double r);
/* Width in render units of the Sun's wide glare billboard: at least 7 R_sun
 * close up, with an angular floor in wide-field From Earth views so the Sun
 * keeps its presence across 40-70 deg skies without bloating zoomed views. */
float render_sun_glare_size(double sun_radius, double reference_distance, double fovy_degrees, bool from_earth);

/* UV sphere with radius 1, +Y north. Longitude λ (east-positive) maps to
 * position (cos λ cos φ, sin φ, -sin λ cos φ), matching the simulation's
 * proper rotation (ecliptic +Y = simulation -Z), and to u = (λ + π) / 2π so
 * standard equirectangular maps (longitude 0 at the image centre, north at the
 * top) wrap correctly. `slices` meridians by `rings` latitude bands. */
size_t render_sphere_vertex_count(int slices, int rings);
size_t render_sphere_index_count(int slices, int rings);
bool render_build_sphere(int slices, int rings, float *positions, float *normals, float *texcoords,
    unsigned short *indices);

/* Flat annulus in the body's equatorial (XZ) plane with normal +Y, radii in
 * body radii. u runs radially (0 = inner edge, 1 = outer) to match a ring
 * opacity strip; each segment duplicates its seam vertices so u never wraps. */
size_t render_ring_vertex_count(int segments);
size_t render_ring_index_count(int segments);
bool render_build_ring(int segments, float inner_radius, float outer_radius, float *positions,
    float *normals, float *texcoords, unsigned short *indices);

#endif
