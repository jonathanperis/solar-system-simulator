#ifndef SOLAR_APP_STATE_H
#define SOLAR_APP_STATE_H

#include <stdbool.h>
#include <stddef.h>

#include "orbit_camera.h"
#include "simulation_session.h"

/* Raylib-free presentation/camera state machine shared by src/main.c and
 * unit-tested directly without opening a graphics window. Enum values match
 * RenderScaleMode and RenderTrailFrame in src/render/renderer.h (verified by
 * _Static_assert in src/main.c). */
#define SOLAR_APP_DEFAULT_FOVY 45.0f
#define SOLAR_APP_FLIGHT_SECONDS 1.6f
#define SOLAR_APP_FLIGHT_STARTUP_SECONDS 1.0f
#define SOLAR_APP_TOUR_SECONDS 7.0f

typedef enum AppScaleMode {
    APP_SCALE_ILLUSTRATIVE = 0,
    APP_SCALE_REAL = 1
} AppScaleMode;

typedef enum AppTrailFrame {
    APP_TRAILS_ABSOLUTE = 0,
    APP_TRAILS_PARENT = 1,
    APP_TRAILS_COROTATING = 2
} AppTrailFrame;

typedef struct AppViewState {
    OrbitCameraState orbit_camera;
    OrbitCameraFlight flight;
    OrbitCameraState shown_camera;
    Vec3d shown_origin;
    float camera_fovy;
    AppScaleMode render_mode;
    AppScaleMode morph_from;
    float morph_seconds;
    bool auto_rotate;
    bool system_framed;
    bool body_framed;
    AppTrailFrame trail_frame;
    bool follow;
    float follow_offset;
    bool steered;
    bool touring;
    int tour_step;
    float tour_seconds;
    int hovered;
    bool reduced_motion;
    float shown_seconds;
    /* View from Earth (A143): camera at Earth's centre in real scale. */
    bool sky;
    float sky_fov;
    float sky_yaw;
    float sky_pitch;
    size_t sky_selected;
    AppScaleMode sky_return_mode;
    bool sky_return_rotate;
    bool sky_return_follow;
    bool sky_return_system_framed;
    bool sky_return_body_framed;
} AppViewState;

AppViewState app_view_state_create(void);
/* Safe viewport aspect ratio: falls back to 1.0f when either dimension <= 0. */
float app_viewport_aspect(int width, int height);
int app_find_earth_index(const SolarSystem *system);
size_t app_sky_target_index(const SolarSystem *system, int earth, size_t selected);
/* Direct parent-root lookup matching renderer_system_frame().root_index in
 * O(depth) without scanning or projecting all bodies every frame. */
size_t app_camera_target_index(const SolarSystem *system, size_t selected, bool system_framed);

bool app_view_sky_enter(AppViewState *view, const SimulationSession *session);
bool app_view_sky_leave(AppViewState *view);
void app_view_begin_flight(AppViewState *view);
/* Consolidated post-switch view reset invoked only after a new scene, lesson,
 * or catalog experiment has been validated and started. */
void app_view_reset_after_scene_switch(AppViewState *view, LessonPreset lesson);
/* Select a body: in sky mode, updates selection and re-centres sky aim without
 * launching an orbit flight or resetting the saved orbit camera. */
void app_view_select_body(AppViewState *view, SimulationSession *session, int index);
/* Toggle Illustrative/Real scale; returns true when the scale actually toggled
 * (leaving sky mode into Illustrative returns false because leaving sky already
 * restored Illustrative mode). */
bool app_view_toggle_scale_mode(AppViewState *view);
/* Advance the scale morph by dt (0 when stalled) and return the active morph
 * parameters for renderer_set_scale_morph(). Returns true while morphing. */
bool app_view_advance_morph(AppViewState *view, float dt, AppScaleMode *out_from, float *out_progress);

bool app_view_toggle_rotate(AppViewState *view);
bool app_view_toggle_follow(AppViewState *view);
bool app_view_toggle_tour(AppViewState *view, const SolarSystem *system);
/* Advance the tour timer and return the next stop index, or -1 if no change.
 * Cancels touring automatically when the current scene has no valid stops. */
int app_view_next_tour_stop(AppViewState *view, const SolarSystem *system, float dt);
void app_view_apply_zoom(AppViewState *view, int value);

/* Near clip plane for orbit view: tightens 10x when framing a body far enough
 * outside its visual radius (including rings) to preserve 16-bit depth accuracy. */
double app_orbit_near_plane(double camera_distance, double target_visual_radius, bool body_framed);
/* Exact rectangular frustum check (with 5% safety margin) for View from Earth
 * so off-screen foreground bodies (e.g. Moon above/below a widescreen view) do
 * not pull the sky near plane in unnecessarily. */
bool app_sky_body_in_frustum(const double offset[3], double radius, const double forward[3],
    float fovy_degrees, float aspect);

#endif
