#include "require_assert.h"

#include <assert.h>
#include <math.h>
#include <stdio.h>
#include <string.h>

#include "app/app_state.h"

static void test_viewport_aspect_and_direct_camera_target_resolution(void)
{
    assert(fabsf(app_viewport_aspect(1600, 900) - 16.0f / 9.0f) < 1e-6f);
    assert(app_viewport_aspect(0, 0) == 1.0f);
    assert(app_viewport_aspect(1280, 0) == 1.0f);
    assert(app_viewport_aspect(0, 720) == 1.0f);
    assert(app_viewport_aspect(-100, 720) == 1.0f);

    SimulationSession session = simulation_session_create();
    int jupiter = simulation_session_find_body(&session, "Jupiter", 0);
    int io = simulation_session_find_body(&session, "Io", 0);
    assert(jupiter >= 0 && io >= 0);
    /* Moon framed as system targets its planet root; unframed targets itself. */
    assert(app_camera_target_index(&session.system, (size_t)io, true) == (size_t)jupiter);
    assert(app_camera_target_index(&session.system, (size_t)io, false) == (size_t)io);
    /* Planet framed as system keeps itself (parent is the Sun). */
    assert(app_camera_target_index(&session.system, (size_t)jupiter, true) == (size_t)jupiter);
    /* Out-of-range selection clamps safely to 0. */
    assert(app_camera_target_index(&session.system, 9999, true) == 0);
    simulation_session_destroy(&session);
}

static void test_sky_mode_clears_orbit_framing_guards_commands_and_restores_cleanly(void)
{
    SimulationSession session = simulation_session_create();
    AppViewState view = app_view_state_create();
    view.shown_seconds = 10.0f; /* past startup cut window */
    view.system_framed = true;
    view.body_framed = false;
    view.auto_rotate = true;
    view.follow = true;
    view.orbit_camera.distance = 42.0f;
    view.shown_camera = view.orbit_camera;

    /* Entering View from Earth saves and clears orbit framing, switches to real
     * scale, and clears auto_rotate/follow/touring/flight. */
    assert(app_view_sky_enter(&view, &session));
    assert(view.sky && view.render_mode == APP_SCALE_REAL);
    assert(!view.system_framed && !view.body_framed);
    assert(view.sky_return_system_framed && !view.sky_return_body_framed);
    assert(!view.auto_rotate && !view.follow && !view.touring && !view.flight.active);

    /* Narrow telescope FOV + guarded commands must not corrupt orbit camera or
     * start flights/tours while in sky mode. */
    view.sky_fov = ORBIT_CAMERA_SKY_FOV_MIN;
    view.camera_fovy = ORBIT_CAMERA_SKY_FOV_MIN;
    view.sky_yaw = 0.5f;
    view.sky_pitch = 0.25f;
    assert(!app_view_toggle_rotate(&view) && !view.auto_rotate);
    assert(!app_view_toggle_follow(&view) && !view.follow);
    assert(!app_view_toggle_tour(&view, &session.system) && !view.touring);

    /* Selecting another body in sky mode updates selection and re-centres sky
     * aim without launching an orbit flight or resetting orbit_camera.distance. */
    int mars = simulation_session_find_body(&session, "Mars", 0);
    assert(mars >= 0);
    app_view_select_body(&view, &session, mars);
    assert(session.selected_body_index == (size_t)mars);
    assert(!view.flight.active);
    assert(view.orbit_camera.distance == 42.0f);
    assert(view.sky_yaw == 0.0f && view.sky_pitch == 0.0f);

    /* Zoom value 0 is a no-op in sky mode; positive narrows, negative widens. */
    float fov_before = view.sky_fov;
    app_view_apply_zoom(&view, 0);
    assert(view.sky_fov == fov_before);
    app_view_apply_zoom(&view, -1);
    assert(view.sky_fov > fov_before);

    /* Leaving sky restores scale, rotate, follow, framing flags, and 45 deg orbit FOV. */
    assert(app_view_sky_leave(&view));
    assert(!view.sky && view.render_mode == APP_SCALE_ILLUSTRATIVE);
    assert(view.auto_rotate && view.follow && view.system_framed && !view.body_framed);
    assert(view.camera_fovy == SOLAR_APP_DEFAULT_FOVY);
    assert(view.orbit_camera.distance == 42.0f);

    /* An Earthless scene cannot enter View from Earth. */
    assert(simulation_session_start_lesson(&session, LESSON_PHOBOS, 1.0, PHYSICS_VERLET, 15.0));
    assert(!app_view_sky_enter(&view, &session));
    assert(!view.sky);
    simulation_session_destroy(&session);
}

static void test_scale_morph_scene_switch_reset_tour_and_pause_cancel(void)
{
    SimulationSession session = simulation_session_create();
    AppViewState view = app_view_state_create();
    view.shown_seconds = 10.0f;

    /* Toggling scale from sky mode returns to Illustrative without starting a
     * double toggle into Real scale. */
    assert(app_view_sky_enter(&view, &session));
    assert(!app_view_toggle_scale_mode(&view));
    assert(!view.sky && view.render_mode == APP_SCALE_ILLUSTRATIVE);

    /* Mid-morph reversal keeps progress continuous and finishes cleanly at 1. */
    assert(app_view_toggle_scale_mode(&view));
    assert(view.render_mode == APP_SCALE_REAL && view.morph_from == APP_SCALE_ILLUSTRATIVE);
    AppScaleMode from = APP_SCALE_ILLUSTRATIVE;
    float progress = 0.0f;
    assert(app_view_advance_morph(&view, 0.4f, &from, &progress));
    assert(from == APP_SCALE_ILLUSTRATIVE && progress > 0.0f && progress < 0.5f);
    assert(app_view_toggle_scale_mode(&view));
    assert(view.render_mode == APP_SCALE_ILLUSTRATIVE && view.morph_from == APP_SCALE_REAL);
    assert(fabsf(view.morph_seconds - (SOLAR_APP_FLIGHT_SECONDS - 0.4f)) < 1e-5f);
    assert(app_view_advance_morph(&view, 1.0f, &from, &progress));
    assert(progress == 1.0f);
    assert(!app_view_advance_morph(&view, 0.016f, &from, &progress));
    assert(from == APP_SCALE_ILLUSTRATIVE && progress == 1.0f);

    /* Zoom value 0 is a no-op in orbit mode too. */
    float dist_before = view.orbit_camera.distance;
    app_view_apply_zoom(&view, 0);
    assert(view.orbit_camera.distance == dist_before);

    /* Consolidated post-switch reset sets Lagrange co-rotating, Collision real
     * scale, and clears sky/follow/tour/hovered/flight. */
    view.hovered = 3;
    view.follow = true;
    view.touring = true;
    view.flight.active = true;
    app_view_reset_after_scene_switch(&view, LESSON_LAGRANGE);
    assert(view.trail_frame == APP_TRAILS_COROTATING);
    assert(!view.follow && !view.touring && !view.flight.active && view.hovered == -1);
    app_view_reset_after_scene_switch(&view, LESSON_COLLISION);
    assert(view.render_mode == APP_SCALE_REAL && view.trail_frame == APP_TRAILS_PARENT);

    /* Tour refuses to stay active in scenes with no star/planet/dwarf stops. */
    assert(simulation_session_start_lesson(&session, LESSON_COLLISION, 1.0, PHYSICS_VERLET, 0.1));
    assert(!app_view_toggle_tour(&view, &session.system));
    assert(!view.touring);

    /* Tour advances cleanly through valid stops in core scene. */
    assert(simulation_session_start_lesson(&session, LESSON_CORE, 1.0, PHYSICS_VERLET, 15.0));
    assert(app_view_toggle_tour(&view, &session.system) && view.touring);
    int first = app_view_next_tour_stop(&view, &session.system, 0.016f);
    assert(first == 0); /* Sun */
    assert(app_view_next_tour_stop(&view, &session.system, 1.0f) == -1);
    int second = app_view_next_tour_stop(&view, &session.system, SOLAR_APP_TOUR_SECONDS);
    assert(second > 0);

    /* Pause immediately cancels run_until. */
    simulation_session_set_speed(&session, 1);
    simulation_session_run_until(&session, 3600.0);
    assert(session.run_until_seconds == 3600.0 && session.speed_preset == SOLAR_SPEED_PRESET_COUNT - 1);
    simulation_session_set_paused(&session, true);
    assert(session.paused && session.run_until_seconds < 0 && session.speed_preset == 1);
    simulation_session_destroy(&session);
}

static void test_depth_near_plane_and_sky_rectangular_frustum(void)
{
    /* Framed body well outside visual radius tightens near_plane 10x. */
    double loose = app_orbit_near_plane(10.0, 1.0, false);
    double tight = app_orbit_near_plane(10.0, 1.0, true);
    assert(fabs(loose - 0.01) < 1e-12);
    assert(fabs(tight - 0.1) < 1e-12);
    /* Zoomed close (dist <= 2 * r) keeps conservative 0.001 factor to avoid clipping. */
    assert(fabs(app_orbit_near_plane(1.5, 1.0, true) - 0.0015) < 1e-12);

    /* In a 40 deg vertical / 16:9 widescreen View from Earth aimed along +X:
     * Saturn dead ahead is in frustum; a Moon 28 deg straight above (+Y) is
     * off-screen vertically and excluded, while a Moon 15 deg above is included. */
    const double forward[3] = {1.0, 0.0, 0.0};
    const double saturn[3] = {1.4e12, 0.0, 0.0};
    const double pi = 3.14159265358979323846;
    const double moon_off[3] = {3.8e8 * cos(28.0 * pi / 180.0), 3.8e8 * sin(28.0 * pi / 180.0), 0.0};
    const double moon_in[3] = {3.8e8 * cos(15.0 * pi / 180.0), 3.8e8 * sin(15.0 * pi / 180.0), 0.0};
    const double behind[3] = {-3.8e8, 0.0, 0.0};
    assert(app_sky_body_in_frustum(saturn, 1.4e8, forward, 40.0f, 16.0f / 9.0f));
    assert(!app_sky_body_in_frustum(moon_off, 1.7e6, forward, 40.0f, 16.0f / 9.0f));
    assert(app_sky_body_in_frustum(moon_in, 1.7e6, forward, 40.0f, 16.0f / 9.0f));
    assert(!app_sky_body_in_frustum(behind, 1.7e6, forward, 40.0f, 16.0f / 9.0f));
}

int main(void)
{
    test_viewport_aspect_and_direct_camera_target_resolution();
    test_sky_mode_clears_orbit_framing_guards_commands_and_restores_cleanly();
    test_scale_morph_scene_switch_reset_tour_and_pause_cancel();
    test_depth_near_plane_and_sky_rectangular_frustum();
    puts("test_app_state passed");
    return 0;
}
