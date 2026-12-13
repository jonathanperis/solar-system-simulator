#include <raylib.h>
#include <rlgl.h>
#include <errno.h>
#include <limits.h>
#include <math.h>
#include <string.h>
#include <stdio.h>
#include <stdlib.h>

#if defined(PLATFORM_WEB)
#include <emscripten/emscripten.h>

/* Cache canvas CSS size via ResizeObserver instead of calling
 * getBoundingClientRect() at 120 Hz inside the animation loop. */
EM_JS(int, solar_web_initial_canvas_width, (void), {
    const wrap = document.querySelector('.canvas-wrap') || Module.canvas;
    if (!wrap) return 1280;
    if (Module._solarCanvasWrap !== wrap) {
        Module._solarCanvasWrap = wrap;
        const update = () => {
            const rect = wrap.getBoundingClientRect();
            const canvas = Module.canvas;
            Module._solarCanvasW = Math.max(1, Math.round(rect.width || (canvas && (canvas.clientWidth || canvas.width)) || 1280));
            Module._solarCanvasH = Math.max(1, Math.round(rect.height || (canvas && (canvas.clientHeight || canvas.height)) || 720));
        };
        update();
        if (Module._solarResizeObserver) Module._solarResizeObserver.disconnect();
        if (typeof ResizeObserver === 'function') {
            Module._solarResizeObserver = new ResizeObserver(update);
            Module._solarResizeObserver.observe(wrap);
        } else if (!Module._solarResizeBound) {
            Module._solarResizeBound = true;
            window.addEventListener('resize', update);
        }
    }
    return Module._solarCanvasW || 1280;
})

/* Backing pixels per CSS pixel (A114): sharp on HiDPI screens, capped at 2 so
 * a 3x phone does not shade 9 pixels for every CSS pixel. */
EM_JS(double, solar_web_pixel_ratio, (void), {
    const ratio = typeof devicePixelRatio === 'number' && devicePixelRatio > 0 ? devicePixelRatio : 1;
    return Math.min(2, Math.max(1, ratio));
})

/* Pointer cursor over a body (A118): a data attribute the stylesheet reads,
 * so no inline style is needed under the site's CSP. */
EM_JS(void, solar_web_set_hover, (int on), {
    if (Module.canvas) { if (on) Module.canvas.dataset.hover = ""; else delete Module.canvas.dataset.hover; }
})

/* Page panels floating over the canvas (HUD, inspector, dock, lesson strip),
 * as canvas-local rectangles in backing pixels; off-screen markers slide past
 * them (A119). Panels laid out beside the canvas (phones) do not overlap it. */
EM_JS(int, solar_web_overlay_rects, (float *out, int max), {
    const canvas = Module.canvas;
    if (!canvas) return 0;
    const c = canvas.getBoundingClientRect();
    const sx = canvas.width / Math.max(1, c.width), sy = canvas.height / Math.max(1, c.height);
    let n = 0;
    /* The HUD is a wide block holding a few short lines of text: block only
     * the text itself, line by line. Panels block their whole box. */
    const boxes = [];
    for (const element of document.querySelectorAll('.hud, .dock, .inspector, .lesson-strip')) {
        if (element.hidden || !element.offsetParent) continue;
        if (!element.classList.contains('hud')) { boxes.push(element.getBoundingClientRect()); continue; }
        const walker = document.createTreeWalker(element, NodeFilter.SHOW_TEXT);
        const range = document.createRange();
        for (let node = walker.nextNode(); node; node = walker.nextNode()) {
            if (!node.textContent.trim() || !node.parentElement.offsetParent) continue;
            range.selectNodeContents(node);
            const r = range.getBoundingClientRect();
            if (r.width && r.height) boxes.push(r);
        }
    }
    for (const r of boxes) {
        if (n >= max) break;
        const left = Math.max(r.left, c.left), top = Math.max(r.top, c.top);
        const right = Math.min(r.right, c.right), bottom = Math.min(r.bottom, c.bottom);
        if (right <= left || bottom <= top) continue;
        HEAPF32[(out >>> 2) + n * 4] = (left - c.left) * sx;
        HEAPF32[(out >>> 2) + n * 4 + 1] = (top - c.top) * sy;
        HEAPF32[(out >>> 2) + n * 4 + 2] = (right - left) * sx;
        HEAPF32[(out >>> 2) + n * 4 + 3] = (bottom - top) * sy;
        n++;
    }
    return n;
})

EM_JS(int, solar_web_prefers_reduced_motion, (void), {
    return typeof matchMedia === 'function' && matchMedia('(prefers-reduced-motion: reduce)').matches ? 1 : 0;
})

EM_JS(int, solar_web_initial_canvas_height, (void), {
    if (Module._solarCanvasH) return Module._solarCanvasH;
    const wrap = document.querySelector('.canvas-wrap') || Module.canvas;
    if (!wrap) return 720;
    const rect = wrap.getBoundingClientRect();
    const canvas = Module.canvas;
    const value = Math.round(rect.height || (canvas && (canvas.clientHeight || canvas.height)) || 720);
    return Math.max(1, value);
})

EM_JS(void, solar_web_report_state, (const char *body_name, const char *parent_name, const char *view_mode,
    const char *camera_target, int selected, int paused, int speed_preset, int auto_rotate,
    double elapsed_seconds, double trail_interval_seconds, int trails_failed, int has_parent,
    double distance_m, double speed_mps, double mass_kg, double radius_m, double zoom,
    int mass_quality, int radius_quality, double achieved_time_scale, double pending_seconds, int short_timescale,
    double orbital_period_s, int dated, double run_until_seconds, double earth_distance_m), {
    Module.reportState({body: UTF8ToString(body_name), parent: UTF8ToString(parent_name),
        view: UTF8ToString(view_mode), cameraTarget: UTF8ToString(camera_target), selected,
        paused: !!paused, speedPreset: speed_preset, autoRotate: !!auto_rotate,
        elapsedSeconds: elapsed_seconds, intervalSeconds: trail_interval_seconds,
        trailsFailed: !!trails_failed, hasParent: !!has_parent,
        distanceM: distance_m, speedMps: speed_mps, massKg: mass_kg, radiusM: radius_m, zoom,
        massQuality: mass_quality, radiusQuality: radius_quality,
        achievedTimeScale: achieved_time_scale, pendingSeconds: pending_seconds, shortTimescale: !!short_timescale,
        periodS: orbital_period_s, dated: !!dated,
        untilSeconds: run_until_seconds >= 0 ? run_until_seconds : null,
        earthM: Number.isFinite(earth_distance_m) ? earth_distance_m : null});
})

EM_JS(void, solar_web_add_body, (int index, const char *name, const char *group), {
    Module.addBody(index, UTF8ToString(name), UTF8ToString(group));
})

EM_JS(void, solar_web_clear_bodies, (int experiment, int count), {
    Module.clearBodies(!!experiment, count);
})

EM_JS(void, solar_web_report_lab, (int lesson, int method, double dt, double ticks, double factor,
    double acceleration, double specific_energy, double energy, double energy_change, int isolated,
    double momentum, double angular_momentum, double magnification, int trail_frame, int vectors,
    double px, double py, double pz, double vx, double vy, double vz, int contact_mode,
    double min_factor, double contact_seconds, int grid, int labels, int orbits, int follow, int touring, int belt,
    int constellations, int sky, double sky_fov, const char *sky_target, double sky_disc, double sky_elongation,
    double sky_lit), {
    Module.reportLabState({lesson, method, dt, ticks, factor, acceleration, specificEnergy: specific_energy,
        energy, energyChange: energy_change, isolated: !!isolated, momentum, angularMomentum: angular_momentum,
        magnification, trailFrame: trail_frame, vectors: !!vectors, position: [px, py, pz], velocity: [vx, vy, vz], contactMode: contact_mode,
        minFactor: min_factor, contactSeconds: contact_seconds, grid: !!grid, labels: !!labels, orbits: !!orbits,
        follow: !!follow, touring: !!touring, belt: !!belt, constellations: !!constellations,
        sky: !!sky, skyFov: sky_fov, skyTarget: UTF8ToString(sky_target), skyDisc: sky_disc,
        skyElongation: sky_elongation, skyLit: sky_lit});
})

EM_JS(void, solar_web_download_csv, (const char *data, int length), {
    Module.downloadCsv(UTF8ToString(data, length));
})

EM_JS(void, solar_web_begin_forces, (double seconds), {
    Module.forceSample = {time: seconds, rows: []};
})
EM_JS(void, solar_web_force_row, (const char *name, double magnitude, double fraction, double x, double y, double z), {
    Module.forceSample.rows.push({name: UTF8ToString(name), magnitude, fraction, vector: [x, y, z]});
})
EM_JS(void, solar_web_finish_forces, (void), { Module.reportForces(Module.forceSample); })

EM_JS(void, solar_web_initialization_failed, (void), {
    Module.onAbort("WebGL could not initialize. Check browser graphics support.");
})

EM_JS(int, solar_web_canvas_has_focus, (void), {
    return document.activeElement === Module.canvas;
})
#endif

#include "app/app_state.h"
#include "app/body_trails.h"
#include "app/orbit_camera.h"
#include "app/simulation_step.h"
#include "app/simulation_session.h"
#include "app/csv_export.h"
#include "app/input_file.h"
#include "sim/constants.h"
#include "sim/solar_system.h"
#include "render/render_scale.h"
#include "render/renderer.h"
#include "sim/experiment.h"
#include "sim/scene_epoch.h"
#include <time.h>

_Static_assert((int)APP_SCALE_ILLUSTRATIVE == (int)RENDER_SCALE_ILLUSTRATIVE
    && (int)APP_SCALE_REAL == (int)RENDER_SCALE_REAL,
    "AppScaleMode must match RenderScaleMode");
_Static_assert((int)APP_TRAILS_ABSOLUTE == (int)RENDER_TRAILS_ABSOLUTE
    && (int)APP_TRAILS_PARENT == (int)RENDER_TRAILS_PARENT
    && (int)APP_TRAILS_COROTATING == (int)RENDER_TRAILS_COROTATING,
    "AppTrailFrame must match RenderTrailFrame");

/* Cache O(N^2) diagnostics and top-6 force breakdown while paused with an
 * unchanged simulation state and selection. */
typedef struct SolarDiagCache {
    bool valid;
    uint64_t generation;
    uint64_t ticks;
    uint64_t elapsed_bits;
    size_t body_count;
    size_t selected_body_index;
    PhysicsDiagnostics diagnostics;
    size_t force_count;
    ForceContribution forces[6];
} SolarDiagCache;

typedef struct SolarApp {
    Camera3D camera;
    AppViewState view;
    SimulationSession session;
    bool vectors;
    bool grid; /* reference grid visibility (presentation only) */
    bool labels; /* in-canvas body names (presentation only) */
    bool orbits; /* osculating orbit guides (presentation only, A107) */
    bool belt;   /* small-body cloud (presentation only, A121) */
    bool constellations; /* IAU stick figures on the sky (A124) */
    bool pointer_down;
    Vector2 pointer_last;
    float pointer_travel;
    float pinch_spread;
    float interaction_hold_seconds;
    float pixel_scale; /* backing pixels per CSS pixel (A114) */
    bool gesture;      /* a two-finger gesture is in progress (never a tap) */
    Vector2 hover_at;  /* where the last hover pick looked */
    unsigned hover_frame;
    /* A120: double-click, phone gestures, follow camera and the tour. */
    double last_click_time;
    Vector2 last_click_at;
    float twist_angle;
    float press_seconds;
    bool long_pressed;
    bool touch_seen;   /* touch devices have no hover */
    uint64_t diag_generation;
    SolarDiagCache diag_cache;
#if defined(PLATFORM_WEB)
    RenderResolutionGovernor governor; /* steps HiDPI down on slow GPUs (A116) */
#endif
    RenderResources render;
    char feedback[160];
#if defined(PLATFORM_WEB)
    size_t web_body_count;
    unsigned web_report_frame;
#endif
#if !defined(PLATFORM_WEB)
    bool searching;
    char search[64];
    int search_match;
#endif
} SolarApp;

/* One C command boundary serves native shortcuts and web buttons. Values match
 * runtimeCommands in docs/src/lib/simulator.ts; physics never runs in JS. */
typedef enum SolarCommand {
    SOLAR_COMMAND_PAUSE, SOLAR_COMMAND_STEP, SOLAR_COMMAND_RESET,
    SOLAR_COMMAND_SPEED, SOLAR_COMMAND_SELECT, SOLAR_COMMAND_VIEW,
    SOLAR_COMMAND_ZOOM, SOLAR_COMMAND_ROTATE, SOLAR_COMMAND_FRAME, SOLAR_COMMAND_FRAME_BODY,
    SOLAR_COMMAND_TRAILS, SOLAR_COMMAND_VECTORS, SOLAR_COMMAND_BACKGROUND, SOLAR_COMMAND_CONTACT, SOLAR_COMMAND_GRID, SOLAR_COMMAND_LABELS,
    SOLAR_COMMAND_ORBITS, SOLAR_COMMAND_FOLLOW, SOLAR_COMMAND_TOUR, SOLAR_COMMAND_BELT, SOLAR_COMMAND_CONSTELLATIONS,
    SOLAR_COMMAND_RUN_UNTIL, SOLAR_COMMAND_SKY
} SolarCommand;

static SolarApp app;

static Vector3 orbit_camera_vec3_to_raylib(OrbitCameraVec3 vector)
{
    return (Vector3){vector.x, vector.y, vector.z};
}

static OrbitCameraVec3 raylib_vec3_to_orbit_camera(Vector3 vector)
{
    return (OrbitCameraVec3){vector.x, vector.y, vector.z};
}

static float viewport_aspect(void)
{
    return app_viewport_aspect(GetScreenWidth(), GetScreenHeight());
}

static RenderScaleMode current_render_mode(const SolarApp *state)
{
    return (RenderScaleMode)state->view.render_mode;
}

static void sync_renderer_morph(const SolarApp *state)
{
    if (state->view.morph_seconds < SOLAR_APP_FLIGHT_SECONDS) {
        float t = fminf(state->view.morph_seconds / SOLAR_APP_FLIGHT_SECONDS, 1.0f);
        renderer_set_scale_morph((RenderScaleMode)state->view.morph_from, t * t * t * (t * (t * 6.0f - 15.0f) + 10.0f));
    } else {
        renderer_set_scale_morph(current_render_mode(state), 1.0f);
    }
}

static const SolarDiagCache *cached_diag_forces(SolarApp *state)
{
    const SimulationSession *session = &state->session;
    SolarDiagCache *cache = &state->diag_cache;
    uint64_t elapsed_bits = 0;
    memcpy(&elapsed_bits, &session->system.elapsed_seconds, sizeof(elapsed_bits));
    if (!cache->valid || cache->generation != state->diag_generation
        || cache->ticks != session->clock.ticks
        || cache->elapsed_bits != elapsed_bits
        || cache->body_count != session->system.body_count
        || cache->selected_body_index != session->selected_body_index) {
        cache->diagnostics = physics_diagnostics(&session->system);
        cache->force_count = physics_force_breakdown(&session->system, session->selected_body_index, cache->forces, 6);
        cache->generation = state->diag_generation;
        cache->ticks = session->clock.ticks;
        cache->elapsed_bits = elapsed_bits;
        cache->body_count = session->system.body_count;
        cache->selected_body_index = session->selected_body_index;
        cache->valid = true;
    }
    return cache;
}

static void apply_orbit_camera(Camera3D *camera, const OrbitCameraState *state, Vector3 target)
{
    OrbitCameraVec3 orbit_target = raylib_vec3_to_orbit_camera(target);

    camera->target = target;
    camera->position = orbit_camera_vec3_to_raylib(orbit_camera_position(orbit_target, state));
}

static size_t camera_target_index(const SolarApp *state)
{
    return app_camera_target_index(&state->session.system, state->session.selected_body_index, state->view.system_framed);
}

/* Pointer input on the canvas (A112): one finger or the left mouse button
 * turns the view, two fingers pinch-zoom, and a press released without
 * moving selects the body under it. Presentation and selection only. */
#define SOLAR_INTERACTION_HOLD_SECONDS 4.0f
#define SOLAR_CLICK_SLOP_PIXELS 5.0f
static void solar_app_command(SolarApp *state, SolarCommand command, int value);
static void frame_selected_system(SolarApp *state, bool face_sun);
static void step_out(SolarApp *state);
static void sky_leave(SolarApp *state);
static void handle_pointer(SolarApp *state, float dt)
{
    int touches = GetTouchPointCount();
    if (touches > 0) {
        state->touch_seen = true;
    } else if (state->touch_seen) {
        Vector2 delta = GetMouseDelta();
        if (delta.x != 0.0f || delta.y != 0.0f) state->touch_seen = false;
    }
    /* A two-finger gesture stays a gesture until every finger is up: lifting
     * them one at a time must not end in a tap (review fix). */
    if (touches >= 2) state->gesture = true;
    else if (touches == 0 && !IsMouseButtonDown(MOUSE_BUTTON_LEFT)) {
        if (state->gesture) state->pointer_down = false;
        state->gesture = false;
    }
    if (state->gesture && touches == 1) {
        state->pinch_spread = 0.0f;
        return;
    }
    if (touches >= 2) {
        Vector2 a = GetTouchPosition(0), b = GetTouchPosition(1);
        float spread = hypotf(a.x - b.x, a.y - b.y);
        if (state->pinch_spread > 0.0f && spread > 0.0f) {
            if (state->view.sky) state->view.sky_fov = orbit_camera_sky_zoom(state->view.sky_fov, state->pinch_spread / spread);
            else orbit_camera_pinch(&state->view.orbit_camera, spread / state->pinch_spread);
        }
        /* Two fingers turning about each other turn the view (A120). */
        float angle = atan2f(b.y - a.y, b.x - a.x);
        if (state->pinch_spread > 0.0f && !state->view.sky) {
            float turn = angle - state->twist_angle;
            if (turn > PI) turn -= 2 * PI;
            if (turn < -PI) turn += 2 * PI;
            orbit_camera_drag(&state->view.orbit_camera, -turn * (float)GetScreenHeight() / PI, 0.0f, (float)GetScreenHeight());
        }
        state->twist_angle = angle;
        state->pinch_spread = spread;
        state->view.steered = true;
        state->view.touring = false;
        /* A pinch is never a click, and lifting one finger must not jump. */
        state->pointer_down = false;
        state->pointer_travel = 1e9f;
        state->interaction_hold_seconds = SOLAR_INTERACTION_HOLD_SECONDS;
        return;
    }
    state->pinch_spread = 0.0f;
    bool down = touches == 1 || IsMouseButtonDown(MOUSE_BUTTON_LEFT);
    Vector2 at = touches == 1 ? GetTouchPosition(0) : GetMousePosition();
    if (down) {
        state->view.touring = false; /* any press ends the tour */
        if (state->pointer_down) {
            float dx = at.x - state->pointer_last.x, dy = at.y - state->pointer_last.y;
            state->pointer_travel += (fabsf(dx) + fabsf(dy)) / state->pixel_scale;
            if (state->pointer_travel > SOLAR_CLICK_SLOP_PIXELS && (dx != 0.0f || dy != 0.0f)) {
                /* From Earth, dragging looks around the sky (A144): the stars
                 * follow the pointer at the field's own scale. */
                if (state->view.sky) {
                    float h = (float)GetScreenHeight();
                    state->view.sky_yaw += orbit_camera_sky_drag_radians(dx, state->camera.fovy, h);
                    state->view.sky_pitch += orbit_camera_sky_drag_radians(dy, state->camera.fovy, h);
                } else orbit_camera_drag(&state->view.orbit_camera, dx, dy, (float)GetScreenHeight());
                state->interaction_hold_seconds = SOLAR_INTERACTION_HOLD_SECONDS;
                state->view.steered = true;
            }
            /* A finger held still on a body for half a second shows its
             * name and numbers, like a mouse hover (A120). Uses stall-filtered dt. */
            state->press_seconds += dt;
            if (touches == 1 && !state->long_pressed && state->pointer_travel <= SOLAR_CLICK_SLOP_PIXELS
                && state->press_seconds >= 0.5f) {
                int under = renderer_pick_target(at);
                if (under < 0) under = renderer_pick_body(&state->session.system, current_render_mode(state),
                    state->view.shown_origin, state->camera, at);
                if (under >= 0) {
                    state->view.hovered = under;
                    state->long_pressed = true;
                }
            }
        } else {
            state->pointer_travel = 0.0f;
            state->press_seconds = 0.0f;
            state->long_pressed = false;
            if (touches == 1) state->view.hovered = -1; /* a new touch clears a long-press tag */
        }
        state->pointer_last = at;
        state->pointer_down = true;
        return;
    }
    /* Hover (A118): a mouse resting on a body names and rings it. Touch
     * screens keep a long-press tag until the next touch. */
    int hovered = state->touch_seen ? state->view.hovered : -1;
    if (!state->touch_seen && IsCursorOnScreen()) {
        /* Picking projects every body: redo it when the mouse moves, and
         * otherwise every fourth frame (bodies and the camera drift only a
         * pixel or two in that time). */
        Vector2 mouse = GetMousePosition();
        bool moved = mouse.x != state->hover_at.x || mouse.y != state->hover_at.y || (++state->hover_frame & 3) == 0;
        if (moved) {
            hovered = renderer_pick_target(mouse);
            if (hovered < 0) hovered = renderer_pick_body(&state->session.system, current_render_mode(state),
                state->view.shown_origin, state->camera, mouse);
            state->hover_at = mouse;
        } else {
            hovered = state->view.hovered;
        }
    }
    if (hovered != state->view.hovered) {
        state->view.hovered = hovered;
#if defined(PLATFORM_WEB)
        solar_web_set_hover(hovered >= 0);
#endif
    }
    if (state->pointer_down && state->pointer_travel <= SOLAR_CLICK_SLOP_PIXELS && !state->long_pressed) {
        /* Labels and off-screen markers first (A119), then the bodies. */
        int picked = renderer_pick_target(state->pointer_last);
        if (picked < 0) picked = renderer_pick_body(&state->session.system, current_render_mode(state),
            state->view.shown_origin, state->camera, state->pointer_last);
        double now = GetTime();
        bool double_click = now - state->last_click_time < 0.35
            && hypotf(state->pointer_last.x - state->last_click_at.x, state->pointer_last.y - state->last_click_at.y)
                < 8.0f * state->pixel_scale;
        state->last_click_time = double_click ? -1.0 : now;
        state->last_click_at = state->pointer_last;
        if (double_click) {
            /* Double-click (A120): on a body, show its whole family (leaving
             * sky mode cleanly via SOLAR_COMMAND_FRAME); on empty space, step out. */
            if (picked >= 0) solar_app_command(state, SOLAR_COMMAND_FRAME, 0);
            else step_out(state);
        } else if (picked >= 0 && (size_t)picked == state->session.selected_body_index && !state->view.body_framed
            && state->session.system.bodies[picked].radius_quality != PHYSICAL_UNKNOWN) {
            /* Clicking the selection again zooms in to it. */
            solar_app_command(state, SOLAR_COMMAND_FRAME_BODY, 0);
        } else if (picked >= 0 && (size_t)picked != state->session.selected_body_index) {
            solar_app_command(state, SOLAR_COMMAND_SELECT, picked);
            /* Clicking a body means "take me there": fly in to frame it.
             * Unknown-radius markers are only selected; a close-up of a
             * nonphysical marker shows nothing. */
            if (state->session.system.bodies[picked].radius_quality != PHYSICAL_UNKNOWN)
                solar_app_command(state, SOLAR_COMMAND_FRAME_BODY, 0);
        }
    }
    state->pointer_down = false;
}

/* Framing turns the camera to the framed body's sunlit side (about 40 degrees
 * off the Sun line) so a newly selected planet is seen by day, not as a dark
 * night-side disc. Auto-rotation continues from there; physics is untouched. */
static void face_sunlit_side(SolarApp *state, size_t body_index)
{
    const SolarSystem *system = &state->session.system;
    RenderScaleMode mode = current_render_mode(state);
    for (size_t i = 0; i < system->body_count; ++i) {
        if (system->bodies[i].kind != BODY_KIND_STAR || i == body_index) continue;
        Vec3d to_sun = vec3d_sub(renderer_body_position(system, i, mode),
            renderer_body_position(system, body_index, mode));
        state->view.orbit_camera.yaw_radians = orbit_camera_sunlit_yaw(to_sun.x, to_sun.z, 40.0f * (float)(acos(-1.0) / 180.0));
        return;
    }
}

/* `face_sun` turns the camera to the sunlit side: true for deliberate framing
 * (F/B, lessons, experiments), false when an existing framing is only re-fitted
 * after a reset, a scale change or a canvas resize, so the user's chosen
 * viewing angle is kept. Measures unmorphed destination geometry even mid-morph. */
static void frame_selected_system(SolarApp *state, bool face_sun)
{
    if (face_sun) app_view_begin_flight(&state->view);
    RenderScaleMode mode = current_render_mode(state);
    renderer_set_scale_morph(mode, 1.0f);
    RenderSystemFrame frame = renderer_system_frame(&state->session.system, state->session.selected_body_index, mode);
    if (face_sun) {
        face_sunlit_side(state, frame.root_index);
        state->view.steered = true;
    }
    sync_renderer_morph(state);
    orbit_camera_frame_sphere(&state->view.orbit_camera, (float)frame.radius, state->camera.fovy, viewport_aspect());
    state->view.system_framed = true;
    state->view.body_framed = false;
}

static void frame_selected_body(SolarApp *state, bool face_sun)
{
    if (face_sun) app_view_begin_flight(&state->view);
    RenderScaleMode mode = current_render_mode(state);
    renderer_set_scale_morph(mode, 1.0f);
    RenderSystemFrame frame = renderer_body_frame(&state->session.system, state->session.selected_body_index, mode);
    if (face_sun) {
        face_sunlit_side(state, frame.root_index);
        state->view.steered = true;
    }
    sync_renderer_morph(state);
    orbit_camera_frame_sphere(&state->view.orbit_camera, (float)frame.radius, state->camera.fovy, viewport_aspect());
    state->view.system_framed = false;
    state->view.body_framed = true;
}

/* Hover tooltip (A120): the pointed-at (or long-pressed) body's distance
 * from its parent and orbital period, beside the pointer, without changing
 * the selection. Numbers are C's own inspection of SI state. */
static void format_reading(char *out, size_t size, const BodyInspection *body)
{
    if (!body->has_parent) { snprintf(out, size, "no parent"); return; }
    double km = body->distance_m / 1000.0;
    char distance[48], period[32] = "";
    if (km >= 1e6) snprintf(distance, sizeof(distance), "%.3f AU", body->distance_m / SOLAR_AU_METERS);
    else snprintf(distance, sizeof(distance), "%.0f km", km);
    double days = body->orbital_period_s / SOLAR_DAY_SECONDS;
    if (isfinite(days)) {
        if (days >= 730.5) snprintf(period, sizeof(period), ", %.1f yr", days / 365.25);
        else if (days >= 1) snprintf(period, sizeof(period), ", %.1f d", days);
        else snprintf(period, sizeof(period), ", %.1f h", days * 24);
    }
    snprintf(out, size, "%s from %s%s", distance, body->parent_name, period);
}

static void draw_hover_tooltip(const SolarApp *state)
{
    if (state->view.hovered < 0 || (size_t)state->view.hovered >= state->session.system.body_count) return;
    if ((size_t)state->view.hovered == state->session.selected_body_index) return; /* the inspector shows it */
    BodyInspection body = simulation_session_inspect_body(&state->session, (size_t)state->view.hovered);
    char line[160];
    format_reading(line, sizeof(line), &body);
    const float s = state->pixel_scale, size = 13.0f * s, spacing = 0.4f * s;
    Font font = state->render.label_font_ready ? state->render.label_font : GetFontDefault();
    Vector2 text = MeasureTextEx(font, line, size, spacing);
    Vector2 at = state->touch_seen ? state->pointer_last : GetMousePosition();
    float x = at.x + 16 * s, y = at.y + 18 * s;
    if (x + text.x + 12 * s > (float)GetScreenWidth()) x = at.x - text.x - 20 * s;
    if (y + text.y + 8 * s > (float)GetScreenHeight()) y = at.y - text.y - 22 * s;
    DrawRectangleRec((Rectangle){x, y, text.x + 12 * s, text.y + 8 * s}, (Color){14, 17, 24, 225});
    DrawRectangleLinesEx((Rectangle){x, y, text.x + 12 * s, text.y + 8 * s}, s, (Color){60, 66, 80, 255});
    DrawTextEx(font, line, (Vector2){x + 6 * s, y + 4 * s}, size, spacing, (Color){228, 222, 206, 255});
}

/* Follow camera and tour (A120), once per frame before the view is built.
 * Follow keeps the camera's yaw at a fixed offset from the selection's
 * direction around its parent; steering resets the offset. The tour flies
 * through the Sun, the planets and the dwarf planets, 7 s each, until any
 * press or key ends it. Presentation only. */
static void update_follow_and_tour(SolarApp *state, float dt)
{
    const SolarSystem *system = &state->session.system;
    size_t selected = state->session.selected_body_index;
    int parent = solar_system_parent_index(system, selected);
    if (state->view.follow && !state->view.sky && parent >= 0) {
        Vec3d rel = vec3d_sub(system->bodies[selected].position_m, system->bodies[parent].position_m);
        float angle = (float)atan2(rel.x, rel.z);
        if (state->view.steered) state->view.follow_offset = state->view.orbit_camera.yaw_radians - angle;
        else state->view.orbit_camera.yaw_radians = fmodf(state->view.follow_offset + angle + 4.0f * PI, 2.0f * PI);
    }
    state->view.steered = false;
    int next = app_view_next_tour_stop(&state->view, system, dt);
    if (next >= 0) {
        bool touring = state->view.touring;
        solar_app_command(state, SOLAR_COMMAND_SELECT, next);
        solar_app_command(state, SOLAR_COMMAND_FRAME_BODY, 0);
        state->view.touring = touring;
    }
}

/* Escape steps back out (A119): a framed body widens to its family (a moon
 * to its planet's system, a planet to its moons), and from a family view to
 * the whole scene. */
static void step_out(SolarApp *state)
{
    if (state->view.sky) { sky_leave(state); return; }
    const SolarSystem *system = &state->session.system;
    size_t selected = state->session.selected_body_index;
    int parent = solar_system_parent_index(system, selected);
    bool has_family = parent >= 0 && system->bodies[parent].kind != BODY_KIND_STAR;
    for (size_t i = 0; i < system->body_count && !has_family; ++i)
        has_family = solar_system_parent_index(system, i) == (int)selected;
    if (state->view.body_framed && has_family) {
        frame_selected_system(state, true);
        return;
    }
    if (selected != 0) solar_app_command(state, SOLAR_COMMAND_SELECT, 0);
    frame_selected_system(state, true);
}

static void reset_view_after_scene_switch(SolarApp *state, LessonPreset lesson)
{
    app_view_reset_after_scene_switch(&state->view, lesson);
    renderer_set_observer(-1);
    state->camera.fovy = state->view.camera_fovy;
    ++state->diag_generation;
#if defined(PLATFORM_WEB)
    solar_web_set_hover(0);
#endif
}

static bool start_app_lesson(SolarApp *state, LessonPreset lesson, double factor, PhysicsIntegrator method, double dt,
    CollisionMode collision)
{
    /* Validate and commit the new session first; a rejected request must not
     * disturb View from Earth or the current scene's camera state. */
    if (!simulation_session_start_configured_lesson(&state->session, lesson, factor, method, dt, collision))
        return false;
    reset_view_after_scene_switch(state, lesson);
    if (lesson == LESSON_COLLISION) frame_selected_system(state, true);
    /* Two-body lessons open on the whole pair: framing the small partner alone
     * hides the body it orbits, and the default camera, placed for AU-scale
     * scenes, left Earth-Moon and Mars-Phobos as specks 0.2 AU away (B60). */
    if (lesson == LESSON_ENCOUNTER || lesson == LESSON_PLUTO_CHARON || lesson == LESSON_DART
        || lesson == LESSON_EARTH_MOON || lesson == LESSON_PHOBOS || lesson == LESSON_J2_PRECESSION)
        frame_selected_system(state, true);
    if (lesson == LESSON_RESONANCE || lesson == LESSON_LAGRANGE || lesson == LESSON_TRANSFER
        || lesson == LESSON_GR_PRECESSION) {
        state->session.selected_body_index = 0;
        frame_selected_system(state, true);
    }
    /* A family scene opens framed on its primary and complete moon system. */
    if (lesson_family_planet(lesson) != BODY_ID_NONE) frame_selected_system(state, true);
    /* Switching scenes or lessons replaces the view's system, so snap straight
     * to the new framing instead of flying 1.6 s across empty space. */
    state->view.flight.active = false;
    if (lesson_is_scene(lesson))
        snprintf(state->feedback, sizeof(state->feedback), "Scene: %s | %zu bodies", lesson_name(lesson), state->session.system.body_count);
    else if (fabs(factor * 100.0 - round(factor * 100.0)) > 1e-6)
        snprintf(state->feedback, sizeof(state->feedback), "Lesson: %s | Initial speed factor %.3f", lesson_name(lesson), factor);
    else
        snprintf(state->feedback, sizeof(state->feedback), "Lesson: %s | Initial speed factor %.2f", lesson_name(lesson), factor);
    return true;
}

#if !defined(PLATFORM_WEB)
/* Snapshots never overwrite earlier ones: E claims the next free
 * solar-snapshot-001.csv ... -999.csv in the working directory. */
#define SOLAR_SNAPSHOT_MAX_FILES 999
#endif

/* Returns 0 on success, otherwise an errno value explaining the failure, so
 * the HUD can say why (permissions, full disk, every numbered name taken). */
static int export_snapshot(const SolarApp *state, char *name, size_t size)
{
#if defined(PLATFORM_WEB)
    /* The browser names the download; MEMFS only stages the bytes. */
    snprintf(name, size, "solar-snapshot.csv");
    FILE *stream = tmpfile();
#else
    FILE *stream = simulation_csv_create_numbered("solar-snapshot", SOLAR_SNAPSHOT_MAX_FILES, name, size);
#endif
    if (!stream) return errno ? errno : EIO;
    errno = 0;
    bool ok = simulation_csv_begin(stream, &state->session) && simulation_csv_sample(stream, &state->session);
#if defined(PLATFORM_WEB)
    if (ok && fflush(stream) == 0 && fseek(stream, 0, SEEK_END) == 0) {
        long length = ftell(stream);
        char *data = length > 0 ? malloc((size_t)length + 1) : NULL;
        ok = data && fseek(stream, 0, SEEK_SET) == 0 && fread(data, 1, (size_t)length, stream) == (size_t)length;
        if (ok) {
            data[length] = '\0';
            solar_web_download_csv(data, (int)length);
        }
        free(data);
    } else ok = false;
#endif
    if (fclose(stream) != 0) ok = false;
    int error = ok ? 0 : errno ? errno : EIO;
#if !defined(PLATFORM_WEB)
    /* This call created the file exclusively, so removing a failed export
     * cannot delete anything the user already had. */
    if (!ok) remove(name);
#endif
    return error;
}

static void sky_leave(SolarApp *state)
{
    if (!app_view_sky_leave(&state->view)) return;
    renderer_set_observer(-1);
    /* Framing reads camera.fovy: restore the orbit view's field first, or a
     * telescope field (down to 72 arcseconds) frames the body from far away. */
    state->camera.fovy = state->view.camera_fovy;
    if (state->view.system_framed) frame_selected_system(state, false);
    else if (state->view.body_framed) frame_selected_body(state, false);
}

static void sky_enter(SolarApp *state)
{
    app_view_sky_enter(&state->view, &state->session);
}

static void solar_app_command(SolarApp *state, SolarCommand command, int value)
{
    SimulationSession *session = &state->session;
    switch (command) {
        case SOLAR_COMMAND_PAUSE:
            if (session->paused && !simulation_session_state_is_finite(session)) {
                snprintf(state->feedback, sizeof(state->feedback),
                    "Paused: numerical state became non-finite; press R to reset or reduce dt.");
                break;
            }
            simulation_session_set_paused(session, !session->paused);
            break;
        case SOLAR_COMMAND_STEP:
            if (simulation_session_state_is_finite(session)) simulation_session_single_step(session);
            break;
        case SOLAR_COMMAND_RESET: {
            bool was_finite = simulation_session_state_is_finite(session);
            simulation_session_reset(session);
            ++state->diag_generation;
            if (!was_finite) state->feedback[0] = '\0';
            if (!state->view.sky) {
                if (state->view.system_framed) frame_selected_system(state, false);
                else if (state->view.body_framed) frame_selected_body(state, false);
            }
            break;
        }
        case SOLAR_COMMAND_SPEED: simulation_session_set_speed(session, value); break;
        case SOLAR_COMMAND_SELECT:
            app_view_select_body(&state->view, session, value);
            break;
        case SOLAR_COMMAND_SKY:
            /* 0 toggles; a positive value opens the view from Earth with
             * that field in arcseconds (a shared telescope link, A147). */
            if (value > 0) {
                sky_enter(state);
                if (state->view.sky) state->view.sky_fov = orbit_camera_sky_zoom((float)value / 3600.0f, 1.0f);
            } else if (state->view.sky) sky_leave(state);
            else sky_enter(state);
            break;
        case SOLAR_COMMAND_VIEW: {
            bool was_sky = state->view.sky;
            bool toggled = app_view_toggle_scale_mode(&state->view);
            if (was_sky) {
                renderer_set_observer(-1);
                state->camera.fovy = state->view.camera_fovy;
            }
            if (toggled || was_sky) {
                if (state->view.system_framed) frame_selected_system(state, false);
                else if (state->view.body_framed) frame_selected_body(state, false);
            }
            break;
        }
        case SOLAR_COMMAND_ZOOM:
            app_view_apply_zoom(&state->view, value);
            break;
        case SOLAR_COMMAND_ROTATE:
            app_view_toggle_rotate(&state->view);
            break;
        case SOLAR_COMMAND_FRAME: sky_leave(state); frame_selected_system(state, true); break;
        /* From Earth, Frame body re-centres a view looked away (A144). */
        case SOLAR_COMMAND_FRAME_BODY:
            if (state->view.sky) state->view.sky_yaw = state->view.sky_pitch = 0.0f;
            else frame_selected_body(state, true);
            break;
        case SOLAR_COMMAND_TRAILS:
            if (value < 0) {
                state->view.trail_frame = state->view.trail_frame == APP_TRAILS_PARENT ? APP_TRAILS_ABSOLUTE
                    : state->view.trail_frame == APP_TRAILS_ABSOLUTE ? APP_TRAILS_COROTATING
                    : APP_TRAILS_PARENT;
            } else if (value <= (int)APP_TRAILS_COROTATING) {
                state->view.trail_frame = (AppTrailFrame)value;
            }
            break;
        case SOLAR_COMMAND_VECTORS: state->vectors = !state->vectors; break;
        case SOLAR_COMMAND_GRID: state->grid = !state->grid; break;
        case SOLAR_COMMAND_LABELS: state->labels = !state->labels; break;
        case SOLAR_COMMAND_ORBITS: state->orbits = !state->orbits; break;
        case SOLAR_COMMAND_FOLLOW:
            /* Follow (A120): keep the camera's angle to the selection's orbit
             * fixed, so a moon holds its place beside its planet on screen. */
            app_view_toggle_follow(&state->view);
            break;
        case SOLAR_COMMAND_BELT: state->belt = !state->belt; break;
        case SOLAR_COMMAND_CONSTELLATIONS: state->constellations = !state->constellations; break;
        case SOLAR_COMMAND_TOUR:
            app_view_toggle_tour(&state->view, &session->system);
            break;
        case SOLAR_COMMAND_BACKGROUND: simulation_session_set_background(session, value != 0); break;
        case SOLAR_COMMAND_RUN_UNTIL:
            /* "Today" (A133): play forward to `value` seconds after the scene
             * epoch. Only dated scenes have a calendar to run to; clamp negative
             * inputs to 0 so t = 0 never triggers a needless reset. */
            if (!simulation_session_is_dated(session)) break;
            if (value < 0) value = 0;
            if ((double)value < session->system.elapsed_seconds) solar_app_command(state, SOLAR_COMMAND_RESET, 0);
            simulation_session_run_until(session, (double)value);
            break;
        case SOLAR_COMMAND_CONTACT:
            if (session->lesson == LESSON_COLLISION) {
                CollisionMode mode = session->clock.collision_mode == COLLISION_BOUNCE ? COLLISION_MERGE : COLLISION_BOUNCE;
                /* On rejection the session is unchanged, so keep the current framing. */
                if (simulation_session_start_configured_lesson(session, session->lesson, session->velocity_factor,
                    session->clock.integrator, simulation_clock_step_seconds(&session->clock), mode)) {
                    ++state->diag_generation;
                    frame_selected_system(state, true);
                }
            }
            break;
    }
}

#if defined(PLATFORM_WEB)
EMSCRIPTEN_KEEPALIVE int solar_web_lesson(int lesson, double factor, int method, double dt);
EMSCRIPTEN_KEEPALIVE double solar_web_minimum_factor(int lesson);
EMSCRIPTEN_KEEPALIVE int solar_web_export(void);
EMSCRIPTEN_KEEPALIVE void solar_web_command(int command, int value);
EMSCRIPTEN_KEEPALIVE int solar_web_experiment(const char *text);
EMSCRIPTEN_KEEPALIVE void solar_web_demo(void);
EMSCRIPTEN_KEEPALIVE void solar_web_stop(void);
EMSCRIPTEN_KEEPALIVE int solar_web_texture_count(void);
EMSCRIPTEN_KEEPALIVE const char *solar_web_texture_file(int slot);
EMSCRIPTEN_KEEPALIVE int solar_web_load_belt(const unsigned char *bytes, int length);
EMSCRIPTEN_KEEPALIVE int solar_web_load_faint_stars(const unsigned char *bytes, int length);
EMSCRIPTEN_KEEPALIVE int solar_web_load_texture(int slot, const unsigned char *bytes, int length);

static void populate_web_bodies(void)
{
    app.web_body_count = app.session.system.body_count;
    solar_web_clear_bodies(app.session.catalog_experiment, (int)app.session.system.body_count);
    for (size_t i = 0; i < app.session.system.body_count; ++i) {
        const Body *body = &app.session.system.bodies[i];
        const char *group = body->group ? body->group : body->kind == BODY_KIND_MOON ? "Earth and Mars moons"
            : body->kind == BODY_KIND_PLANET ? "Planets" : "Primary bodies";
        solar_web_add_body((int)i, body->name, group);
    }
}

/* The animation loop reports state to the page on every fourth frame. */
#define SOLAR_WEB_REPORT_FRAMES 4

static void report_web_state(SolarApp *state)
{
    const SimulationSession *session = &state->session;
    RenderScaleMode mode = current_render_mode(state);
    BodyInspection body = simulation_session_inspect(session);
    solar_web_report_state(body.name, body.parent_name, renderer_scale_mode_label(mode),
        session->system.bodies[camera_target_index(state)].name, (int)session->selected_body_index,
        session->paused, session->speed_preset, state->view.auto_rotate,
        session->system.elapsed_seconds, session->trails.sample_interval_seconds,
        body_trails_recording_failed(&session->trails), body.has_parent,
        body.distance_m, body.speed_mps, body.mass_kg, body.radius_m, state->view.orbit_camera.distance,
        (int)body.mass_quality, (int)body.radius_quality, session->achieved_time_scale, session->clock.pending_seconds,
        session->lesson == LESSON_COLLISION, body.orbital_period_s,
        simulation_session_is_dated(session), session->run_until_seconds, body.earth_distance_m);
    const SolarDiagCache *cached = cached_diag_forces(state);
    const PhysicsDiagnostics *diagnostics = &cached->diagnostics;
    const Body *selected = &session->system.bodies[session->selected_body_index];
    /* The view from Earth's caption facts for the page's screen-reader text
     * (A154); NaN and no name when the view is off. */
    BodyInspection sky_seen = {.name = NULL, .angular_diameter_arcsec = NAN, .elongation_deg = NAN,
        .illuminated_fraction = NAN};
    int observer = state->view.sky ? app_find_earth_index(&session->system) : -1;
    if (observer >= 0)
        sky_seen = simulation_session_inspect_body(session, app_sky_target_index(&session->system, observer, session->selected_body_index));
    solar_web_report_lab((int)session->lesson, (int)session->clock.integrator, simulation_clock_step_seconds(&session->clock),
        (double)session->clock.ticks, session->velocity_factor, body.acceleration_mps2, body.specific_energy_jpkg,
        diagnostics->total_energy_j, simulation_session_energy_change(session, diagnostics), diagnostics->isolated,
        vec3d_length(diagnostics->momentum_kg_mps), vec3d_length(diagnostics->angular_momentum_kg_m2ps),
        renderer_radius_magnification(selected, mode), (int)state->view.trail_frame, state->vectors,
        selected->position_m.x, selected->position_m.y, selected->position_m.z,
        selected->velocity_mps.x, selected->velocity_mps.y, selected->velocity_mps.z, (int)session->clock.collision_mode,
        lesson_minimum_velocity_factor(session->lesson),
        (double)session->clock.contact_tick * simulation_clock_step_seconds(&session->clock), state->grid, state->labels,
        state->orbits, state->view.follow, state->view.touring, state->belt, state->constellations, state->view.sky, state->view.sky_fov,
        sky_seen.name ? sky_seen.name : "", sky_seen.angular_diameter_arcsec, sky_seen.elongation_deg, sky_seen.illuminated_fraction);
    solar_web_begin_forces(session->system.elapsed_seconds);
    for (size_t i = 0; i < cached->force_count && i < 6; ++i) {
        ForceContribution f = cached->forces[i];
        solar_web_force_row(session->system.bodies[f.source_index].name, f.magnitude_mps2, f.magnitude_fraction,
            f.acceleration_mps2.x, f.acceleration_mps2.y, f.acceleration_mps2.z);
    }
    solar_web_finish_forces();
}

EMSCRIPTEN_KEEPALIVE int solar_web_lesson(int lesson, double factor, int method, double dt)
{
    LessonPreset preset = (LessonPreset)lesson;
    CollisionMode collision = preset == LESSON_COLLISION ? COLLISION_BOUNCE : COLLISION_NONE;
    if (!start_app_lesson(&app, preset, factor, (PhysicsIntegrator)method, dt, collision)) return 0;
    populate_web_bodies();
    report_web_state(&app);
    return 1;
}

/* Lets the lesson form use C's per-lesson lower speed bound as its minimum. */
EMSCRIPTEN_KEEPALIVE double solar_web_minimum_factor(int lesson)
{
    return lesson_minimum_velocity_factor((LessonPreset)lesson);
}

EMSCRIPTEN_KEEPALIVE int solar_web_export(void)
{
    char name[64];
    return export_snapshot(&app, name, sizeof(name)) == 0;
}

EMSCRIPTEN_KEEPALIVE void solar_web_command(int command, int value)
{
    solar_app_command(&app, (SolarCommand)command, value);
    if (app.web_body_count != app.session.system.body_count) populate_web_bodies();
    report_web_state(&app);
}

EMSCRIPTEN_KEEPALIVE int solar_web_experiment(const char *text)
{
    if (!text || !simulation_session_start_experiment(&app.session, text)) return 0;
    reset_view_after_scene_switch(&app, LESSON_CATALOG);
    populate_web_bodies();
    frame_selected_body(&app, true);
    app.view.flight.active = false;
    report_web_state(&app);
    return 1;
}

EMSCRIPTEN_KEEPALIVE void solar_web_demo(void)
{
    start_app_lesson(&app, LESSON_CORE, 1.0, PHYSICS_VERLET, SOLAR_APP_MAX_PHYSICS_STEP_SECONDS, COLLISION_NONE);
    populate_web_bodies();
    report_web_state(&app);
}

EMSCRIPTEN_KEEPALIVE void solar_web_stop(void)
{
    emscripten_cancel_main_loop();
}

/* The browser fetches the same texture files the native build reads from
 * assets/textures/, after the first frame (SPEC A65). JavaScript asks C for the
 * inventory so the two lists cannot drift, copies each file's bytes into WASM
 * memory, and hands them over here; C decodes and uploads them. */
EMSCRIPTEN_KEEPALIVE int solar_web_texture_count(void) { return RENDER_TEXTURE_COUNT; }
EMSCRIPTEN_KEEPALIVE const char *solar_web_texture_file(int slot)
{
    const char *file = render_texture_file((RenderTextureSlot)slot);
    return file ? file : "";
}
/* The small-body sample (A121), fetched by the page after the textures. */
EMSCRIPTEN_KEEPALIVE int solar_web_load_belt(const unsigned char *bytes, int length)
{
    if (!app.render.ready || !bytes || length <= 0) return 0;
    return renderer_load_belt_memory(&app.render, bytes, (size_t)length);
}
/* Telescopic faint stars (6.0 < V <= 8.0), fetched after Wave 2 textures. */
EMSCRIPTEN_KEEPALIVE int solar_web_load_faint_stars(const unsigned char *bytes, int length)
{
    if (!app.render.ready || !bytes || length <= 0) return 0;
    return renderer_load_faint_stars_memory(&app.render, bytes, (size_t)length);
}
EMSCRIPTEN_KEEPALIVE int solar_web_load_texture(int slot, const unsigned char *bytes, int length)
{
    if (!app.render.ready || !bytes || length <= 0) return 0;
    return renderer_load_texture_memory(&app.render, (RenderTextureSlot)slot, bytes, (size_t)length);
}
#endif

#if !defined(PLATFORM_WEB)
/* D walks a short ladder of lesson steps and wraps around. Contact lessons
 * stay within their 0.25 s limit; any other current step restarts the ladder. */
static double next_lesson_step(LessonPreset lesson, double dt)
{
    static const double orbit_steps[] = {15, 75, 150, 300};
    static const double contact_steps[] = {0.1, 0.2};
    bool contact = lesson == LESSON_COLLISION;
    const double *steps = contact ? contact_steps : orbit_steps;
    size_t count = contact ? sizeof(contact_steps) / sizeof(contact_steps[0]) : sizeof(orbit_steps) / sizeof(orbit_steps[0]);
    /* dt normally holds one of these exact literals, but compare with a
     * relative tolerance anyway: == on doubles breaks as soon as a value is
     * computed (e.g. 0.1 + 0.1) rather than copied from the table. */
    for (size_t i = 0; i < count; ++i)
        if (fabs(dt - steps[i]) <= 1e-9 * steps[i]) return steps[(i + 1) % count];
    return steps[0];
}

static double next_lesson_velocity_factor(LessonPreset lesson, double current, int direction)
{
    /* DART uses 0.005 steps so its ~2.6 mm/s slowdown (0.985) is reachable;
     * other lessons step in tenths and snap back onto tenths above their
     * per-lesson minimum (e.g. Phobos 0.73 -> 0.80 -> 0.90). */
    double grid = lesson == LESSON_DART ? 200.0 : 10.0;
    double minimum = lesson_minimum_velocity_factor(lesson);
    double next = direction > 0
        ? floor(current * grid + 1e-9 + 1.0) / grid
        : ceil(current * grid - 1e-9 - 1.0) / grid;
    if (next < minimum) next = minimum;
    if (next > 2.0) next = 2.0;
    return next;
}

static void format_from_earth(char *out, size_t size, double meters)
{
    if (!isfinite(meters) || meters < 0.0) { out[0] = '\0'; return; }
    char distance[48], light[48];
    if (meters >= 0.01 * SOLAR_AU_METERS)
        snprintf(distance, sizeof(distance), "%.4f AU", meters / SOLAR_AU_METERS);
    else
        snprintf(distance, sizeof(distance), "%.0f km", meters / 1000.0);
    double s = meters / 299792458.0;
    if (s < 59.995) {
        snprintf(light, sizeof(light), "%.2f s", s);
    } else if (s < 3599.5) {
        long long whole_s = llround(s);
        snprintf(light, sizeof(light), "%lld min %lld s", whole_s / 60, whole_s % 60);
    } else if (s / 3600.0 < 1e9) {
        long long whole_min = llround(s / 60.0);
        snprintf(light, sizeof(light), "%lld h %lld min", whole_min / 60, whole_min % 60);
    } else {
        snprintf(light, sizeof(light), "%.3g h", s / 3600.0);
    }
    snprintf(out, size, "From Earth: %s | light %s", distance, light);
}

static bool update_body_search(SolarApp *state)
{
    bool opened = !state->searching && IsKeyPressed(KEY_SLASH);
    if (opened) {
        state->searching = true;
        state->search[0] = '\0';
    }
    if (!state->searching) return false;
    bool changed = opened;
    int character;
    while ((character = GetCharPressed()) != 0) {
        size_t length = strlen(state->search);
        if (!opened && character >= 32 && character <= 126 && length + 1 < sizeof(state->search)) {
            state->search[length] = (char)character;
            state->search[length + 1] = '\0';
            changed = true;
        }
    }
    size_t length = strlen(state->search);
    if (IsKeyPressed(KEY_BACKSPACE) && length) {
        state->search[length - 1] = '\0';
        changed = true;
    }
    if (changed) state->search_match = simulation_session_find_body(&state->session, state->search, 0);
    if (IsKeyPressed(KEY_DOWN)) state->search_match = simulation_session_find_body(&state->session,
        state->search, (size_t)(state->search_match + 1));
    if (IsKeyPressed(KEY_ENTER) && state->search_match >= 0) {
        solar_app_command(state, SOLAR_COMMAND_SELECT, state->search_match);
        solar_app_command(state, SOLAR_COMMAND_FRAME_BODY, 0);
        state->searching = false;
    }
    if (IsKeyPressed(KEY_ESCAPE)) state->searching = false;
    return true;
}
#endif

static void solar_app_update_draw(void *user_data)
{
    SolarApp *state = user_data;

#if defined(PLATFORM_WEB)
    /* CSS owns the frame; keep raylib's projection/backing size in sync after
     * responsive layout changes instead of stretching the old framebuffer.
     * The backing store has pixel_scale pixels per CSS pixel; the canvas keeps
     * its CSS size (Emscripten clears any inline size when it resizes). */
    /* The governor lowers the scale if this device cannot keep up (A116). */
    float governed = render_resolution_governor_update(&state->governor, GetFrameTime());
    float ratio = fminf((float)solar_web_pixel_ratio(), governed);
    int width = (int)lroundf((float)solar_web_initial_canvas_width() * ratio);
    int height = (int)lroundf((float)solar_web_initial_canvas_height() * ratio);
    if (width < 1) width = 1;
    if (height < 1) height = 1;
    if (ratio != state->pixel_scale) {
        state->pixel_scale = ratio;
        renderer_set_pixel_scale(ratio);
    }
    if (width != GetScreenWidth() || height != GetScreenHeight()) {
        SetWindowSize(width, height);
        if (!state->view.sky) {
            if (state->view.system_framed) frame_selected_system(state, false);
            else if (state->view.body_framed) frame_selected_body(state, false);
        }
    }
#else
    if (IsWindowResized() && !state->view.sky) {
        if (state->view.system_framed) frame_selected_system(state, false);
        else if (state->view.body_framed) frame_selected_body(state, false);
    }
#endif

#if defined(PLATFORM_WEB)
    bool controls_active = solar_web_canvas_has_focus();
#else
    bool controls_active = !update_body_search(state);
#endif
    if (controls_active) {
        bool was_touring = state->view.touring;
        bool cycle_selection = IsKeyPressed(KEY_C);
#if !defined(PLATFORM_WEB)
        cycle_selection = cycle_selection || IsKeyPressed(KEY_TAB);
#endif
        if (cycle_selection) solar_app_command(state, SOLAR_COMMAND_SELECT,
            (int)((state->session.selected_body_index + 1) % state->session.system.body_count));
        for (int i = 0; i < 9; ++i) {
            if (IsKeyPressed(KEY_ONE + i)) solar_app_command(state, SOLAR_COMMAND_SELECT, i);
        }
        if (IsKeyPressed(KEY_ZERO)) solar_app_command(state, SOLAR_COMMAND_SELECT, 9);
        if (IsKeyPressed(KEY_SPACE)) solar_app_command(state, SOLAR_COMMAND_PAUSE, 0);
        if (IsKeyPressed(KEY_N)) solar_app_command(state, SOLAR_COMMAND_STEP, 0);
        if (IsKeyPressed(KEY_R)) solar_app_command(state, SOLAR_COMMAND_RESET, 0);
        if (IsKeyPressed(KEY_A)) solar_app_command(state, SOLAR_COMMAND_ROTATE, 0);
        if (IsKeyPressed(KEY_F)) solar_app_command(state, SOLAR_COMMAND_FRAME, 0);
        if (IsKeyPressed(KEY_B)) solar_app_command(state, SOLAR_COMMAND_FRAME_BODY, 0);
        if (IsKeyPressed(KEY_V)) solar_app_command(state, SOLAR_COMMAND_VIEW, 0);
        if (IsKeyPressed(KEY_LEFT_BRACKET)) solar_app_command(state, SOLAR_COMMAND_SPEED, state->session.speed_preset - 1);
        if (IsKeyPressed(KEY_RIGHT_BRACKET)) solar_app_command(state, SOLAR_COMMAND_SPEED, state->session.speed_preset + 1);
        if (IsKeyPressed(KEY_T)) solar_app_command(state, SOLAR_COMMAND_TRAILS, -1);
        if (IsKeyPressed(KEY_X)) solar_app_command(state, SOLAR_COMMAND_VECTORS, 0);
        if (IsKeyPressed(KEY_G)) solar_app_command(state, SOLAR_COMMAND_GRID, 0);
        if (IsKeyPressed(KEY_H)) solar_app_command(state, SOLAR_COMMAND_LABELS, 0);
        if (IsKeyPressed(KEY_O)) solar_app_command(state, SOLAR_COMMAND_ORBITS, 0);
        if (IsKeyPressed(KEY_W)) solar_app_command(state, SOLAR_COMMAND_SKY, 0);
        /* P runs the sky to the present (A133) or pauses a running Today target;
         * clamp within int range to prevent 32-bit signed overflow after 2094. */
        if (IsKeyPressed(KEY_P)) {
            if (state->session.run_until_seconds >= 0 && !state->session.paused) {
                solar_app_command(state, SOLAR_COMMAND_PAUSE, 0);
            } else {
                double target = floor(scene_epoch_seconds_at_unix_time((double)time(NULL)));
                if (!isfinite(target) || target < 0.0) target = 0.0;
                if (target > (double)INT_MAX) target = (double)INT_MAX;
                solar_app_command(state, SOLAR_COMMAND_RUN_UNTIL, (int)target);
            }
        }
        if (IsKeyPressed(KEY_ESCAPE)) step_out(state);
        if (IsKeyPressed(KEY_Y)) solar_app_command(state, SOLAR_COMMAND_FOLLOW, 0);
        if (IsKeyPressed(KEY_Q)) solar_app_command(state, SOLAR_COMMAND_BELT, 0);
        if (IsKeyPressed(KEY_S)) solar_app_command(state, SOLAR_COMMAND_CONSTELLATIONS, 0);
        if (IsKeyPressed(KEY_U)) solar_app_command(state, SOLAR_COMMAND_TOUR, 0);
        /* Arrow keys hop through the family tree (A120): siblings left and
         * right, parent up, first moon down; each hop flies to the body. */
        const int arrows[4] = {KEY_RIGHT, KEY_LEFT, KEY_UP, KEY_DOWN};
        const RenderNavigation hops[4] = {RENDER_NAV_NEXT, RENDER_NAV_PREVIOUS, RENDER_NAV_UP, RENDER_NAV_DOWN};
        for (int k = 0; k < 4; ++k) {
            if (!IsKeyPressed(arrows[k])) continue;
            int next = renderer_navigation_neighbor(&state->session.system, state->session.selected_body_index, hops[k]);
            if (next < 0) continue;
            solar_app_command(state, SOLAR_COMMAND_SELECT, next);
            if (hops[k] == RENDER_NAV_UP) solar_app_command(state, SOLAR_COMMAND_FRAME, 0);
            else solar_app_command(state, SOLAR_COMMAND_FRAME_BODY, 0);
        }
        if (IsKeyPressed(KEY_M)) solar_app_command(state, SOLAR_COMMAND_CONTACT, 0);
        if (IsKeyPressed(KEY_E)) {
            char name[64];
            int error = export_snapshot(state, name, sizeof(name));
            if (!error) snprintf(state->feedback, sizeof(state->feedback), "Snapshot saved: %s (SI units)", name);
#if !defined(PLATFORM_WEB)
            else if (error == EEXIST) snprintf(state->feedback, sizeof(state->feedback),
                "Snapshot not saved: solar-snapshot-001..%03d.csv all exist here; move some away.", SOLAR_SNAPSHOT_MAX_FILES);
#endif
            else snprintf(state->feedback, sizeof(state->feedback), "Snapshot not saved: %s", strerror(error));
        }
#if !defined(PLATFORM_WEB)
        if (IsKeyPressed(KEY_L)) {
            /* L walks the guided lessons; K walks the astronomy scenes. */
            LessonPreset next = state->session.lesson;
            do next = (LessonPreset)((next + 1) % LESSON_COUNT); while (lesson_family_planet(next) != BODY_ID_NONE);
            start_app_lesson(state, next, 1, PHYSICS_VERLET, lesson_default_step(next),
                next == LESSON_COLLISION ? COLLISION_BOUNCE : COLLISION_NONE);
        }
        if (IsKeyPressed(KEY_K)) {
            LessonPreset next = state->session.lesson;
            do next = (LessonPreset)((next + 1) % LESSON_COUNT); while (!lesson_is_scene(next));
            start_app_lesson(state, next, 1, PHYSICS_VERLET, lesson_default_step(next), COLLISION_NONE);
        }
        if (!state->session.catalog_experiment && !lesson_is_scene(state->session.lesson)) {
            double dt = simulation_clock_step_seconds(&state->session.clock);
            CollisionMode collision = state->session.clock.collision_mode;
            if (IsKeyPressed(KEY_I)) {
                PhysicsIntegrator next_method = state->session.clock.integrator == PHYSICS_VERLET ? PHYSICS_EULER
                    : state->session.clock.integrator == PHYSICS_EULER ? PHYSICS_YOSHIDA4 : PHYSICS_VERLET;
                start_app_lesson(state, state->session.lesson, state->session.velocity_factor, next_method, dt, collision);
            }
            if (IsKeyPressed(KEY_D)) start_app_lesson(state, state->session.lesson, state->session.velocity_factor,
                state->session.clock.integrator, next_lesson_step(state->session.lesson, dt), collision);
            int dir = (IsKeyPressed(KEY_EQUAL) ? 1 : 0) - (IsKeyPressed(KEY_MINUS) ? 1 : 0);
            if (dir != 0) {
                if (state->session.lesson == LESSON_BARYCENTRIC_CORE) {
                    snprintf(state->feedback, sizeof(state->feedback),
                        "Initial speed factor is fixed at 1.00 for %s.", lesson_name(state->session.lesson));
                } else {
                    double next = next_lesson_velocity_factor(state->session.lesson, state->session.velocity_factor, dir);
                    if (fabs(next - state->session.velocity_factor) < 1e-12) {
                        snprintf(state->feedback, sizeof(state->feedback),
                            "Initial speed factor is already at %.2f (%s).", state->session.velocity_factor,
                            lesson_name(state->session.lesson));
                    } else {
                        start_app_lesson(state, state->session.lesson, next, state->session.clock.integrator, dt, collision);
                    }
                }
            }
        }
#endif
        /* Any key other than U (or another shortcut that ends it itself)
         * cancels an active tour; checked last so U neither cancels a newly
         * started tour nor restarts one just stopped. */
        if (was_touring && state->view.touring && GetKeyPressed() != 0) state->view.touring = false;
    }

    float frame_time = GetFrameTime();
#if !defined(PLATFORM_WEB)
    simulation_session_set_background(&state->session, IsWindowMinimized());
#endif
    bool stalled = simulation_frame_is_stall(frame_time);
    float safe_dt = stalled ? 0.0f : frame_time;
    float wheel = GetMouseWheelMove();
    if (wheel != 0.0f) state->interaction_hold_seconds = SOLAR_INTERACTION_HOLD_SECONDS;
    if (state->view.sky) state->view.sky_fov = orbit_camera_sky_zoom(state->view.sky_fov, expf(-0.15f * wheel));
    else orbit_camera_apply_zoom(&state->view.orbit_camera, wheel);
    handle_pointer(state, safe_dt);
    if (state->interaction_hold_seconds > 0.0f && !stalled) state->interaction_hold_seconds -= frame_time;
    /* A stalled frame (sleep, debugger) is discarded by the simulation clock;
     * the camera skips it too instead of jumping to an arbitrary angle. Auto-
     * rotation also waits while someone is steering the view. */
    if (state->view.auto_rotate && !state->view.sky && !stalled && state->interaction_hold_seconds <= 0.0f && !state->view.follow)
        orbit_camera_advance(&state->view.orbit_camera, frame_time);
    update_follow_and_tour(state, safe_dt);
    simulation_session_update(&state->session, frame_time);
    if (!simulation_session_state_is_finite(&state->session)) {
        simulation_session_set_paused(&state->session, true);
        snprintf(state->feedback, sizeof(state->feedback),
            "Paused: numerical state became non-finite; press R to reset or reduce dt.");
    }
#if !defined(PLATFORM_WEB)
    if (state->search_match >= (int)state->session.system.body_count) state->search_match = -1;
#endif
#if defined(PLATFORM_WEB)
    if (state->web_body_count != state->session.system.body_count) populate_web_bodies();
#endif
    /* Scale morph (A125) updates strictly before reading origin so the camera
     * target and drawn scene always use the same morph progress on every frame. */
    AppScaleMode morph_from;
    float morph_progress;
    app_view_advance_morph(&state->view, safe_dt, &morph_from, &morph_progress);
    renderer_set_scale_morph((RenderScaleMode)morph_from, morph_progress);
    RenderScaleMode render_mode = current_render_mode(state);
    /* The framing lives in orbit_camera and the target body; a fly-to eases
     * the shown view toward it (A112). The target keeps moving during the
     * flight, so the blend reads its current position every frame. */
    size_t target_index = camera_target_index(state);
    Vec3d origin = renderer_body_position(&state->session.system, target_index, render_mode);
    OrbitCameraState shown = state->view.orbit_camera;
    if (state->view.flight.active) {
        float progress = orbit_camera_flight_advance(&state->view.flight, safe_dt);
        double to[3] = {origin.x, origin.y, origin.z}, at[3];
        orbit_camera_flight_blend(&state->view.flight, progress, to, &state->view.orbit_camera, at, &shown);
        origin = (Vec3d){at[0], at[1], at[2]};
    }
    int earth = state->view.sky ? app_find_earth_index(&state->session.system) : -1;
    if (state->view.sky && earth < 0) sky_leave(state); /* a scene without Earth */
    render_mode = current_render_mode(state);
    if (state->view.sky) {
        /* View from Earth (A143): the origin is Earth's centre, so the camera
         * sits at (0,0,0) and looks along the true direction to the target;
         * ecliptic north (+y) is up. Real scale, so every direction is the
         * SI geometry. */
        size_t target = app_sky_target_index(&state->session.system, earth, state->session.selected_body_index);
        /* A new selection re-centres, even when it aims at the same body
         * (Earth and the Sun both aim at the Sun; Bugbot). */
        if (state->session.selected_body_index != state->view.sky_selected) {
            state->view.sky_selected = state->session.selected_body_index;
            state->view.sky_yaw = state->view.sky_pitch = 0.0f;
        }
        origin = renderer_body_position(&state->session.system, (size_t)earth, render_mode);
        Vec3d toward = vec3d_sub(renderer_body_position(&state->session.system, target, render_mode), origin);
        double raw[3] = {toward.x, toward.y, toward.z}, turned[3];
        state->view.sky_pitch = orbit_camera_sky_clamp_pitch(raw, state->view.sky_pitch);
        orbit_camera_sky_aim(raw, state->view.sky_yaw, state->view.sky_pitch, turned);
        Vec3d aim = {turned[0], turned[1], turned[2]};
        renderer_set_observer(earth);
        state->camera.position = (Vector3){0, 0, 0};
        state->camera.target = (Vector3){(float)aim.x, (float)aim.y, (float)aim.z};
        state->camera.up = (Vector3){0, 1, 0};
        state->camera.fovy = orbit_camera_sky_vertical_fov(state->view.sky_fov, viewport_aspect());
        state->view.camera_fovy = state->camera.fovy;
        state->view.shown_origin = origin;
        state->view.shown_camera = shown;
    } else {
        state->camera.fovy = SOLAR_APP_DEFAULT_FOVY;
        state->view.camera_fovy = SOLAR_APP_DEFAULT_FOVY;
        state->view.shown_origin = origin;
        state->view.shown_camera = shown;
        apply_orbit_camera(&state->camera, &shown, (Vector3){0,0,0});
    }
    if (!stalled && state->view.shown_seconds < SOLAR_APP_FLIGHT_STARTUP_SECONDS) state->view.shown_seconds += frame_time;

#if defined(PLATFORM_WEB)
    /* Readouts for people: 15 updates a second read as live, and each report
     * crosses into JavaScript with strings and objects (garbage every frame).
     * Web commands still report at once, so controls answer immediately. */
    if (state->web_report_frame++ % SOLAR_WEB_REPORT_FRAMES == 0) report_web_state(state);
    if (state->web_report_frame % 15 == 1) {
        float rects[RENDER_MAX_BLOCKERS * 4];
        renderer_set_blockers(rects, solar_web_overlay_rects(rects, RENDER_MAX_BLOCKERS));
    }
#endif

    BeginDrawing();
    /* Deep blue-black rather than pure black reads as space behind the backdrop. */
    ClearBackground((Color){3, 5, 10, 255});

    /* Real-scale moon systems need a near plane smaller than raylib's default.
     * Tighten near_plane 10x when framing a body well outside its visual radius
     * so 16-bit mobile WebGL depth buffers keep sharp planet/ring separation. */
    double far_plane = fmax(1000.0, state->view.shown_camera.distance * 4.0);
    double target_visual_radius = renderer_body_visual_radius(
        &state->session.system.bodies[state->session.selected_body_index], render_mode);
    double near_plane = app_orbit_near_plane(state->view.shown_camera.distance, target_visual_radius,
        state->view.body_framed);
    if (state->view.sky) {
        /* From Earth's centre: the near plane sits at half the nearest body
         * surface inside the rectangular viewport (A148), never inside Earth;
         * off-screen foreground bodies (e.g. Moon above/below a wide screen)
         * are excluded so distant outer planets keep depth precision. */
        static double offsets[SOLAR_SYSTEM_BODY_CAPACITY][3], radii[SOLAR_SYSTEM_BODY_CAPACITY];
        size_t n = 0;
        int observer = app_find_earth_index(&state->session.system);
        const double forward[3] = {state->camera.target.x, state->camera.target.y, state->camera.target.z};
        float aspect = viewport_aspect();
        for (size_t i = 0; i < state->session.system.body_count && i < SOLAR_SYSTEM_BODY_CAPACITY; ++i) {
            if ((int)i == observer) continue;
            Vec3d p = vec3d_sub(renderer_body_position(&state->session.system, i, render_mode), origin);
            double offset[3] = {p.x, p.y, p.z};
            double radius = renderer_body_visual_radius(&state->session.system.bodies[i], render_mode);
            if (!app_sky_body_in_frustum(offset, radius, forward, state->camera.fovy, aspect)) continue;
            offsets[n][0] = offset[0]; offsets[n][1] = offset[1]; offsets[n][2] = offset[2];
            radii[n++] = radius;
        }
        near_plane = orbit_camera_sky_near((const double (*)[3])offsets, radii, n, forward, state->camera.fovy, aspect,
            meters_to_render_units(2.0 * SOLAR_EARTH_RADIUS_M));
        far_plane = meters_to_render_units(200.0 * SOLAR_AU_METERS);
    }
    rlSetClipPlanes(near_plane, far_plane);
    /* Spin models count TDB days from J2000. Scenes and catalog experiments
     * start at the scene epoch (2026-06-09); synthetic lessons at J2000. */
    bool dated = simulation_session_is_dated(&state->session);
    double epoch_days = dated ? SOLAR_SCENE_EPOCH_JD - RENDER_J2000_JD : 0.0;
    RenderView view = {.camera = state->camera,
        .orientation_days = epoch_days + state->session.system.elapsed_seconds / SOLAR_DAY_SECONDS,
        .far_plane = (float)far_plane, .show_grid = state->grid && !state->view.sky, .show_orbits = state->orbits,
        .selected = state->session.selected_body_index,
        /* The cloud is the real sky's small bodies: dated scenes outside From Earth. */
        .show_belt = state->belt && dated && !state->view.sky,
        .days_since_epoch = state->session.system.elapsed_seconds / SOLAR_DAY_SECONDS,
        .show_constellations = state->constellations, .hide_trails = state->view.sky};
    BeginMode3D(state->camera);
    renderer_draw_solar_system(&state->session.system, &state->session.trails, render_mode,
        (RenderTrailFrame)state->view.trail_frame, origin, &state->render, &view);
    if (state->vectors) renderer_draw_vectors(&state->session.system, state->session.selected_body_index, render_mode, origin);
    EndMode3D();
    renderer_draw_markers(&state->session.system, render_mode, origin, &state->render, state->camera,
        state->session.selected_body_index, state->view.hovered);
    draw_hover_tooltip(state);
    if (state->view.sky) {
        /* Captions above the scale bar (A143, A145): the field of view, and
         * what an observer asks about the target, how big its disc looks and
         * how far it stands from the Sun (near the Sun it is lost in daylight
         * or twilight). They rise above any page panel they would cross. */
        char field[32], lines[3][96] = {{0}};
        orbit_camera_sky_fov_label(state->view.sky_fov, field, sizeof(field));
        int count = 0, observer = app_find_earth_index(&state->session.system);
        if (observer >= 0) {
            size_t target = app_sky_target_index(&state->session.system, observer, state->session.selected_body_index);
            BodyInspection seen = simulation_session_inspect_body(&state->session, target);
            if (isfinite(seen.angular_diameter_arcsec)) {
                if (seen.angular_diameter_arcsec >= 120.0)
                    snprintf(lines[count++], sizeof(lines[0]), "%s | disc %.1f arcmin", seen.name, seen.angular_diameter_arcsec / 60.0);
                else snprintf(lines[count++], sizeof(lines[0]), "%s | disc %.1f arcsec", seen.name, seen.angular_diameter_arcsec);
            } else snprintf(lines[count++], sizeof(lines[0]), "%s", seen.name);
            if (isfinite(seen.elongation_deg))
                snprintf(lines[count++], sizeof(lines[0]), "%.1f deg from the Sun | %.0f%% lit", seen.elongation_deg,
                    100.0 * seen.illuminated_fraction);
        }
        snprintf(lines[count++], sizeof(lines[0]), "From Earth | field %s", field);
        const float s = state->pixel_scale, size = 13 * s, spacing = 0.4f * s, step = 18 * s;
        Font font = state->render.label_font_ready ? state->render.label_font : GetFontDefault();
        float widest = 0;
        for (int k = 0; k < count; ++k) widest = fmaxf(widest, MeasureTextEx(font, lines[k], size, spacing).x);
        float x = 16 * s, bottom = renderer_caption_bottom(x, x + widest, (float)GetScreenHeight() - 44 * s) - 4 * s;
        for (int k = 0; k < count; ++k) {
            Color tint = k == count - 1 ? (Color){240, 190, 90, 255} : (Color){228, 222, 206, 255};
            DrawTextEx(font, lines[k], (Vector2){x, bottom - (float)(count - k) * step}, size, spacing, tint);
        }
        renderer_set_caption_box(x - 4 * s, bottom - (float)count * step - 4 * s, widest + 8 * s, (float)count * step + 4 * s);
    } else {
        renderer_set_caption_box(0, 0, 0, 0);
    }

    if (state->labels || state->view.hovered >= 0) renderer_draw_labels(&state->session.system, render_mode, origin,
        &state->render, state->camera, state->session.selected_body_index, state->view.hovered, state->labels);

#if !defined(PLATFORM_WEB)
    /* Astro presents these readouts outside the web canvas for accessibility
     * and mobile layout. Native builds retain their in-window HUD. */
    BodyInspection body = simulation_session_inspect(&state->session);
    char date[32] = "";
    if (simulation_session_is_dated(&state->session))
        scene_epoch_format_date(state->session.system.elapsed_seconds, date, sizeof(date));
    char earth_line[128] = "";
    if (isfinite(body.earth_distance_m))
        format_from_earth(earth_line, sizeof(earth_line), body.earth_distance_m);
    const char *today_label = state->session.run_until_seconds >= 0 && !state->session.paused ? "stop today" : "today";
    const char *match_name = (state->search_match >= 0 && (size_t)state->search_match < state->session.system.body_count)
        ? state->session.system.bodies[state->search_match].name : "No match";
    int y = 20;
    if (state->view.sky) {
        /* Keep the From Earth HUD concise so the night sky stays legible. */
        DrawText("Solar System Simulator | From Earth", 20, y, 20, RAYWHITE);
        y += 28;
        DrawText(TextFormat("%s | %s%s%.0f simulated seconds | %.0f sim s/real s",
            state->session.paused ? "Paused" : "Running", date, date[0] ? " | " : "",
            state->session.system.elapsed_seconds, simulation_session_time_scale(&state->session)),
            20, y, 18, RAYWHITE);
        y += 24;
        if (earth_line[0])
            DrawText(TextFormat("Selected: %s | %s", body.name, earth_line), 20, y, 18, RAYWHITE);
        else
            DrawText(TextFormat("Selected: %s", body.name), 20, y, 18, RAYWHITE);
        y += 24;
        DrawText(TextFormat("W / Esc: leave | B: re-center | S: constellations (%s) | Drag: look | Wheel: zoom",
            state->constellations ? "on" : "off"), 20, y, 16, RAYWHITE);
        y += 22;
        DrawText(TextFormat("Space: pause | [ / ]: speed | P: %s | /: find | E: export SI", today_label), 20, y, 16, RAYWHITE);
        y += 22;
        if (state->searching) {
            DrawText(TextFormat("Find: %s | %s | Down: next | Enter: frame | Esc: close", state->search, match_name),
                20, y, 18, RAYWHITE);
            y += 24;
        }
        if (body_trails_recording_failed(&state->session.trails)) {
            DrawText("Trail recording paused: memory unavailable.", 20, y, 18, RED);
            y += 22;
        }
        if (state->feedback[0]) DrawText(state->feedback, 20, y, 16, RAYWHITE);
    } else {
        DrawText("Solar System Simulator", 20, y, 20, RAYWHITE);
        y += 28;
        DrawText(TextFormat("%s | %s%s%.0f simulated seconds | %.0f sim s/real s", state->session.paused ? "Paused" : "Running",
            date, date[0] ? " | " : "", state->session.system.elapsed_seconds, simulation_session_time_scale(&state->session)),
            20, y, 18, RAYWHITE);
        y += 24;
        DrawText(TextFormat("Selected: %s | Parent: %s | View: %s", body.name, body.parent_name,
            renderer_scale_mode_label(render_mode)), 20, y, 18, RAYWHITE);
        y += 24;
        char mass[64], radius[64];
        if (body.mass_quality == PHYSICAL_UNKNOWN) snprintf(mass, sizeof(mass), "Unknown (test particle)");
        else snprintf(mass, sizeof(mass), "%.6g kg%s", body.mass_kg,
            body.mass_quality == PHYSICAL_ESTIMATED ? " (estimated)" : body.mass_quality == PHYSICAL_PUBLISHED ? " (published)" : "");
        if (body.radius_quality == PHYSICAL_UNKNOWN) snprintf(radius, sizeof(radius), "Unknown (marker only)");
        else snprintf(radius, sizeof(radius), "%.3f km%s", body.radius_m / 1000.0,
            body.radius_quality == PHYSICAL_ESTIMATED ? " (estimated)" : body.radius_quality == PHYSICAL_PUBLISHED ? " (published)" : "");
        DrawText(TextFormat("Mass: %s | Physical radius: %s", mass, radius), 20, y, 18, RAYWHITE);
        y += 24;
        DrawText(body.has_parent ? (isfinite(body.orbital_period_s)
                ? TextFormat("Parent-relative: %.3f km | %.6f km/s | period %.4f days (two-body)", body.distance_m / 1000.0,
                    body.speed_mps / 1000.0, body.orbital_period_s / SOLAR_DAY_SECONDS)
                : TextFormat("Parent-relative: %.3f km | %.6f km/s | unbound", body.distance_m / 1000.0, body.speed_mps / 1000.0))
            : "Parent-relative distance/speed: N/A (no parent)", 20, y, 18, RAYWHITE);
        y += 24;
        if (earth_line[0]) {
            DrawText(earth_line, 20, y, 18, RAYWHITE);
            y += 24;
        }
        y += 4;
        DrawText(TextFormat("Space: pause | N: +%.3g s (paused) | R: reset | [ / ]: speed | P: %s",
            simulation_clock_step_seconds(&state->session.clock), today_label), 20, y, 18, RAYWHITE);
        y += 24;
        DrawText("1-9/0/Tab/C/Arrows: select | F: family | B: body | Esc: step out | Wheel: zoom", 20, y, 18, RAYWHITE);
        y += 24;
        DrawText(TextFormat("A: rotate (%s) | Y: follow (%s) | U: tour (%s) | V: scale | Target: %s",
            state->view.auto_rotate ? "on" : "off", state->view.follow ? "on" : "off", state->view.touring ? "on" : "off",
            state->session.system.bodies[camera_target_index(state)].name), 20, y, 18, RAYWHITE);
        y += 24;
        if (state->session.lesson == LESSON_COLLISION) {
            DrawText(TextFormat("Achieved: %.2f seconds/second | Pending: %.3f s",
                state->session.paused ? 0.0 : state->session.achieved_time_scale,
                state->session.clock.pending_seconds), 20, y, 18, RAYWHITE);
        } else {
            DrawText(TextFormat("Achieved: %.2f days/second | Pending: %.3f days",
                state->session.paused ? 0.0 : state->session.achieved_time_scale / SOLAR_DAY_SECONDS,
                state->session.clock.pending_seconds / SOLAR_DAY_SECONDS), 20, y, 18, RAYWHITE);
        }
        y += 24;
        if (body_trails_recording_failed(&state->session.trails)) {
            DrawText("Trail recording paused: memory unavailable.", 20, y, 18, RED);
            y += 24;
        }
        DrawText(state->searching ? TextFormat("Find: %s | %s | Down: next | Enter: frame | Esc: close", state->search, match_name)
            : "/: find body by name, designation, or moon group", 20, y, 18, RAYWHITE);
        y += 26;
        const SolarDiagCache *cached = cached_diag_forces(state);
        const PhysicsDiagnostics *diagnostics = &cached->diagnostics;
        DrawText(TextFormat("%s | %s | dt %.3g s | tick %llu | Accel %.5g m/s^2", lesson_name(state->session.lesson),
            state->session.clock.integrator == PHYSICS_YOSHIDA4 ? "Yoshida-4"
                : state->session.clock.integrator == PHYSICS_EULER ? "Euler (teaching)" : "Verlet",
            simulation_clock_step_seconds(&state->session.clock), (unsigned long long)state->session.clock.ticks, body.acceleration_mps2),
            20, y, 16, RAYWHITE);
        y += 22;
        char magnification[64];
        if (body.radius_quality == PHYSICAL_UNKNOWN) snprintf(magnification, sizeof(magnification), "Unknown radius (marker only)");
        else snprintf(magnification, sizeof(magnification), "%.3gx",
            renderer_radius_magnification(&state->session.system.bodies[state->session.selected_body_index], render_mode));
        DrawText(TextFormat("Energy %.6g J | dE/(K0+|U0|) %.3g | Radius magnification %s", diagnostics->total_energy_j,
            simulation_session_energy_change(&state->session, diagnostics), magnification), 20, y, 16, RAYWHITE);
        y += 22;
        DrawText("K: scene | L: lesson | I: integrator | D: dt | - / =: initial speed | M: contact model (changes reset)", 20, y, 16, RAYWHITE);
        y += 22;
        DrawText(TextFormat("T: trails (%s) | O: orbits | X: vectors | G: grid | H: labels | Q: belt | S: constellations",
            state->view.trail_frame == APP_TRAILS_COROTATING ? "co-rotating"
                : state->view.trail_frame == APP_TRAILS_PARENT ? "parent-relative" : "absolute"), 20, y, 16, RAYWHITE);
        y += 22;
        DrawText("W: from Earth | E: export SI | Vectors: green velocity / orange acceleration (illustrative)", 20, y, 16, RAYWHITE);
        y += 22;
        if (state->feedback[0]) {
            DrawText(state->feedback, 20, y, 16, RAYWHITE);
            y += 22;
        }
        for (size_t i = 0; i < cached->force_count && i < 3; ++i) {
            ForceContribution f = cached->forces[i];
            DrawText(TextFormat("Gravity from %s: %.4g m/s^2 (%.2f%% of source magnitudes), [%.3g, %.3g, %.3g]",
                state->session.system.bodies[f.source_index].name, f.magnitude_mps2, f.magnitude_fraction * 100,
                f.acceleration_mps2.x, f.acceleration_mps2.y, f.acceleration_mps2.z), 20, y, 15, RAYWHITE);
            y += 20;
        }
        if (state->session.clock.contact_tick) {
            y += 4;
            DrawText(TextFormat("Contact sphere crossed at %.0f s (a step's straight-line drift; may be a coarse-step artifact): lesson errors withheld",
                (double)state->session.clock.contact_tick * simulation_clock_step_seconds(&state->session.clock)), 20, y, 16, RED);
        }
    }
#endif

    EndDrawing();
}

#if !defined(PLATFORM_WEB)
static bool format_sibling_asset(char *out, size_t size, const char *texture_dir, const char *relative_path)
{
    if (!texture_dir || !texture_dir[0]) return false;
    size_t len = strlen(texture_dir);
    while (len > 1 && texture_dir[len - 1] == '/') --len;
    int written = snprintf(out, size, "%.*s/../%s", (int)len, texture_dir, relative_path);
    if (written < 0 || (size_t)written >= size) {
        out[0] = '\0';
        return false;
    }
    return true;
}

static bool format_app_asset(char *out, size_t size, const char *relative_path)
{
    int written = snprintf(out, size, "%s../assets/%s", GetApplicationDirectory(), relative_path);
    if (written < 0 || (size_t)written >= size) {
        out[0] = '\0';
        return false;
    }
    return true;
}

static void load_native_sky_assets(RenderResources *render)
{
    char sibling[1024] = "";
    format_sibling_asset(sibling, sizeof(sibling), getenv("SOLAR_TEXTURE_DIR"), "sky/stars_faint.bin");
    char app_path[1024] = "";
    format_app_asset(app_path, sizeof(app_path), "sky/stars_faint.bin");
    const char *candidates[3] = {sibling[0] ? sibling : NULL, "assets/sky/stars_faint.bin", app_path[0] ? app_path : NULL};
    for (int i = 0; i < 3; ++i) {
        if (!candidates[i] || !render->ready || !FileExists(candidates[i])) continue;
        int size = 0;
        unsigned char *bytes = LoadFileData(candidates[i], &size);
        bool loaded = bytes && size > 0 && renderer_load_faint_stars_memory(render, bytes, (size_t)size);
        UnloadFileData(bytes);
        TraceLog(LOG_INFO, "Faint stars %s from %s", loaded ? "loaded" : "unavailable", candidates[i]);
        if (loaded) break;
    }
}

/* Native builds read assets/textures/ from SOLAR_TEXTURE_DIR, the working
 * directory (make run) or next to build/ (a launched binary). A missing folder
 * only means flat-colour fallbacks, never a failed start. */
static void load_native_textures(RenderResources *render)
{
    const char *override = getenv("SOLAR_TEXTURE_DIR");
    char app_textures[1024] = "";
    format_app_asset(app_textures, sizeof(app_textures), "textures");
    const char *candidates[3] = {override, "assets/textures", app_textures[0] ? app_textures : NULL};
    for (int i = 0; i < 3; ++i) {
        if (!candidates[i] || !render->ready || !DirectoryExists(candidates[i])) continue;
        int loaded = renderer_load_textures_from_directory(render, candidates[i]);
        TraceLog(LOG_INFO, "Loaded %d of %d textures from %s", loaded, RENDER_TEXTURE_COUNT, candidates[i]);
        if (loaded > 0) break;
    }
    /* The small-body sample (A121) sits beside the textures. */
    char belt_sibling[1024] = "";
    format_sibling_asset(belt_sibling, sizeof(belt_sibling), override, "belt/small_bodies.bin");
    char app_belt[1024] = "";
    format_app_asset(app_belt, sizeof(app_belt), "belt/small_bodies.bin");
    const char *belts[3] = {belt_sibling[0] ? belt_sibling : NULL, "assets/belt/small_bodies.bin",
        app_belt[0] ? app_belt : NULL};
    for (int i = 0; i < 3; ++i) {
        if (!belts[i] || !render->ready || !FileExists(belts[i])) continue;
        int size = 0;
        unsigned char *bytes = LoadFileData(belts[i], &size);
        bool loaded = bytes && size > 0 && renderer_load_belt_memory(render, bytes, (size_t)size);
        UnloadFileData(bytes);
        TraceLog(LOG_INFO, "Small-body cloud %s from %s", loaded ? "loaded" : "unavailable", belts[i]);
        if (loaded) break;
    }
    load_native_sky_assets(render);
}
#endif

int main(int argc, char **argv)
{
    int screen_width = 1280;
    int screen_height = 720;

#if !defined(PLATFORM_WEB)
    /* Validate native CLI arguments and experiment inputs before opening a
     * window or allocating GPU resources so bad flags exit cleanly. */
    LessonPreset cli_lesson = LESSON_COUNT;
    bool cli_has_lesson = false;
    bool cli_has_experiment = false;
    char cli_experiment_text[SOLAR_EXPERIMENT_TEXT_BYTES];
    if (argc == 2 && (!strcmp(argv[1], "--help") || !strcmp(argv[1], "-h"))) {
        puts("solar-system-simulator [--lesson NAME | --experiment FILE | --help]");
        return 0;
    } else if (argc == 3 && strcmp(argv[1], "--lesson") == 0) {
        for (int i = 0; i < LESSON_COUNT; ++i) {
            if (!strcmp(argv[2], lesson_name((LessonPreset)i))) cli_lesson = (LessonPreset)i;
        }
        if (cli_lesson == LESSON_COUNT || !lesson_configuration_valid(cli_lesson, 1.0, PHYSICS_VERLET,
                lesson_default_step(cli_lesson), cli_lesson == LESSON_COLLISION ? COLLISION_BOUNCE : COLLISION_NONE)) {
            fprintf(stderr, "Unknown lesson: %s\n", argv[2]);
            return 1;
        }
        cli_has_lesson = true;
    } else if (argc == 3 && strcmp(argv[1], "--experiment") == 0) {
        SimulationSession check = simulation_session_create();
        bool valid = solar_read_text_file(argv[2], cli_experiment_text, sizeof(cli_experiment_text))
            && simulation_session_start_experiment(&check, cli_experiment_text);
        simulation_session_destroy(&check);
        if (!valid) {
            fprintf(stderr, "Invalid or unreadable catalog experiment: %s\n", argv[2]);
            return 1;
        }
        cli_has_experiment = true;
    } else if (argc > 1) {
        fputs("Usage: solar-system-simulator [--lesson NAME | --experiment FILE | --help]\n", stderr);
        return 2;
    }
#else
    (void)argc; (void)argv;
    screen_width = solar_web_initial_canvas_width();
    screen_height = solar_web_initial_canvas_height();
#endif

    /* 4x multisampling smooths sphere edges, trails and grid lines; browsers
     * receive it as the WebGL context's antialias attribute. */
    unsigned int config_flags = FLAG_MSAA_4X_HINT;
#if !defined(PLATFORM_WEB)
    config_flags |= FLAG_WINDOW_RESIZABLE;
#endif
    SetConfigFlags(config_flags);
#if defined(PLATFORM_WEB)
    InitWindow(screen_width, screen_height, "Live simulator · Solar System Simulator");
    if (!IsWindowReady()) {
        solar_web_initialization_failed();
        return 1;
    }
#else
    InitWindow(screen_width, screen_height, "Solar System Simulator");
    SetExitKey(KEY_NULL); /* Escape closes native search rather than the window. */
#endif
#if !defined(PLATFORM_WEB)
    SetTargetFPS(60);
#endif
    /* The browser paces frames with requestAnimationFrame (the main loop
     * below passes fps 0). A raylib target there would make EndDrawing wait
     * out its own 1/60 s clock, and Emscripten's nanosleep spins on the main
     * thread: every frame burned CPU until that clock expired, and the two
     * clocks' drift made frames that fit the budget miss vsync. */
    /* Without the shader the renderer still draws flat coloured spheres. */
    if (!renderer_resources_init(&app.render)) TraceLog(LOG_WARNING, "Cinematic renderer unavailable; using flat colours");
#if !defined(PLATFORM_WEB)
    load_native_textures(&app.render);
#endif

    app.view = app_view_state_create();
    app.camera.position = (Vector3){0.0f, 8.0f, 18.0f};
    app.camera.target = (Vector3){0.0f, 0.0f, 0.0f};
    app.camera.up = (Vector3){0.0f, 1.0f, 0.0f};
    app.camera.fovy = SOLAR_APP_DEFAULT_FOVY;
    app.camera.projection = CAMERA_PERSPECTIVE;
    /* Open on the inner planets out to Mars, with room around them (A120). */
    orbit_camera_frame_sphere(&app.view.orbit_camera, meters_to_render_units(1.9 * SOLAR_AU_METERS), app.camera.fovy,
        viewport_aspect());
    app.view.shown_camera = app.view.orbit_camera;
    app.session = simulation_session_create();
    app.pixel_scale = 1.0f;
#if defined(PLATFORM_WEB)
    render_resolution_governor_init(&app.governor, 2.0f);
    /* prefers-reduced-motion (DESIGN.md): no auto-rotation, and framing cuts
     * instead of flying. The page unticks its Rotate box to match. */
    app.view.reduced_motion = solar_web_prefers_reduced_motion() != 0;
    if (app.view.reduced_motion) app.view.auto_rotate = false;
#endif
    app.grid = true;
    app.labels = true;
    app.orbits = true;
    app.belt = true;
    app.constellations = false; /* off by default: the sky stays quiet until asked */

#if !defined(PLATFORM_WEB)
    if (cli_has_lesson) {
        if (!start_app_lesson(&app, cli_lesson, 1.0, PHYSICS_VERLET, lesson_default_step(cli_lesson),
                cli_lesson == LESSON_COLLISION ? COLLISION_BOUNCE : COLLISION_NONE)) {
            fprintf(stderr, "Unknown lesson: %s\n", argv[2]);
            simulation_session_destroy(&app.session);
            renderer_resources_unload(&app.render);
            CloseWindow();
            return 1;
        }
    } else if (cli_has_experiment) {
        if (!simulation_session_start_experiment(&app.session, cli_experiment_text)) {
            fprintf(stderr, "Invalid or unreadable catalog experiment: %s\n", argv[2]);
            simulation_session_destroy(&app.session);
            renderer_resources_unload(&app.render);
            CloseWindow();
            return 1;
        }
        reset_view_after_scene_switch(&app, LESSON_CATALOG);
        frame_selected_body(&app, true);
        app.view.flight.active = false;
    }
#endif

#if defined(PLATFORM_WEB)
    /* Static app storage is shared by the browser loop and exported commands. */
    populate_web_bodies();
    report_web_state(&app);
    emscripten_set_main_loop_arg(solar_app_update_draw, &app, 0, 1);
#else
    while (!WindowShouldClose()) {
        solar_app_update_draw(&app);
    }

    simulation_session_destroy(&app.session);
    renderer_resources_unload(&app.render);
    CloseWindow();
#endif
    return 0;
}
