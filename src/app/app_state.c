#include "app_state.h"

#include <math.h>

static bool is_tour_stop(BodyKind kind)
{
    return kind == BODY_KIND_STAR || kind == BODY_KIND_PLANET || kind == BODY_KIND_DWARF_PLANET;
}

static bool has_any_tour_stop(const SolarSystem *system)
{
    for (size_t i = 0; i < system->body_count; ++i) {
        if (is_tour_stop(system->bodies[i].kind)) return true;
    }
    return false;
}

AppViewState app_view_state_create(void)
{
    OrbitCameraState orbit = orbit_camera_default_state();
    return (AppViewState){
        .orbit_camera = orbit,
        .shown_camera = orbit,
        .camera_fovy = SOLAR_APP_DEFAULT_FOVY,
        .render_mode = APP_SCALE_ILLUSTRATIVE,
        .morph_from = APP_SCALE_ILLUSTRATIVE,
        .morph_seconds = SOLAR_APP_FLIGHT_SECONDS,
        .auto_rotate = true,
        .trail_frame = APP_TRAILS_PARENT,
        .hovered = -1,
        .sky_fov = ORBIT_CAMERA_SKY_FOV_DEFAULT,
    };
}

float app_viewport_aspect(int width, int height)
{
    return width > 0 && height > 0 ? (float)width / (float)height : 1.0f;
}

int app_find_earth_index(const SolarSystem *system)
{
    for (size_t i = 0; i < system->body_count; ++i) {
        if (system->bodies[i].id == BODY_ID_EARTH) return (int)i;
    }
    return -1;
}

size_t app_sky_target_index(const SolarSystem *system, int earth, size_t selected)
{
    if (selected != (size_t)earth) return selected;
    for (size_t i = 0; i < system->body_count; ++i) {
        if (system->bodies[i].kind == BODY_KIND_STAR) return i;
    }
    for (size_t i = 0; i < system->body_count; ++i) {
        if (i != (size_t)earth) return i;
    }
    return selected;
}

size_t app_camera_target_index(const SolarSystem *system, size_t selected, bool system_framed)
{
    if (system->body_count == 0) return 0;
    if (selected >= system->body_count) selected = 0;
    if (!system_framed) return selected;
    int parent = solar_system_parent_index(system, selected);
    if (parent >= 0 && system->bodies[parent].kind != BODY_KIND_STAR) return (size_t)parent;
    return selected;
}

bool app_view_sky_enter(AppViewState *view, const SimulationSession *session)
{
    if (view->sky || app_find_earth_index(&session->system) < 0) return false;
    view->sky = true;
    view->sky_fov = ORBIT_CAMERA_SKY_FOV_DEFAULT;
    view->sky_yaw = 0.0f;
    view->sky_pitch = 0.0f;
    view->sky_selected = session->selected_body_index;
    view->sky_return_mode = view->render_mode;
    view->sky_return_rotate = view->auto_rotate;
    view->sky_return_follow = view->follow;
    view->sky_return_system_framed = view->system_framed;
    view->sky_return_body_framed = view->body_framed;
    /* Clear orbit framing flags while in sky mode so reset, resize, or stray
     * commands never frame the orbit camera against a narrow telescope FOV. */
    view->system_framed = false;
    view->body_framed = false;
    /* Directions from Earth are only true in real scale. */
    view->render_mode = APP_SCALE_REAL;
    view->morph_seconds = SOLAR_APP_FLIGHT_SECONDS;
    view->auto_rotate = false;
    view->follow = false;
    view->touring = false;
    view->flight.active = false;
    return true;
}

bool app_view_sky_leave(AppViewState *view)
{
    if (!view->sky) return false;
    view->sky = false;
    view->render_mode = view->sky_return_mode;
    view->auto_rotate = view->sky_return_rotate;
    view->follow = view->sky_return_follow;
    view->system_framed = view->sky_return_system_framed;
    view->body_framed = view->sky_return_body_framed;
    view->camera_fovy = SOLAR_APP_DEFAULT_FOVY;
    return true;
}

void app_view_begin_flight(AppViewState *view)
{
    double from[3] = {view->shown_origin.x, view->shown_origin.y, view->shown_origin.z};
    bool starting = view->shown_seconds < SOLAR_APP_FLIGHT_STARTUP_SECONDS;
    orbit_camera_flight_begin(&view->flight, from, &view->shown_camera,
        view->reduced_motion || starting ? 0.0f : SOLAR_APP_FLIGHT_SECONDS);
}

void app_view_reset_after_scene_switch(AppViewState *view, LessonPreset lesson)
{
    if (view->sky) {
        view->sky = false;
        view->render_mode = view->sky_return_mode;
        view->auto_rotate = view->sky_return_rotate;
    }
    view->camera_fovy = SOLAR_APP_DEFAULT_FOVY;
    view->orbit_camera = orbit_camera_default_state();
    view->system_framed = false;
    view->body_framed = false;
    view->follow = false;
    view->touring = false;
    view->hovered = -1;
    view->flight.active = false;
    view->morph_seconds = SOLAR_APP_FLIGHT_SECONDS;
    view->trail_frame = lesson == LESSON_LAGRANGE ? APP_TRAILS_COROTATING : APP_TRAILS_PARENT;
    if (lesson == LESSON_COLLISION) view->render_mode = APP_SCALE_REAL;
}

void app_view_select_body(AppViewState *view, SimulationSession *session, int index)
{
    if (index < 0 || (size_t)index >= session->system.body_count) return;
    if (view->sky) {
        /* In View from Earth, selecting a body aims the telescope at it; do not
         * start an orbit flight or reset the saved orbit camera state. */
        simulation_session_select_body(session, index);
        view->sky_selected = session->selected_body_index;
        view->sky_yaw = 0.0f;
        view->sky_pitch = 0.0f;
        return;
    }
    app_view_begin_flight(view);
    simulation_session_select_body(session, index);
    view->system_framed = false;
    view->body_framed = false;
    view->orbit_camera = orbit_camera_default_state();
    view->steered = true;
    view->touring = false;
}

bool app_view_toggle_scale_mode(AppViewState *view)
{
    if (view->sky) {
        app_view_sky_leave(view);
        if (view->render_mode != APP_SCALE_REAL) return false;
    }
    app_view_begin_flight(view);
    view->flight.track_origin = true;
    if (view->morph_seconds < SOLAR_APP_FLIGHT_SECONDS && !view->reduced_motion) {
        view->morph_from = view->render_mode;
        view->morph_seconds = SOLAR_APP_FLIGHT_SECONDS - view->morph_seconds;
    } else {
        view->morph_from = view->render_mode;
        view->morph_seconds = view->reduced_motion ? SOLAR_APP_FLIGHT_SECONDS : 0.0f;
    }
    view->render_mode = view->render_mode == APP_SCALE_ILLUSTRATIVE ? APP_SCALE_REAL : APP_SCALE_ILLUSTRATIVE;
    return true;
}

bool app_view_advance_morph(AppViewState *view, float dt, AppScaleMode *out_from, float *out_progress)
{
    if (view->morph_seconds < SOLAR_APP_FLIGHT_SECONDS) {
        if (isfinite(dt) && dt > 0.0f) view->morph_seconds += dt;
        float t = fminf(view->morph_seconds / SOLAR_APP_FLIGHT_SECONDS, 1.0f);
        *out_from = view->morph_from;
        *out_progress = t * t * t * (t * (t * 6.0f - 15.0f) + 10.0f);
        return true;
    }
    *out_from = view->render_mode;
    *out_progress = 1.0f;
    return false;
}

bool app_view_toggle_rotate(AppViewState *view)
{
    if (view->sky) return false;
    view->auto_rotate = !view->auto_rotate;
    return true;
}

bool app_view_toggle_follow(AppViewState *view)
{
    if (view->sky) return false;
    view->follow = !view->follow;
    view->steered = true;
    return true;
}

bool app_view_toggle_tour(AppViewState *view, const SolarSystem *system)
{
    if (view->sky) return false;
    if (view->touring) {
        view->touring = false;
        return true;
    }
    if (!has_any_tour_stop(system)) {
        view->touring = false;
        return false;
    }
    view->touring = true;
    view->tour_step = -1;
    view->tour_seconds = 1e9f;
    return true;
}

int app_view_next_tour_stop(AppViewState *view, const SolarSystem *system, float dt)
{
    if (!view->touring || view->sky) return -1;
    if (isfinite(dt) && dt > 0.0f) view->tour_seconds += dt;
    if (view->tour_seconds < SOLAR_APP_TOUR_SECONDS) return -1;
    view->tour_seconds = 0.0f;
    for (size_t k = 1; k <= system->body_count; ++k) {
        size_t i = (size_t)(view->tour_step + (int)k) % system->body_count;
        if (!is_tour_stop(system->bodies[i].kind)) continue;
        view->tour_step = (int)i;
        return (int)i;
    }
    view->touring = false;
    return -1;
}

void app_view_apply_zoom(AppViewState *view, int value)
{
    if (value == 0) return;
    if (view->sky) view->sky_fov = orbit_camera_sky_zoom(view->sky_fov, value > 0 ? 0.7f : 1.0f / 0.7f);
    else orbit_camera_apply_zoom(&view->orbit_camera, (float)value);
}

double app_orbit_near_plane(double camera_distance, double target_visual_radius, bool body_framed)
{
    double factor = (body_framed && isfinite(target_visual_radius) && target_visual_radius > 0.0
        && camera_distance > 2.0 * target_visual_radius) ? 0.01 : 0.001;
    return fmax(1e-9, camera_distance * factor);
}

bool app_sky_body_in_frustum(const double offset[3], double radius, const double forward[3],
    float fovy_degrees, float aspect)
{
    if (!isfinite(radius) || radius < 0.0 || !isfinite(fovy_degrees)
        || !(fovy_degrees > 0.0f && fovy_degrees < 180.0f) || !isfinite(aspect) || !(aspect > 0.0f)) {
        return true;
    }
    double fl = sqrt(forward[0] * forward[0] + forward[1] * forward[1] + forward[2] * forward[2]);
    if (!isfinite(fl) || !(fl > 0.0)) return true;
    double fx = forward[0] / fl, fy = forward[1] / fl, fz = forward[2] / fl;
    /* Camera right = normalize(forward x (0, 1, 0)) = normalize((-fz, 0, fx)). */
    double rx = -fz, rz = fx;
    double rl = hypot(rx, rz);
    if (!(rl > 1e-12)) return true;
    rx /= rl; rz /= rl;
    /* Camera up = right x forward. */
    double ux = -rz * fy;
    double uy = rz * fx - rx * fz;
    double uz = rx * fy;

    double z = offset[0] * fx + offset[1] * fy + offset[2] * fz;
    if (z + radius <= 0.0) return false;
    double x = offset[0] * rx + offset[2] * rz;
    double y = offset[0] * ux + offset[1] * uy + offset[2] * uz;
    if (z <= 0.0) return hypot(x, y) <= radius;

    const double pi = 3.14159265358979323846;
    double tan_v = tan((double)fovy_degrees * pi / 360.0) * 1.05;
    double tan_h = tan_v * (double)aspect;
    double sec_v = sqrt(1.0 + tan_v * tan_v);
    double sec_h = sqrt(1.0 + tan_h * tan_h);
    return fabs(x) <= z * tan_h + radius * sec_h && fabs(y) <= z * tan_v + radius * sec_v;
}
