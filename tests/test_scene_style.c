#include "require_assert.h"

#include <assert.h>
#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "render/scene_style.h"
#include "sim/orbit.h"

static const double DEG = 3.14159265358979323846 / 180.0;

static double angle_degrees(Vec3d a, Vec3d b)
{
    double c = vec3d_dot(a, b) / (vec3d_length(a) * vec3d_length(b));
    if (c > 1) c = 1;
    if (c < -1) c = -1;
    return acos(c) / DEG;
}

static void test_texture_inventory_matches_assets(void)
{
    assert(RENDER_TEXTURE_VESTA_RELIEF == 31);
    assert(RENDER_TEXTURE_COUNT == 32);
    assert(strcmp(render_texture_file(RENDER_TEXTURE_VESTA_RELIEF), "vesta_relief.jpg") == 0);
    /* Every slot names a distinct file that exists in assets/textures/. The
     * browser fetches exactly these names, so a typo would silently fall back. */
    for (int i = 0; i < RENDER_TEXTURE_COUNT; ++i) {
        const char *name = render_texture_file((RenderTextureSlot)i);
        assert(name && strlen(name) > 4);
        for (int j = 0; j < i; ++j) assert(strcmp(name, render_texture_file((RenderTextureSlot)j)) != 0);
        char path[256];
        snprintf(path, sizeof(path), "assets/textures/%s", name);
        FILE *file = fopen(path, "rb");
        assert(file);
        fclose(file);
    }
    assert(render_texture_file(RENDER_TEXTURE_NONE) == NULL);
    assert(render_texture_file(RENDER_TEXTURE_COUNT) == NULL);

    assert(render_texture_for_body(BODY_ID_EARTH) == RENDER_TEXTURE_EARTH_DAY);
    /* Relief maps (A164, C9): the four worlds with measured global DEMs. */
    assert(render_relief_for_body(BODY_ID_MOON) == RENDER_TEXTURE_MOON_RELIEF);
    assert(render_relief_for_body(BODY_ID_MARS) == RENDER_TEXTURE_MARS_RELIEF);
    assert(render_relief_for_body(BODY_ID_MERCURY) == RENDER_TEXTURE_MERCURY_RELIEF);
    assert(render_relief_for_body(BODY_ID_VESTA) == RENDER_TEXTURE_VESTA_RELIEF);
    assert(render_relief_for_body(BODY_ID_EARTH) == RENDER_TEXTURE_NONE && render_relief_for_body(BODY_ID_SUN) == RENDER_TEXTURE_NONE);
    assert(render_texture_for_body(BODY_ID_SATURN) == RENDER_TEXTURE_SATURN);
    assert(render_texture_for_body(BODY_ID_SUN) == RENDER_TEXTURE_SUN);
    /* Moon maps (A109); every mapped body has an IAU spin model so its map
     * is oriented, not spun at random. */
    assert(render_texture_for_body(BODY_ID_IO) == RENDER_TEXTURE_IO);
    assert(render_texture_for_body(BODY_ID_PHOBOS) == RENDER_TEXTURE_PHOBOS);
    assert(render_texture_for_body((BodyId)605) == RENDER_TEXTURE_RHEA);
    assert(render_texture_for_body(BODY_ID_PLUTO) == RENDER_TEXTURE_PLUTO);
    for (int id = -2; id < 1000; ++id)
        if (render_texture_for_body((BodyId)id) >= 0 && render_texture_for_body((BodyId)id) != RENDER_TEXTURE_STARS)
            assert(render_body_orientation((BodyId)id, 0).known);
    /* No visible-light map: these stay lit colours instead of borrowed art. */
    assert(render_texture_for_body(BODY_ID_TITAN) == RENDER_TEXTURE_NONE);
    assert(render_texture_for_body(BODY_ID_DEIMOS) == RENDER_TEXTURE_NONE);
    assert(render_texture_for_body((BodyId)601) == RENDER_TEXTURE_NONE);
}

static void test_atmospheres_only_where_bodies_have_air(void)
{
    assert(render_atmosphere_for_body(BODY_ID_EARTH).strength > 0.3f);
    assert(render_atmosphere_for_body(BODY_ID_VENUS).strength > 0);
    assert(render_atmosphere_for_body(BODY_ID_NEPTUNE).strength > 0);
    assert(render_atmosphere_for_body(BODY_ID_MOON).strength == 0);
    assert(render_atmosphere_for_body(BODY_ID_TITAN).strength > 0);
    assert(render_atmosphere_for_body(BODY_ID_GANYMEDE).strength == 0);
    assert(render_atmosphere_for_body(BODY_ID_MERCURY).strength == 0);
    RenderAtmosphere earth = render_atmosphere_for_body(BODY_ID_EARTH);
    assert(earth.b > earth.r); /* Rayleigh scattering reads blue */
    RenderAtmosphere pluto = render_atmosphere_for_body(BODY_ID_PLUTO);
    assert(pluto.strength > 0.0f && pluto.strength < 0.25f && pluto.b > pluto.r);
}

static void test_orientation_vectors_are_orthonormal(void)
{
    const BodyId ids[] = {BODY_ID_SUN, BODY_ID_MERCURY, BODY_ID_VENUS, BODY_ID_EARTH, BODY_ID_MOON,
        BODY_ID_MARS, BODY_ID_JUPITER, BODY_ID_SATURN, BODY_ID_URANUS, BODY_ID_NEPTUNE,
        BODY_ID_IO, BODY_ID_TRITON, BODY_ID_PHOBOS, (BodyId)603, (BodyId)605, BODY_ID_PLUTO};
    for (size_t i = 0; i < sizeof(ids) / sizeof(ids[0]); ++i) {
        for (double d = -5000; d <= 15000; d += 2500) {
            RenderOrientation o = render_body_orientation(ids[i], d);
            assert(o.known);
            assert(fabs(vec3d_length(o.pole) - 1) < 1e-12);
            assert(fabs(vec3d_length(o.prime_meridian) - 1) < 1e-12);
            assert(fabs(vec3d_dot(o.pole, o.prime_meridian)) < 1e-12);
        }
    }
    RenderOrientation unknown = render_body_orientation(BODY_ID_TITAN, 0);
    assert(!unknown.known);
    assert(unknown.pole.y == 1 && unknown.prime_meridian.x == 1);
}

static void test_spin_axes_reproduce_known_obliquities(void)
{
    /* Angle between each IAU north pole and ecliptic north (+Y). These are
     * ecliptic-referenced, so allow a few degrees against the familiar
     * orbit-referenced obliquities (orbits are inclined up to ~3.4 deg). */
    const Vec3d north = {0, 1, 0};
    struct { BodyId id; double obliquity; double tolerance; } cases[] = {
        {BODY_ID_EARTH, 23.44, 0.05}, {BODY_ID_MARS, 25.19, 2.0}, {BODY_ID_JUPITER, 3.13, 1.5},
        {BODY_ID_SATURN, 26.73, 2.5}, {BODY_ID_NEPTUNE, 28.32, 2.0}, {BODY_ID_MERCURY, 0.03, 7.5},
    };
    for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); ++i) {
        double angle = angle_degrees(render_body_orientation(cases[i].id, 0).pole, north);
        assert(fabs(angle - cases[i].obliquity) <= cases[i].tolerance);
    }
    /* Retrograde rotators: the IAU defines "north" on the invariable plane's
     * north side, so the familiar obliquity belongs to the spin vector
     * sign(dW/dt) * pole. Uranus lies on its side (~98 deg), Venus is almost
     * upside down (~177 deg). */
    struct { BodyId id; double low, high; } retrograde[] = {{BODY_ID_URANUS, 95, 101}, {BODY_ID_VENUS, 174, 180}};
    for (size_t i = 0; i < 2; ++i) {
        RenderOrientation o = render_body_orientation(retrograde[i].id, 0);
        Vec3d spin = vec3d_scale(o.pole, o.spin_rate_degrees_per_day < 0 ? -1.0 : 1.0);
        double angle = angle_degrees(spin, north);
        assert(angle > retrograde[i].low && angle < retrograde[i].high);
    }
}

static void test_venus_and_uranus_spin_backwards(void)
{
    /* Spin angular velocity = (dW/dt) * pole. Seen from ecliptic north, Earth
     * turns prograde (+Y component); Venus and Uranus turn retrograde. */
    RenderOrientation earth = render_body_orientation(BODY_ID_EARTH, 0);
    RenderOrientation venus = render_body_orientation(BODY_ID_VENUS, 0);
    RenderOrientation uranus = render_body_orientation(BODY_ID_URANUS, 0);
    assert(earth.spin_rate_degrees_per_day * earth.pole.y > 0);
    assert(venus.spin_rate_degrees_per_day * venus.pole.y < 0);
    assert(uranus.spin_rate_degrees_per_day * uranus.pole.y < 0);
    /* A sidereal day: Earth's prime meridian returns after 0.99727 days. */
    RenderOrientation later = render_body_orientation(BODY_ID_EARTH, 360.0 / 360.9856235);
    /* Tolerance covers the slow pole precession and acos rounding near 1. */
    assert(angle_degrees(earth.prime_meridian, later.prime_meridian) < 1e-3);
    /* ...and has turned prograde (counterclockwise about +Y) after a quarter. */
    RenderOrientation quarter = render_body_orientation(BODY_ID_EARTH, 90.0 / 360.9856235);
    assert(vec3d_dot(vec3d_cross(earth.prime_meridian, quarter.prime_meridian), earth.pole) > 0.99);
}

static void test_greenwich_points_at_its_j2000_sidereal_angle(void)
{
    /* At J2000.0 Greenwich has right ascension ~280.46 deg (GMST). Undo the
     * simulation mapping (x, y, z) = ecliptic (X, Z, -Y), then rotate the
     * ecliptic back to the equator by +23.439 deg about X. */
    Vec3d m = render_body_orientation(BODY_ID_EARTH, 0).prime_meridian;
    double X = m.x, Y = -m.z, Z = m.y, e = 23.439291111 * DEG;
    double eq_y = cos(e) * Y - sin(e) * Z, eq_x = X;
    double ra = atan2(eq_y, eq_x) / DEG;
    if (ra < 0) ra += 360;
    assert(fabs(ra - 280.46) < 0.5);
}

static void test_trail_and_grid_fades(void)
{
    assert(render_trail_alpha(0, 1) == 1.0f);
    assert(render_trail_alpha(99, 100) == 1.0f);
    float previous = 0;
    for (size_t i = 0; i < 100; ++i) {
        float a = render_trail_alpha(i, 100);
        assert(a >= previous && a > 0.05f && a <= 1.0f);
        previous = a;
    }
    assert(render_trail_alpha(0, 100) < 0.3f);

    assert(render_grid_alpha(0, 10) > 0.2f);
    assert(render_grid_alpha(10, 10) == 0.0f);
    assert(render_grid_alpha(20, 10) == 0.0f);
    assert(render_grid_alpha(2, 10) >= render_grid_alpha(6, 10));
    assert(render_grid_alpha(6, 10) >= render_grid_alpha(9, 10));

    assert(render_glow_intensity(0) == 1.0f);
    assert(render_glow_intensity(1) == 0.0f && render_glow_intensity(2) == 0.0f);
    assert(render_glow_intensity(0.3) > render_glow_intensity(0.6));
}

static void test_grid_levels_cross_fade_by_decade(void)
{
    RenderGridLevels near = render_grid_levels(10.0);
    assert(fabs(near.minor_spacing - 1.0) < 1e-12 && fabs(near.major_spacing - 10.0) < 1e-12);
    assert(fabs(near.minor_alpha - 1.0) < 1e-12 && fabs(near.radius - 35.0) < 1e-12);
    /* Just below the next decade the minor lines have almost faded out, and
     * just past it the old major spacing becomes the new, fully opaque minor
     * spacing: the visible grid is continuous across the switch. */
    RenderGridLevels before = render_grid_levels(99.9), after = render_grid_levels(100.1);
    assert(before.minor_alpha < 0.01 && fabs(before.major_spacing - 10.0) < 1e-12);
    assert(fabs(after.minor_spacing - 10.0) < 1e-12 && after.minor_alpha > 0.99);
    /* Line counts stay bounded at every zoom: at most ~1000 minor lines across. */
    for (double d = 1e-4; d < 1e5; d *= 1.37) {
        RenderGridLevels g = render_grid_levels(d);
        assert(2 * g.radius / g.minor_spacing <= 1000.0 + 1e-6);
        assert(g.minor_alpha > 0 && g.minor_alpha <= 1);
    }
    assert(render_grid_levels(0).minor_spacing > 0); /* degenerate camera stays finite */
}

static void test_projected_radius_follows_pinhole_camera(void)
{
    /* A unit sphere filling half the view height at 90 deg: tan(45) = 1, so at
     * distance 1 the half-height spans 1 unit = 500 px on a 1000 px viewport. */
    assert(fabs(render_projected_radius_pixels(1, 1, 90, 1000) - 500) < 1e-9);
    assert(fabs(render_projected_radius_pixels(1, 10, 90, 1000) - 50) < 1e-9);
    /* A 0.012-unit moon 30 units away through the default 45 deg camera is
     * well under a pixel, so it is drawn as a point. */
    assert(render_projected_radius_pixels(0.012, 30, 45, 1000) < RENDER_MESH_MIN_RADIUS_PIXELS);
    assert(render_projected_radius_pixels(1, 0, 45, 1000) == 0);
    /* One pixel back in world units is the inverse: a body that many units
     * across projects to exactly one pixel. */
    double pixel = render_world_units_per_pixel(30, 45, 1000);
    assert(fabs(render_projected_radius_pixels(pixel / 2, 30, 45, 1000) - 0.5) < 1e-9);
    assert(render_world_units_per_pixel(0, 45, 1000) == 0);
    assert(render_projected_radius_pixels(-1, 1, 45, 1000) == 0);
}

static void test_labels_name_planets_and_zoomed_in_moons(void)
{
    assert(render_body_wants_label(BODY_KIND_STAR, false, true, 0.3, 0));
    assert(render_body_wants_label(BODY_KIND_PLANET, false, true, 0.3, 0));
    assert(render_body_wants_label(BODY_KIND_MOON, true, false, 0.1, 0)); /* selected */
    /* Through the telescope (A149) the target's moons are named however
     * small, once they stand clear of the planet; unknown radii stay
     * unnamed markers. */
    assert(render_moon_spread_factor(BODY_ID_MARS) == 40.0);
    assert(render_moon_spread_factor(BODY_ID_JUPITER) == 1.0);
    assert(render_sky_moon_wants_label(true, RENDER_LABEL_MIN_SEPARATION_PIXELS + 1));
    assert(!render_sky_moon_wants_label(true, RENDER_LABEL_MIN_SEPARATION_PIXELS - 1));
    assert(!render_sky_moon_wants_label(false, 500));
    assert(render_real_moon_wants_label(true, RENDER_LABEL_MIN_SEPARATION_PIXELS + 1));
    assert(!render_real_moon_wants_label(true, RENDER_LABEL_MIN_SEPARATION_PIXELS - 1));
    assert(!render_real_moon_wants_label(false, 500));
    /* A moon tucked against its parent in the overview stays unnamed... */
    assert(!render_body_wants_label(BODY_KIND_MOON, false, true, 5, 10));
    /* ...as does a sub-pixel one, but a visible moon of a framed family is named. */
    assert(!render_body_wants_label(BODY_KIND_MOON, false, true, 1, 200));
    assert(render_body_wants_label(BODY_KIND_MOON, false, true, 4, 200));
    assert(render_body_wants_label(BODY_KIND_ASTEROID, false, true, 3, 80));
    /* Unknown-size tracer moons (wire markers) stay unnamed unless selected. */
    assert(!render_body_wants_label(BODY_KIND_MOON, false, false, 4, 200));
}

static void test_declutter_keeps_the_most_important_labels(void)
{
    RenderLabelBox boxes[4] = {
        {100, 100, 60, 16, 10, false},  /* low priority, overlaps the Sun's label */
        {110, 104, 40, 16, 90, false},  /* Sun */
        {300, 100, 50, 16, 80, false},  /* a planet far away */
        {305, 110, 50, 16, 80, false},  /* equal priority overlap: first one wins */
    };
    render_declutter_labels(boxes, 4);
    assert(!boxes[0].visible && boxes[1].visible && boxes[2].visible && !boxes[3].visible);
    RenderLabelBox apart[2] = {{0, 0, 10, 10, 1, false}, {30, 0, 10, 10, 1, false}};
    render_declutter_labels(apart, 2);
    assert(apart[0].visible && apart[1].visible);
}

static void test_declutter_avoids_panels_and_other_discs(void)
{
    assert(render_rect_overlaps_circle(90, 90, 20, 20, 100, 100, 5));
    assert(render_rect_overlaps_circle(105, 95, 20, 10, 100, 100, 8));
    assert(!render_rect_overlaps_circle(110, 110, 20, 10, 100, 100, 8));

    const double panels[2][4] = {{0, 0, 300, 80}, {900, 80, 300, 250}};
    const RenderLabelDisc discs[2] = {{400, 200, 40}, {600, 200, 20}};
    const RenderLabelObstacles obstacles = {panels, 2, discs, 2, 2.0f};
    RenderLabelBox boxes[3] = {
        {100, 40, 60, 16, 800, false},  /* hits HUD panel -> flips to candidate below */
        {380, 190, 50, 16, 700, false}, /* overlaps disc 0 (another body) -> flips clear */
        {950, 120, 50, 16, 600, false}, /* trapped inside inspector -> hidden */
    };
    const RenderLabelBox cands[3][4] = {
        {{100, 40, 60, 16, 800, false}, {100, 90, 60, 16, 800, false}},
        {{380, 190, 50, 16, 700, false}, {580, 230, 50, 16, 700, false}},
        {{950, 120, 50, 16, 600, false}, {950, 150, 50, 16, 600, false}},
    };
    const int cand_counts[3] = {2, 2, 2};
    const int owners[3] = {-1, 1, -1};
    render_declutter_labels_with_obstacles(boxes, cands, cand_counts, owners, 3, &obstacles);
    assert(boxes[0].visible && boxes[0].y == 90);
    assert(boxes[1].visible && boxes[1].x == 580 && boxes[1].y == 230);
    assert(!boxes[2].visible);

    /* A label may stay on its own large disc when no outside slot exists. */
    RenderLabelBox self_label = {380, 190, 40, 16, 1000, false};
    int self_owner = 0;
    render_declutter_labels_with_obstacles(&self_label, NULL, NULL, &self_owner, 1, &obstacles);
    assert(self_label.visible);
}

static void test_trail_detail_follows_screen_extent(void)
{
    /* A full 1025-point trail along 8000 px of path keeps every sample;
     * along 4000 px (1000 points at 4 px spacing) every second one... */
    assert(render_trail_stride_for_extent(1025, 1, 8000) == 1);
    assert(render_trail_stride_for_extent(1025, 1, 4000) == 2);
    /* ...one spanning 100 px needs ~25 points (4 px apart: on a curve of
     * radius 20 px a 4 px chord strays 0.1 px from the arc)... */
    size_t stride = render_trail_stride_for_extent(1025, 1, 100);
    assert(stride >= 40 && stride <= 42 && 1024 / stride >= 24);
    /* ...a sub-pixel trail keeps the 12-point floor so its shape survives,
     * and the renderer's own segment budget is never undercut. */
    assert(1024 / render_trail_stride_for_extent(1025, 1, 0.5) >= RENDER_TRAIL_MIN_POINTS - 1);
    assert(render_trail_stride_for_extent(5000, 5, 4000) == 5);
    assert(render_trail_stride_for_extent(10, 1, 1) == 1);
    assert(render_trail_stride_for_extent(1025, 1, -1) == 1);
}

static void test_small_wire_markers_become_dots(void)
{
    /* A marker that reads as a wireframe keeps it; a few-pixel blob becomes
     * a dot of about the same size, never smaller than any other dot. */
    assert(render_marker_draws_wire(3.0) && render_marker_draws_wire(40.0));
    assert(!render_marker_draws_wire(2.9) && !render_marker_draws_wire(0.0));
    assert(render_marker_dot_pixels(2.0) == 3.0);
    assert(render_marker_dot_pixels(0.5) == RENDER_DOT_PIXELS);
}

static void test_frustum_outcodes_skip_only_invisible_segments(void)
{
    /* Camera at (0, 0, 10) looking down -z with +y up, 60 degree vertical
     * field of view, a 2:1 image: tan(30 deg) = 0.577 up, 1.155 sideways. */
    RenderFrustum f = render_frustum((Vec3d){0, 0, 10}, (Vec3d){0, 0, -1}, (Vec3d){0, 1, 0}, 60, 2, 0);
    assert(render_frustum_outcode(&f, (Vec3d){0, 0, 0}) == 0);
    assert(render_frustum_outcode(&f, (Vec3d){10, 5, 0}) == 0);      /* inside, near the corner */
    unsigned right = render_frustum_outcode(&f, (Vec3d){12, 0, 0});
    unsigned left = render_frustum_outcode(&f, (Vec3d){-12, 0, 0});
    unsigned above = render_frustum_outcode(&f, (Vec3d){0, 6, 0});
    assert(right && left && above && !(right & left) && !(right & above));
    /* Behind the camera is outside some side plane. */
    assert(render_frustum_outcode(&f, (Vec3d){0, 0, 20}) != 0);
    /* Both ends right of the view: skipped. Ends on opposite sides of the
     * view: the segment crosses the screen, so it must be kept. */
    assert(right & render_frustum_outcode(&f, (Vec3d){30, 1, -5}));
    assert(!(right & left));
    /* The margin widens the view: a point just outside becomes inside. */
    RenderFrustum wide = render_frustum((Vec3d){0, 0, 10}, (Vec3d){0, 0, -1}, (Vec3d){0, 1, 0}, 60, 2, 0.05);
    assert(render_frustum_outcode(&f, (Vec3d){0, 5.9, 0}) != 0 && render_frustum_outcode(&wide, (Vec3d){0, 5.9, 0}) == 0);
}

static void test_trail_segments_stop_at_the_body_surface(void)
{
    Vec3d center = {0, 0, 0};
    /* Outside -> centre: the end moves out to the surface along the segment. */
    Vec3d a = {3, 0, 0}, b = {0, 0, 0};
    assert(render_clip_segment_outside_sphere(&a, &b, center, 1.0));
    assert(fabs(a.x - 3) < 1e-12 && fabs(b.x - 1) < 1e-12 && b.y == 0 && b.z == 0);
    /* Centre -> outside: the start moves out instead. */
    a = (Vec3d){0, 0, 0}; b = (Vec3d){0, 0, -4};
    assert(render_clip_segment_outside_sphere(&a, &b, center, 2.0));
    assert(fabs(a.z + 2) < 1e-12 && fabs(b.z + 4) < 1e-12);
    /* Entirely outside: untouched. Entirely inside: dropped. */
    a = (Vec3d){5, 0, 0}; b = (Vec3d){6, 1, 0};
    assert(render_clip_segment_outside_sphere(&a, &b, center, 1.0) && a.x == 5 && b.x == 6);
    a = (Vec3d){0.1, 0, 0}; b = (Vec3d){0.2, 0, 0};
    assert(!render_clip_segment_outside_sphere(&a, &b, center, 1.0));
}

static void test_chord_clip_splits_segments_piercing_a_sphere(void)
{
    Vec3d center = {0, 0, 0}, out_a[2], out_b[2];
    double t0[2], t1[2];
    /* Both endpoints outside, chord pierces straight through the unit sphere. */
    int parts = render_clip_chord_outside_sphere((Vec3d){-3, 0, 0}, (Vec3d){3, 0, 0}, center, 1.0, out_a, out_b, t0, t1);
    assert(parts == 2);
    assert(fabs(out_a[0].x + 3) < 1e-12 && fabs(out_b[0].x + 1) < 1e-12 && fabs(t0[0]) < 1e-12 && fabs(t1[0] - 1.0 / 3.0) < 1e-12);
    assert(fabs(out_a[1].x - 1) < 1e-12 && fabs(out_b[1].x - 3) < 1e-12 && fabs(t0[1] - 2.0 / 3.0) < 1e-12 && fabs(t1[1] - 1.0) < 1e-12);
    /* Both outside, chord misses sphere cleanly. */
    parts = render_clip_chord_outside_sphere((Vec3d){-3, 2, 0}, (Vec3d){3, 2, 0}, center, 1.0, out_a, out_b, t0, t1);
    assert(parts == 1 && out_a[0].x == -3 && out_b[0].x == 3 && t0[0] == 0 && t1[0] == 1);
    /* Both outside beyond one side of sphere: no split. */
    parts = render_clip_chord_outside_sphere((Vec3d){2, 0, 0}, (Vec3d){5, 0, 0}, center, 1.0, out_a, out_b, t0, t1);
    assert(parts == 1 && out_a[0].x == 2 && out_b[0].x == 5);
    /* One inside, one outside: single clipped piece with matching t bounds. */
    parts = render_clip_chord_outside_sphere((Vec3d){0, 0, 0}, (Vec3d){2, 0, 0}, center, 1.0, out_a, out_b, t0, t1);
    assert(parts == 1 && fabs(out_a[0].x - 1) < 1e-12 && fabs(out_b[0].x - 2) < 1e-12 && fabs(t0[0] - 0.5) < 1e-12 && t1[0] == 1);
    /* Both inside: dropped. */
    assert(render_clip_chord_outside_sphere((Vec3d){-0.2, 0, 0}, (Vec3d){0.2, 0, 0}, center, 1.0, out_a, out_b, t0, t1) == 0);
}

static void test_sun_glare_fades_once_the_disc_is_resolved(void)
{
    assert(render_sun_glare_strength(0.5) == 1.0f && render_sun_glare_strength(16) == 1.0f);
    assert(fabsf(render_sun_glare_strength(300) - 0.1f) < 1e-6f && fabsf(render_sun_glare_strength(5000) - 0.1f) < 1e-6f);
    float previous = 1.0f;
    for (double px = 20; px <= 300; px *= 1.3) {
        float s = render_sun_glare_strength(px);
        assert(s < previous && s > 0.1f);
        previous = s;
    }
    assert(render_sun_glare_strength(NAN) == 1.0f);
}

static void test_edge_on_orbits_dim(void)
{
    Vec3d up = {0, 1, 0};
    /* Face-on: full; edge-on: 0.3; 20 degrees and beyond: full again. */
    assert(render_edge_on_fade(up, (Vec3d){0, -5, 0}) == 1.0f);
    assert(fabsf(render_edge_on_fade(up, (Vec3d){3, 0, 0}) - 0.3f) < 1e-6f);
    double r = 20.0 * 3.14159265358979323846 / 180.0;
    assert(fabsf(render_edge_on_fade(up, (Vec3d){cos(r), sin(r), 0}) - 1.0f) < 1e-5f);
    float low = render_edge_on_fade(up, (Vec3d){1, 0.05, 0}), mid = render_edge_on_fade(up, (Vec3d){1, 0.2, 0});
    assert(low > 0.3f && low < mid && mid < 1.0f);
    assert(render_edge_on_fade((Vec3d){0, 0, 0}, up) == 1.0f && render_edge_on_fade(up, (Vec3d){0, 0, 0}) == 1.0f);
}

static void test_planetshine_orders_sources_physically(void)
{
    RenderShineSource earth = render_shine_source(BODY_ID_EARTH), jupiter = render_shine_source(BODY_ID_JUPITER);
    assert(earth.bond_albedo > 0.29f && earth.bond_albedo < 0.32f && earth.b > earth.r);
    assert(jupiter.bond_albedo > 0.3f && render_shine_source(BODY_ID_MOON).bond_albedo > 0);
    /* Earthshine on the Moon: brightest under a full Earth (new Moon). */
    float full = render_planetshine_exposure(0.306, 6371e3, 384400e3, 1.0);
    float crescent = render_planetshine_exposure(0.306, 6371e3, 384400e3, 0.1);
    assert(full > crescent && crescent > 0 && full < 0.035f);
    /* Jupiter-shine on Io is far stronger, near the top of the exposure. */
    float io = render_planetshine_exposure(0.343, 69911e3, 421700e3, 1.0);
    assert(io > full && io > 0.034f && io <= 0.035f);
    /* A faint source far away contributes nothing; bad inputs are zero. */
    assert(render_planetshine_exposure(0.1, 1e3, 1e9, 1.0) == 0.0f);
    assert(render_planetshine_exposure(0.3, 6371e3, 384400e3, 0.0) == 0.0f);
    assert(render_planetshine_exposure(0.3, 6371e3, 1e3, 1.0) == 0.0f);
    assert(render_planetshine_exposure(NAN, 6371e3, 384400e3, 1.0) == 0.0f);
    /* Ringshine: none edge-on, growing with the Sun's elevation, capped. */
    assert(render_ringshine_exposure(0) == 0.0f);
    assert(render_ringshine_exposure(0.1) < render_ringshine_exposure(-0.3));
    assert(fabsf(render_ringshine_exposure(0.45) - 0.03f) < 1e-6f && fabsf(render_ringshine_exposure(1) - 0.03f) < 1e-6f);
}

static void test_star_catalogue_and_looks(void)
{
    assert(render_star_count() == 5044);
    Vec3d d; float mag, bv;
    size_t brightest = 0; float best = 99;
    for (size_t k = 0; k < render_star_count(); ++k) {
        assert(render_star(k, &d, &mag, &bv));
        assert(fabs(vec3d_length(d) - 1.0) < 1e-6 && mag <= 6.0f && bv > -0.5f && bv < 3.5f); /* carbon stars reach 3.3 */
        if (mag < best) { best = mag; brightest = k; }
    }
    assert(!render_star(render_star_count(), &d, &mag, &bv));
    /* Stored brightest first; wide fields draw to 4.5, mid fields stay <= 6, telescopes to 8.0. */
    float previous = -10;
    for (size_t k = 0; k < render_star_count(); ++k) { render_star(k, &d, &mag, &bv); assert(mag >= previous); previous = mag; }
    assert(render_star_limit_magnitude(45) == 4.5 && render_star_limit_magnitude(1) == 8.0 && render_star_limit_magnitude(NAN) == 4.5);
    assert(render_star_limit_magnitude(15) < 6.0 && render_star_limit_magnitude(0.25) == 8.0);
    assert(render_star_limit_magnitude(10) > 4.5 && render_star_limit_magnitude(10) < render_star_limit_magnitude(5));
    assert(render_star_draw_count(45) == 921 && render_star_draw_count(2) == render_star_count());
    assert(render_star_draw_count(10) > 921 && render_star_draw_count(10) < render_star_count());
    /* Sirius (RA 101.29, Dec -16.72) is the brightest star in the table. */
    assert(brightest == 0);
    render_star(brightest, &d, &mag, &bv);
    Vec3d sirius = orbit_icrf_direction(101.2872, -16.7161);
    assert(mag < -1.4f && vec3d_dot(d, sirius) > cos(0.1 * 3.14159265358979323846 / 180.0));
    /* Brighter is bigger and stronger; hot stars bluer, cool stars redder. */
    RenderStarLook bright = render_star_look(-1.44f, 0.0f), faint = render_star_look(6.0f, 0.65f);
    RenderStarLook mid_faint = render_star_look(7.0f, 0.65f);
    RenderStarLook dimmer = render_star_look(8.0f, 0.65f);
    assert(bright.radius_px > faint.radius_px && bright.intensity > faint.intensity);
    assert(faint.radius_px > 1.0f && faint.intensity > 0.2f && bright.intensity <= 1.0f);
    assert(mid_faint.radius_px > dimmer.radius_px && mid_faint.radius_px < faint.radius_px);
    assert(mid_faint.intensity > dimmer.intensity && mid_faint.intensity < faint.intensity);
    assert(dimmer.radius_px >= 0.9f && dimmer.radius_px < faint.radius_px);
    assert(dimmer.intensity >= 0.11f && dimmer.intensity < faint.intensity);
    RenderStarLook blue = render_star_look(1.0f, -0.2f), red = render_star_look(1.0f, 1.8f);
    assert(blue.b > blue.r && red.r > red.b && red.b >= 0.5f);
    float sun[3], candle[3];
    render_blackbody_rgb(5772, sun);
    render_blackbody_rgb(1900, candle);
    assert(sun[0] == 1.0f && sun[2] > 0.8f && candle[2] < 0.3f);
}

static void test_own_path_fades_over_its_disc(void)
{
    /* Camera on +z looking at a unit body at the origin, 10 units away. */
    Vec3d camera = {0, 0, 10}, center = {0, 0, 0};
    /* On the line of sight, in front of the body: hidden. */
    assert(render_own_disc_fade((Vec3d){0, 0, 4}, camera, center, 1.0) == 0.0f);
    /* In front, inside the disc's outline (0.05 rad off axis vs 0.1 disc). */
    assert(render_own_disc_fade((Vec3d){0.25, 0, 5}, camera, center, 1.0) == 0.0f);
    /* Well clear of the disc, or beyond the centre (depth hides it): full. */
    assert(render_own_disc_fade((Vec3d){3, 0, 5}, camera, center, 1.0) == 1.0f);
    assert(render_own_disc_fade((Vec3d){0.5, 0, -3}, camera, center, 1.0) == 1.0f);
    /* Just outside the limb: partly faded, monotonic outward. */
    float near_limb = render_own_disc_fade((Vec3d){0.6, 0, 5}, camera, center, 1.0);
    float farther = render_own_disc_fade((Vec3d){0.7, 0, 5}, camera, center, 1.0);
    assert(near_limb > 0.0f && near_limb < farther && farther < 1.0f);
    /* Degenerate: camera inside the body, zero radius. */
    assert(render_own_disc_fade((Vec3d){0, 0, 4}, (Vec3d){0, 0, 0.5}, center, 1.0) == 1.0f);
    assert(render_own_disc_fade((Vec3d){0, 0, 4}, camera, center, 0.0) == 1.0f);
}

static void test_sphere_matches_simulation_handedness_and_map_layout(void)
{
    const int slices = 16, rings = 8;
    size_t vertices = render_sphere_vertex_count(slices, rings);
    size_t indices = render_sphere_index_count(slices, rings);
    assert(vertices == (size_t)(slices + 1) * (rings + 1));
    assert(indices == (size_t)slices * rings * 6);
    float positions[17 * 9 * 3], normals[17 * 9 * 3], texcoords[17 * 9 * 2];
    unsigned short index[16 * 8 * 6];
    assert(render_build_sphere(slices, rings, positions, normals, texcoords, index));
    for (size_t i = 0; i < vertices; ++i) {
        float *p = &positions[i * 3], *n = &normals[i * 3];
        assert(fabsf(p[0] * p[0] + p[1] * p[1] + p[2] * p[2] - 1) < 1e-5f);
        assert(fabsf(p[0] - n[0]) < 1e-6f && fabsf(p[1] - n[1]) < 1e-6f && fabsf(p[2] - n[2]) < 1e-6f);
        assert(texcoords[i * 2] >= 0 && texcoords[i * 2] <= 1 && texcoords[i * 2 + 1] >= 0 && texcoords[i * 2 + 1] <= 1);
    }
    for (size_t i = 0; i < indices; ++i) assert(index[i] < vertices);
    /* Row 0 is the north pole (+Y) at the top of the image (v = 0). */
    assert(fabsf(positions[1] - 1) < 1e-6f && texcoords[1] == 0.0f);
    /* Image centre (u = 0.5) on the equator is longitude 0, pointing +X;
     * a quarter turn east (u = 0.75) points -Z, i.e. ecliptic +Y. */
    size_t equator = (size_t)(rings / 2) * (slices + 1);
    float *zero = &positions[(equator + slices / 2) * 3];
    float *east = &positions[(equator + slices * 3 / 4) * 3];
    assert(fabsf(texcoords[(equator + slices / 2) * 2] - 0.5f) < 1e-6f);
    assert(zero[0] > 0.999f && fabsf(zero[2]) < 1e-5f);
    assert(east[2] < -0.999f);
    /* Triangles wind counterclockwise seen from outside (OpenGL front faces). */
    for (size_t t = 0; t < indices; t += 3) {
        float *a = &positions[index[t] * 3], *b = &positions[index[t + 1] * 3], *c = &positions[index[t + 2] * 3];
        Vec3d ab = {b[0] - a[0], b[1] - a[1], b[2] - a[2]}, ac = {c[0] - a[0], c[1] - a[1], c[2] - a[2]};
        Vec3d centroid = {(a[0] + b[0] + c[0]) / 3, (a[1] + b[1] + c[1]) / 3, (a[2] + b[2] + c[2]) / 3};
        Vec3d normal = vec3d_cross(ab, ac);
        if (vec3d_length(normal) > 1e-9) assert(vec3d_dot(normal, centroid) > 0);
    }
}

static void test_ring_annulus_spans_requested_radii(void)
{
    const int segments = 12;
    size_t vertices = render_ring_vertex_count(segments), indices = render_ring_index_count(segments);
    assert(vertices == (size_t)(segments + 1) * 2 && indices == (size_t)segments * 6);
    float positions[26 * 3], normals[26 * 3], texcoords[26 * 2];
    unsigned short index[12 * 6];
    assert(render_build_ring(segments, 1.15f, 2.4f, positions, normals, texcoords, index));
    for (size_t i = 0; i < vertices; ++i) {
        float r = sqrtf(positions[i * 3] * positions[i * 3] + positions[i * 3 + 2] * positions[i * 3 + 2]);
        bool inner = (i % 2) == 0;
        assert(fabsf(r - (inner ? 1.15f : 2.4f)) < 1e-5f);
        assert(positions[i * 3 + 1] == 0 && normals[i * 3 + 1] == 1);
        assert(texcoords[i * 2] == (inner ? 0.0f : 1.0f));
    }
    for (size_t i = 0; i < indices; ++i) assert(index[i] < vertices);
    assert(!render_build_ring(2, 1.15f, 2.4f, positions, normals, texcoords, index));
    assert(!render_build_ring(segments, 2.4f, 1.15f, positions, normals, texcoords, index));
}

/* Orbit guides (SPEC A107): the two-body conic through a body's current
 * parent-relative state, drawn for reading only. */
static void test_orbit_guide_reproduces_the_conic_through_the_state(void)
{
    const double mu = 1.32712440018e20, q = 4.6e10, e = 0.2056;
    OrbitState perihelion;
    assert(orbit_state(q, e, mu, 0.0, &perihelion));
    /* Tilt the orbit so the guide is checked off the reference plane too. */
    Vec3d r = orbit_orient(perihelion.position_m, 7.0, 48.3, 29.1);
    Vec3d v = orbit_orient(perihelion.velocity_mps, 7.0, 48.3, 29.1);
    RenderOrbitGuide guide;
    assert(render_orbit_guide(r, v, mu, &guide));
    double a = q / (1 - e);
    assert(fabs(guide.semi_major_m - a) / a < 1e-9);
    assert(fabs(guide.eccentricity - e) < 1e-9);
    /* E = 0 is periapsis (where the body is), E = pi is apoapsis. */
    Vec3d periapsis = render_orbit_guide_point(&guide, 1.0, 0.0);
    assert(vec3d_length(vec3d_sub(periapsis, r)) / q < 1e-9);
    assert(fabs(vec3d_length(render_orbit_guide_point(&guide, -1.0, 0.0)) - a * (1 + e)) / a < 1e-9);
    /* Every point lies in the orbit plane (normal r x v) at the conic radius
     * a (1 - e cos E). */
    Vec3d normal = vec3d_cross(r, v);
    for (int k = 0; k < 16; ++k) {
        double E = k * 2 * 3.14159265358979323846 / 16;
        Vec3d point = render_orbit_guide_point(&guide, cos(E), sin(E));
        assert(fabs(vec3d_dot(point, normal)) / (vec3d_length(point) * vec3d_length(normal)) < 1e-9);
        assert(fabs(vec3d_length(point) - a * (1 - e * cos(E))) / a < 1e-9);
    }
    /* Seen from the orbit normal the guide turns the way the body moves:
     * a quarter turn after periapsis points along the velocity there. */
    Vec3d ahead = render_orbit_guide_point(&guide, 0.0, 1.0);
    assert(vec3d_dot(vec3d_sub(ahead, periapsis), v) > 0);
}

static void test_orbit_guide_skips_open_or_degenerate_orbits(void)
{
    RenderOrbitGuide guide;
    const double mu = 3.986004418e14, r = 7.0e6;
    double escape = sqrt(2 * mu / r);
    assert(!render_orbit_guide((Vec3d){r, 0, 0}, (Vec3d){0, 0, -1.01 * escape}, mu, &guide));
    assert(!render_orbit_guide((Vec3d){r, 0, 0}, (Vec3d){0, 0, -escape}, mu, &guide));
    assert(!render_orbit_guide((Vec3d){r, 0, 0}, (Vec3d){-1000, 0, 0}, mu, &guide)); /* radial: no plane */
    assert(!render_orbit_guide((Vec3d){r, 0, 0}, (Vec3d){0, 0, -7000}, 0.0, &guide));
    assert(!render_orbit_guide((Vec3d){0, 0, 0}, (Vec3d){0, 0, -7000}, mu, &guide));
    assert(render_orbit_guide((Vec3d){r, 0, 0}, (Vec3d){0, 0, -sqrt(mu / r)}, mu, &guide));
    assert(guide.eccentricity < 1e-9 && fabs(guide.semi_major_m - r) < 1e-3);
}

static void test_orbit_guide_detail_follows_screen_size(void)
{
    assert(render_orbit_guide_segments(0.0) == 0);
    assert(render_orbit_guide_segments(RENDER_ORBIT_GUIDE_MIN_PIXELS * 0.99) == 0);
    int small = render_orbit_guide_segments(RENDER_ORBIT_GUIDE_MIN_PIXELS);
    int large = render_orbit_guide_segments(2000.0);
    assert(small >= RENDER_ORBIT_GUIDE_MIN_SEGMENTS && large <= RENDER_ORBIT_GUIDE_MAX_SEGMENTS && large > small);
    assert(render_orbit_guide_segments(1e9) == RENDER_ORBIT_GUIDE_MAX_SEGMENTS);
    for (double px = 10; px < 5000; px *= 1.7)
        assert(render_orbit_guide_segments(px * 1.7) >= render_orbit_guide_segments(px));
}

/* Screen markers (SPEC A108): ring markers keep dot-sized planets findable;
 * the selection brackets always clear the drawn body. */
static void test_markers_find_small_planets_and_frame_the_selection(void)
{
    assert(render_body_wants_ring_marker(BODY_KIND_PLANET, 1.0));
    assert(render_body_wants_ring_marker(BODY_KIND_DWARF_PLANET, 2.0));
    assert(!render_body_wants_ring_marker(BODY_KIND_PLANET, RENDER_RING_MARKER_MAX_RADIUS_PIXELS));
    assert(!render_body_wants_ring_marker(BODY_KIND_MOON, 1.0));
    assert(!render_body_wants_ring_marker(BODY_KIND_STAR, 1.0));
    double previous = 0;
    for (double radius = 0; radius < 400; radius += 7) {
        double half = render_selection_bracket_half_size(radius);
        assert(half > radius && half >= RENDER_SELECTION_MIN_HALF_PIXELS && half >= previous);
        previous = half;
    }
    assert(render_selection_wants_brackets(0) && render_selection_wants_brackets(40));
    for (double radius = 0; radius < 300; radius += 11)
        assert(render_hover_ring_radius(radius) > radius && render_hover_ring_radius(radius) > RENDER_RING_MARKER_RADIUS_PIXELS);
    assert(!render_selection_wants_brackets(RENDER_SELECTION_MAX_RADIUS_PIXELS));
}

/* Eclipse shadows (SPEC A111): the fraction of the Sun's disc an occluding
 * sphere hides, as the lighting shader computes it. */
static void test_eclipse_fraction_covers_umbra_penumbra_and_annulus(void)
{
    const double sun = 0.0025; /* ~ the Sun's angular radius at Earth, rad */
    /* A large occluder centred on the Sun: total eclipse (umbra). */
    assert(fabs(render_eclipse_fraction(0, 0.01, sun) - 1) < 1e-12);
    /* Separated by more than both radii: no shadow. */
    assert(render_eclipse_fraction(0.01 + sun + 1e-6, 0.01, sun) == 0);
    /* Smaller than the Sun and centred: an annulus hides (rho/sigma)^2. */
    assert(fabs(render_eclipse_fraction(0, 0.5 * sun, sun) - 0.25) < 1e-12);
    /* The fraction never grows as the occluder moves away. */
    double previous = 1;
    for (double theta = 0; theta < 0.02; theta += 0.0002) {
        double f = render_eclipse_fraction(theta, 0.01, sun);
        assert(f >= 0 && f <= previous + 1e-15);
        previous = f;
    }
    assert(render_eclipse_fraction(0, 0, sun) == 0 && render_eclipse_fraction(0, 0.01, 0) == 1);
}

/* Click to select (SPEC A112): the body under the pointer, else the nearest
 * one within a finger-sized slop; planets win over the moons beside them. */
static void test_pick_prefers_the_body_under_the_pointer(void)
{
    RenderPickCandidate bodies[] = {
        {100, 100, 40, BODY_KIND_PLANET, true},   /* 0: a big disc */
        {130, 100, 2, BODY_KIND_MOON, true},      /* 1: a moon dot inside the disc's edge */
        {300, 300, 0.5, BODY_KIND_PLANET, true},  /* 2: a dot-sized planet */
        {306, 300, 0.5, BODY_KIND_MOON, true},    /* 3: its moon, 6 px away */
        {500, 500, 1, BODY_KIND_MOON, false},     /* 4: behind the camera */
    };
    size_t n = sizeof(bodies) / sizeof(bodies[0]);
    assert(render_pick_body(bodies, n, 100, 100) == 0);
    assert(render_pick_body(bodies, n, 131, 100) == 1); /* the moon dot under the pointer */
    assert(render_pick_body(bodies, n, 303, 301) == 2); /* between two dots: the planet */
    assert(render_pick_body(bodies, n, 307, 300) == 3); /* right on the moon */
    assert(render_pick_body(bodies, n, 500, 500) == -1);
    assert(render_pick_body(bodies, n, 700, 50) == -1);
    assert(render_pick_body(bodies, n, 306.5f + RENDER_PICK_SLOP_PIXELS + 1, 300) == -1);
}

/* Resolution governor (SPEC A116): sustained slow frames step the HiDPI
 * backing scale down, never below 1; fast devices keep it. */
static void test_resolution_governor_steps_down_only_under_sustained_load(void)
{
    RenderResolutionGovernor g;
    render_resolution_governor_init(&g, 2.0f);
    /* Warm-up (texture uploads, first layout) is ignored. */
    for (int i = 0; i < 60; ++i) render_resolution_governor_update(&g, 0.05f);
    assert(render_resolution_governor_update(&g, 0.016f) == 2.0f);
    /* A fast device stays sharp indefinitely, a brief hitch changes nothing,
     * and stalls (hidden tab, debugger) are ignored. */
    for (int i = 0; i < 3600; ++i) render_resolution_governor_update(&g, 1.0f / 60.0f);
    for (int i = 0; i < 20; ++i) render_resolution_governor_update(&g, 0.04f);
    render_resolution_governor_update(&g, 5.0f);
    assert(render_resolution_governor_update(&g, 1.0f / 60.0f) == 2.0f);
    /* Sustained 30 fps: one step down, then another, never below 1. */
    float scale = 2.0f;
    for (int i = 0; i < 90; ++i) scale = render_resolution_governor_update(&g, 1.0f / 30.0f);
    assert(scale == 1.5f);
    for (int i = 0; i < 1000; ++i) scale = render_resolution_governor_update(&g, 1.0f / 20.0f);
    assert(scale == 1.0f);
    {
        /* A device at 2 fps (0.5 s frames) is slow, not stalled: it steps down. */
        RenderResolutionGovernor slow;
        render_resolution_governor_init(&slow, 2.0f);
        float s2 = 2.0f;
        for (int i = 0; i < 20; ++i) s2 = render_resolution_governor_update(&slow, 0.5f);
        assert(s2 < 2.0f);
    }
    /* It does not climb back (no oscillation). */
    for (int i = 0; i < 3600; ++i) scale = render_resolution_governor_update(&g, 1.0f / 120.0f);
    assert(scale == 1.0f);
}

/* Eclipse casters from true geometry (SPEC A111): a scaled copy of the real
 * configuration around the receiver, so shadows occur only when they really
 * do, at their true size relative to the receiver. */
static void test_eclipse_caster_is_a_scaled_copy_of_the_true_geometry(void)
{
    const Vec3d receiver = {1e12, 0, 0}, sun = {0, 0, 0};
    RenderEclipseCaster c;
    /* A moon 4e8 m sunward of a 7e7 m planet, on the shadow line. */
    Vec3d moon = {1e12 - 4e8, 0, 0};
    assert(render_eclipse_caster(receiver, 7e7, moon, 1.8e6, sun, 6.957e8, 2e-9, &c));
    assert(fabs(c.offset.x - (-4e8 * 2e-9)) < 1e-12 && fabs(c.radius - 1.8e6 * 2e-9) < 1e-15);
    /* Same moon well off the line: no shadow can reach the planet. */
    Vec3d off = {1e12 - 4e8, 3e8, 0};
    assert(!render_eclipse_caster(receiver, 7e7, off, 1.8e6, sun, 6.957e8, 2e-9, &c));
    /* Anti-sunward bodies cast nothing. */
    Vec3d behind = {1e12 + 4e8, 0, 0};
    assert(!render_eclipse_caster(receiver, 7e7, behind, 1.8e6, sun, 6.957e8, 2e-9, &c));
    /* The penumbra widens the reach: just outside the umbra cylinder still counts. */
    Vec3d edge = {1e12 - 4e8, 7e7 + 1.8e6 + 0.5 * 4e8 * 6.957e8 / 1e12, 0};
    assert(render_eclipse_caster(receiver, 7e7, edge, 1.8e6, sun, 6.957e8, 1.0, &c));
}

/* The Milky Way map is a real all-sky image in galactic coordinates
 * (longitude increasing leftward, south galactic pole at the top). Oriented
 * by render_sky_orientation (SPEC A117), each star of the map lies in its true
 * direction: Sirius and Vega land where the map has them. */
static void test_sky_map_puts_stars_in_their_true_directions(void)
{
    RenderOrientation sky = render_sky_orientation();
    assert(fabs(vec3d_length(sky.pole) - 1) < 1e-12 && fabs(vec3d_length(sky.prime_meridian) - 1) < 1e-12);
    assert(fabs(vec3d_dot(sky.pole, sky.prime_meridian)) < 1e-9);
    const struct { double ra, dec, l, b; } stars[] = {
        {101.2872, -16.7161, 227.23, -8.89},  /* Sirius */
        {279.2347, 38.7837, 67.45, 19.24},    /* Vega */
        {95.9880, -52.6957, 261.21, -25.29},  /* Canopus */
    };
    Vec3d z = vec3d_cross(sky.prime_meridian, sky.pole);
    for (size_t k = 0; k < 3; ++k) {
        Vec3d d = orbit_icrf_direction(stars[k].ra, stars[k].dec);
        /* Body-frame coordinates, then the sphere's (u, v) as render_build_sphere lays them out. */
        double x = vec3d_dot(d, sky.prime_meridian), y = vec3d_dot(d, sky.pole), zz = vec3d_dot(d, z);
        double longitude = atan2(-zz, x), latitude = asin(y);
        double u = (longitude + 3.14159265358979323846) / (2 * 3.14159265358979323846);
        double v = 0.5 - latitude / 3.14159265358979323846;
        /* The map: u = 0.5 - l/360 (l wrapped to +-180), v = 0.5 + b/180 (south up). */
        double l = fmod(stars[k].l + 180.0, 360.0) - 180.0;
        double map_u = 0.5 - l / 360.0, map_v = 0.5 + stars[k].b / 180.0;
        assert(fabs(u - map_u) < 0.002 && fabs(v - map_v) < 0.002);
    }
}

/* Off-screen markers (SPEC A119) sit where the direction toward the body
 * leaves an inset rectangle around the view's centre. */
static void test_edge_anchor_follows_the_direction_to_the_body(void)
{
    double x, y;
    render_edge_anchor(10, 0, 600, 400, 30, &x, &y);
    assert(fabs(x - 570) < 1e-9 && fabs(y) < 1e-9);
    render_edge_anchor(0, -5, 600, 400, 30, &x, &y);
    assert(fabs(x) < 1e-9 && fabs(y + 370) < 1e-9);
    /* Diagonal: it meets the nearer (top/bottom) edge first on a wide view. */
    render_edge_anchor(1, 1, 600, 400, 30, &x, &y);
    assert(fabs(y - 370) < 1e-9 && fabs(x - 370) < 1e-9);
    /* Straight behind (no lateral offset): pointed down, never NaN. */
    render_edge_anchor(0, 0, 600, 400, 30, &x, &y);
    assert(fabs(x) < 1e-9 && fabs(y - 370) < 1e-9);
}

/* Off-screen markers slide past page panels floating over the canvas (A119). */
static void test_markers_slide_past_floating_panels(void)
{
    const double dock[4] = {300, 700, 600, 80}; /* bottom dock */
    /* A marker on the bottom edge under the dock moves sideways to the nearer free side. */
    double dx = render_slide_past(400, 740, 80, 20, dock, false, 10, 1270);
    assert(dx < 0 && 400 + dx + 80 <= 300);
    double dx2 = render_slide_past(820, 740, 80, 20, dock, false, 10, 1270);
    assert(dx2 > 0 && 820 + dx2 >= 900);
    /* Clear of the panel: unchanged. */
    assert(render_slide_past(100, 740, 80, 20, dock, false, 10, 1270) == 0);
    /* A right-edge marker under a top-right panel slides down below it. */
    const double inspector[4] = {920, 90, 350, 260};
    double dy = render_slide_past(1180, 150, 90, 20, inspector, true, 10, 790);
    assert(dy != 0 && (150 + dy + 20 <= 90 || 150 + dy >= 350)); /* clear above or below */
}

/* Small-body cloud (SPEC A121): the binary sample decodes, and the position
 * the vertex shader computes (render_belt_position mirrors it) is the same
 * heliocentric conic the atlas uses (catalog_coordinate). */
static void test_belt_sample_decodes_and_matches_the_atlas_conic(void)
{
    FILE *file = fopen("assets/belt/small_bodies.bin", "rb");
    assert(file);
    static unsigned char bytes[2 * 1024 * 1024];
    size_t length = fread(bytes, 1, sizeof(bytes), file);
    fclose(file);
    static RenderBeltBody bodies[RENDER_BELT_CAPACITY];
    size_t count = render_belt_decode(bytes, length, bodies, RENDER_BELT_CAPACITY);
    assert(count > 40000 && count <= RENDER_BELT_CAPACITY);
    size_t trojans = 0, belt = 0;
    for (size_t k = 0; k < count; ++k) {
        assert(bodies[k].a_au > 0.1f && bodies[k].a_au <= 1000.0f && bodies[k].e >= 0 && bodies[k].e < 0.97f);
        trojans += bodies[k].kind == RENDER_BELT_TROJAN;
        belt += bodies[k].kind == RENDER_BELT_MAIN && bodies[k].a_au > 2.1f && bodies[k].a_au < 3.3f;
    }
    assert(trojans > 5000 && belt > 15000);
    /* Corrupt input and malformed records are refused, not half-read. */
    assert(render_belt_decode(bytes, 10, bodies, RENDER_BELT_CAPACITY) == 0);
    assert(render_belt_decode(bytes, length, NULL, RENDER_BELT_CAPACITY) == 0);
    assert(render_belt_decode(bytes, length, bodies, 10) == 0);
    bytes[0] = 'X';
    assert(render_belt_decode(bytes, length, bodies, RENDER_BELT_CAPACITY) == 0);
    {
        unsigned char one[32] = {0};
        memcpy(one, "SOLBELT1", 8);
        one[8] = 1; /* count = 1 */
        float a_ok = 2.5f;
        memcpy(one + 16, &a_ok, sizeof(a_ok));
        one[16 + 14] = RENDER_BELT_MAIN;
        RenderBeltBody out1[1];
        assert(render_belt_decode(one, sizeof(one), out1, 1) == 1);
        /* a <= 0, NaN a, e >= 1 (65535 -> 1.0), invalid kind > MARS_CROSSER. */
        float a_zero = 0.0f, a_nan = NAN;
        memcpy(one + 16, &a_zero, sizeof(a_zero));
        assert(render_belt_decode(one, sizeof(one), out1, 1) == 0);
        memcpy(one + 16, &a_nan, sizeof(a_nan));
        assert(render_belt_decode(one, sizeof(one), out1, 1) == 0);
        memcpy(one + 16, &a_ok, sizeof(a_ok));
        one[16 + 4] = 0xff; one[16 + 5] = 0xff; /* e == 1.0 */
        assert(render_belt_decode(one, sizeof(one), out1, 1) == 0);
        one[16 + 4] = 0; one[16 + 5] = 0;
        one[16 + 14] = (unsigned char)(RENDER_BELT_MARS_CROSSER + 1);
        assert(render_belt_decode(one, sizeof(one), out1, 1) == 0);
    }

    /* 588 Achilles from the atlas, propagated 0 and 3,000 days. */
    const double q = 4.443339755266702, e = 0.148117524873686, inc = 10.31507282705955;
    const double node = 316.5298906019931, peri = 134.3146427558605, tp = 2460072.687722241, epoch = 2461200.5;
    double a = q / (1 - e), n = render_belt_mean_motion(a);
    RenderBeltBody achilles = {(float)a, (float)e, (float)(inc * DEG), (float)(node * DEG), (float)(peri * DEG),
        (float)fmod(n * (epoch - tp), 2 * 3.14159265358979323846), RENDER_BELT_TROJAN};
    for (double days = 0; days <= 3000; days += 1500) {
        Vec3d mine = render_belt_position(&achilles, days);
        for (int c = 0; c < 3; ++c) {
            double expected = catalog_coordinate(q, e, inc, node, peri, tp, epoch + days, c) / 149597870700.0;
            double got = c == 0 ? mine.x : c == 1 ? mine.y : mine.z;
            assert(fabs(got - expected) < 2e-5); /* float elements: ~3,000 km at 5 AU */
        }
        /* Precomputed orbital basis P/Q reproduces render_belt_position. */
        float bp[3], bq[3];
        render_belt_basis(&achilles, bp, bq);
        double m = fmod(achilles.mean_anomaly0 + render_belt_mean_motion(achilles.a_au) * days, 2 * 3.14159265358979323846);
        double E = m + achilles.e * sin(m);
        for (int k = 0; k < 6; ++k) E -= (E - achilles.e * sin(E) - m) / (1.0 - achilles.e * cos(E));
        double ce = cos(E) - achilles.e, se = sin(E);
        assert(fabs((bp[0] * ce + bq[0] * se) - mine.x) < 1e-6);
        assert(fabs((bp[1] * ce + bq[1] * se) - mine.y) < 1e-6);
        assert(fabs((bp[2] * ce + bq[2] * se) - mine.z) < 1e-6);
    }
}

/* Faint ring systems (SPEC A122, A126): the real-scale strip carries each
 * table's integrated opacity; the illustrative strip shows every ring, dense
 * narrow ones far above broad dusty ones, and leaves the gaps empty. */
static void test_ring_strips_follow_the_ring_tables(void)
{
    static unsigned char strip[RENDER_RING_STRIP_WIDTH * 4], wide[RENDER_RING_ILLUSTRATIVE_WIDTH * 4];
    int checked = 0;
    for (size_t s = 0; s < RENDER_RING_SYSTEM_COUNT; ++s) {
        const RenderRingSystem *system = render_ring_system_at(s);
        assert(render_ring_system(system->planet) == system);
        render_ring_strip(system, strip);
        double per_pixel = (system->outer_m - system->inner_m) / RENDER_RING_STRIP_WIDTH, sum = 0, expected = 0;
        for (int x = 0; x < RENDER_RING_STRIP_WIDTH; ++x) sum += strip[x * 4 + 3] / 255.0 * per_pixel;
        for (size_t k = 0; k < system->count; ++k) {
            const RenderRing *r = &system->rings[k];
            assert(r->radius_m - r->width_m / 2 >= system->inner_m - 1 && r->radius_m + r->width_m / 2 <= system->outer_m + 1);
            expected += r->width_m * (1 - exp(-r->optical_depth));
        }
        /* Rings fainter than one 8-bit step (~0.0039) per texel round away;
         * Uranus (~0.0058) must clear this bar and conserve integrated opacity. */
        if (expected / (system->outer_m - system->inner_m) > 0.004) {
            assert(fabs(sum - expected) / expected < 0.03);
            ++checked;
        }
        render_ring_strip_illustrative(system, wide);
        double coarse = (system->outer_m - system->inner_m) / RENDER_RING_ILLUSTRATIVE_WIDTH;
        for (size_t k = 0; k < system->count; ++k) {
            int x = (int)((system->rings[k].radius_m - system->inner_m) / coarse);
            assert(wide[x * 4 + 3] > 0);
        }
    }
    assert(checked > 0);
    assert(render_ring_system(BODY_ID_SATURN) == NULL && render_ring_system(BODY_ID_EARTH) == NULL);
    /* Backlit glow (A127): Jupiter's dust rings glow most, Uranus's least. */
    assert(render_ring_system(BODY_ID_JUPITER)->dust_fraction > render_ring_system(BODY_ID_NEPTUNE)->dust_fraction);
    assert(render_ring_system(BODY_ID_NEPTUNE)->dust_fraction > render_ring_system(BODY_ID_URANUS)->dust_fraction);
    /* Dusty rings only add light; Uranus's dense dark rings still occlude. */
    assert(render_ring_system_adds_light(render_ring_system(BODY_ID_JUPITER)));
    assert(render_ring_system_adds_light(render_ring_system(BODY_ID_NEPTUNE)));
    assert(!render_ring_system_adds_light(render_ring_system(BODY_ID_URANUS)));
    assert(!render_ring_system_adds_light(NULL));
    for (size_t s = 0; s < RENDER_RING_SYSTEM_COUNT; ++s)
        assert(render_ring_system_at(s)->dust_fraction >= 0 && render_ring_system_at(s)->dust_fraction <= 1);
    /* Uranus: epsilon, 20-96 km wide and optically thick, is the densest
     * texel; the gap at 49,200 km is empty; every ring reads as a line. */
    const RenderRingSystem *uranus = render_ring_system(BODY_ID_URANUS);
    render_ring_strip(uranus, strip);
    double step = (uranus->outer_m - uranus->inner_m) / RENDER_RING_STRIP_WIDTH;
    int densest = 0;
    for (int x = 0; x < RENDER_RING_STRIP_WIDTH; ++x) if (strip[x * 4 + 3] > strip[densest * 4 + 3]) densest = x;
    assert(abs(densest - (int)((51149e3 - uranus->inner_m) / step)) <= 3);
    assert(strip[(int)((49200e3 - uranus->inner_m) / step) * 4 + 3] == 0);
    render_ring_strip_illustrative(uranus, wide);
    double coarse = (uranus->outer_m - uranus->inner_m) / RENDER_RING_ILLUSTRATIVE_WIDTH;
    for (size_t k = 0; k < uranus->count; ++k) assert(wide[(int)((uranus->rings[k].radius_m - uranus->inner_m) / coarse) * 4 + 3] >= 150);
    assert(wide[(int)((49200e3 - uranus->inner_m) / coarse) * 4 + 3] == 0);
    /* Jupiter's dusty rings stay ghostly next to Neptune's Adams ring. */
    const RenderRingSystem *jupiter = render_ring_system(BODY_ID_JUPITER), *neptune = render_ring_system(BODY_ID_NEPTUNE);
    render_ring_strip_illustrative(jupiter, wide);
    int main_ring = wide[(int)((125970e3 - jupiter->inner_m) / ((jupiter->outer_m - jupiter->inner_m) / RENDER_RING_ILLUSTRATIVE_WIDTH)) * 4 + 3];
    assert(main_ring > 0 && main_ring < 40);
    render_ring_strip_illustrative(neptune, wide);
    double nstep = (neptune->outer_m - neptune->inner_m) / RENDER_RING_ILLUSTRATIVE_WIDTH;
    assert(wide[(int)((62933e3 - neptune->inner_m) / nstep) * 4 + 3] > 4 * main_ring);
    assert(wide[(int)((47500e3 - neptune->inner_m) / nstep) * 4 + 3] == 0);
}

/* Scale bar (SPEC A123): the longest round distance (1, 2 or 5 x 10^n km, or
 * in AU from 0.1 AU) that fits the target width, with its label. */
static void test_scale_bar_picks_a_round_distance(void)
{
    RenderScaleBar bar;
    /* 1,000 km per pixel, 120 px available: 100,000 km is 100 px. */
    assert(render_scale_bar(1e6, 120, &bar));
    assert(fabs(bar.length_m - 1e8) < 1 && fabs(bar.pixels - 100) < 1e-9);
    assert(strcmp(bar.label, "100 000 km") == 0);
    /* 2 km per pixel: 200 km (100 px). */
    assert(render_scale_bar(2e3, 120, &bar) && strcmp(bar.label, "200 km") == 0);
    /* Planetary distances switch to AU: 1e7 km per pixel x 120 px is 8 AU, so 5 AU (75 px). */
    assert(render_scale_bar(1e10, 120, &bar) && strcmp(bar.label, "5 AU") == 0);
    assert(bar.pixels > 60 && bar.pixels <= 120);
    assert(render_scale_bar(3e9, 120, &bar) && strcmp(bar.label, "2 AU") == 0);
    /* Never wider than asked, and at least half of it. */
    for (double mpp = 1; mpp < 1e13; mpp *= 1.37) {
        assert(render_scale_bar(mpp, 120, &bar));
        assert(bar.pixels <= 120 + 1e-9 && bar.pixels >= 120 * 0.4);
    }
    /* Meter format (< 1 km) and 0.1 AU format. */
    assert(render_scale_bar(5.0, 120, &bar) && strcmp(bar.label, "500 m") == 0);
    assert(render_scale_bar(3e8, 120, &bar) && strcmp(bar.label, "0.2 AU") == 0);
    assert(render_scale_bar(2.5e8, 120, &bar) && strcmp(bar.label, "0.2 AU") == 0);
    assert(render_scale_bar(1.7e8, 180, &bar) && strcmp(bar.label, "0.2 AU") == 0);
    assert(!render_scale_bar(0, 120, &bar) && !render_scale_bar(1e3, 0, &bar));
    assert(!render_scale_bar(1e3, INFINITY, &bar) && !render_scale_bar(1e3, NAN, &bar));
    assert(!render_scale_bar(1e308, 1e10, &bar) && !render_scale_bar(1e3, 120, NULL));
}

/* Constellation lines (SPEC A124): every endpoint is a unit direction in
 * simulation axes, and Orion's figure has Betelgeuse at its true position. */
static void test_constellation_lines_sit_on_their_stars(void)
{
    size_t count = render_constellation_count();
    assert(count == 743);
    Vec3d betelgeuse = orbit_icrf_direction(88.7929, 7.4071);
    double nearest = 1;
    for (size_t k = 0; k < count; ++k) {
        Vec3d a, b;
        assert(render_constellation_segment(k, &a, &b));
        assert(fabs(vec3d_length(a) - 1) < 1e-9 && fabs(vec3d_length(b) - 1) < 1e-9);
        nearest = fmin(nearest, angle_degrees(a, betelgeuse));
    }
    assert(nearest < 0.01);
    Vec3d a, b;
    assert(!render_constellation_segment(count, &a, &b));
}

/* The sky captions (A145) sit at the bottom left, above any page panel
 * whose span they would cross: the desktop dock overlays the canvas. */
static void test_captions_clear_page_panels_they_would_cross(void)
{
    const double dock[2][4] = {{300, 815, 850, 72}, {1076, 91, 352, 278}};
    /* Text from x 16 to 280 misses the dock: it may reach the bottom. */
    assert(render_clear_above(dock, 2, 16, 280, 850) == 850);
    /* Text reaching x 400 crosses it: it must end above the dock's top. */
    assert(render_clear_above(dock, 2, 16, 400, 850) == 815);
    /* A panel entirely above the limit does not lower it. */
    const double high[1][4] = {{0, 0, 400, 100}};
    assert(render_clear_above(high, 1, 16, 400, 850) == 850);
    assert(render_clear_above(NULL, 0, 16, 400, 850) == 850);

    /* Tablet 820x1080: floating bottom dock above screen bottom overlaps the
     * bottom-left scale bar box and must lift it clear above the dock. */
    const double tablet_dock[1][4] = {{16, 990, 788, 72}};
    assert(fabs(render_clear_box_above(tablet_dock, 1, 10, 130, 32, 4, 1068) - 986) < 1e-9);
    assert(fabs(render_clear_box_above(dock, 2, 10, 130, 32, 4, 888) - 888) < 1e-9);
}

/* Trails about a parent show the last 1.5 orbits (A152): a hundred loops of
 * Io drawn over each other are a solid band, not a path. */
static void test_trails_about_a_parent_keep_the_last_orbits(void)
{
    /* Io (1.77 d) sampled every hour for 176 days: 4224 points, keep 1.5
     * orbits (64 hourly samples) plus the live endpoint. */
    size_t first = render_trail_first_point(4224, 3600.0, 1.769 * 86400.0, 1.5);
    assert(4224 - first == (size_t)ceil(1.5 * 1.769 * 24.0) + 1);
    /* A trail shorter than the window is drawn whole. */
    assert(render_trail_first_point(40, 3600.0, 1.769 * 86400.0, 1.5) == 0);
    /* Unbound or unknown: whole. */
    assert(render_trail_first_point(4224, 3600.0, NAN, 1.5) == 0);
    assert(render_trail_first_point(4224, 0.0, 86400.0, 1.5) == 0);
    /* Fewer than 12 samples per orbit draw a polygon, not a path: such a
     * trail gives way to the orbit guide. */
    assert(render_trail_too_coarse(1.769 * 86400.0 / 8.0, 1.769 * 86400.0));
    assert(!render_trail_too_coarse(3600.0, 1.769 * 86400.0));
    assert(!render_trail_too_coarse(3600.0, NAN));
}

static void write_le_u16(unsigned char *p, unsigned v)
{
    p[0] = (unsigned char)(v & 0xffu);
    p[1] = (unsigned char)((v >> 8) & 0xffu);
}

static void write_le_u32(unsigned char *p, unsigned long v)
{
    p[0] = (unsigned char)(v & 0xffu);
    p[1] = (unsigned char)((v >> 8) & 0xffu);
    p[2] = (unsigned char)((v >> 16) & 0xffu);
    p[3] = (unsigned char)((v >> 24) & 0xffu);
}

static void write_le_u24(unsigned char *p, unsigned long v)
{
    p[0] = (unsigned char)(v & 0xffu);
    p[1] = (unsigned char)((v >> 8) & 0xffu);
    p[2] = (unsigned char)((v >> 16) & 0xffu);
}

static void write_le_i24(unsigned char *p, long v)
{
    unsigned long u = (unsigned long)v & 0xfffffful;
    write_le_u24(p, u);
}

static void test_faint_star_binary_format_and_chunking(void)
{
    /* SST2: 24-bit fixed-point RA/Dec (0.077" / 0.039" precision). */
    unsigned char v2[8 + 3 * 10];
    memcpy(v2, "SST2", 4);
    write_le_u32(v2 + 4, 3);
    /* Star 0: RA 0, Dec +90, mag 6.15, B-V 0.0 */
    write_le_u24(v2 + 8, 0);
    write_le_i24(v2 + 11, 8388607);
    write_le_u16(v2 + 14, 615);
    write_le_u16(v2 + 16, 0);
    /* Star 1: RA 90.1234 deg, Dec -12.3456 deg, mag 7.00, B-V +0.65 */
    unsigned long ra1 = (unsigned long)llround(90.1234 / 360.0 * 16777215.0);
    long dec1 = llround(-12.3456 / 90.0 * 8388607.0);
    write_le_u24(v2 + 18, ra1);
    write_le_i24(v2 + 21, dec1);
    write_le_u16(v2 + 24, 700);
    write_le_u16(v2 + 26, 650);
    /* Star 2: RA 180, Dec -90, mag 7.95, B-V -0.25 */
    write_le_u24(v2 + 28, 8388608);
    write_le_i24(v2 + 31, -8388607);
    write_le_u16(v2 + 34, 795);
    write_le_u16(v2 + 36, (unsigned)(unsigned short)(-250));

    size_t count = 0;
    assert(render_faint_stars_header(v2, sizeof(v2), RENDER_FAINT_STAR_CAPACITY, &count) && count == 3);
    assert(!render_faint_stars_header(v2, sizeof(v2) - 1, RENDER_FAINT_STAR_CAPACITY, &count));
    assert(!render_faint_stars_header(v2, sizeof(v2), 2, &count));
    assert(!render_faint_stars_header(NULL, sizeof(v2), RENDER_FAINT_STAR_CAPACITY, &count));

    RenderFaintStar stars[3];
    assert(render_faint_stars_decode(v2, sizeof(v2), NULL, 3) == 0);
    assert(render_faint_stars_decode(v2, sizeof(v2), stars, 3) == 3);
    Vec3d e0 = orbit_icrf_direction(0.0, 90.0);
    Vec3d e1 = orbit_icrf_direction(90.1234, -12.3456);
    Vec3d e2 = orbit_icrf_direction(180.0, -90.0);
    assert(vec3d_dot(stars[0].direction, e0) > 0.999999999);
    /* 24-bit RA/Dec lands within 0.1 arcsec (< 5e-7 rad) of true direction. */
    assert(angle_degrees(stars[1].direction, e1) * 3600.0 < 0.1);
    assert(vec3d_dot(stars[2].direction, e2) > 0.999999999);
    assert(fabsf(stars[0].magnitude - 6.15f) < 1e-4f && stars[0].mag_centi == 615);
    assert(fabsf(stars[1].magnitude - 7.00f) < 1e-4f && fabsf(stars[1].bv - 0.65f) < 1e-4f);
    assert(fabsf(stars[2].magnitude - 7.95f) < 1e-4f && fabsf(stars[2].bv + 0.25f) < 1e-4f);

    /* Reject bad magic, zero count, dec = -8388608, mag <= 600, out-of-range mag/bv, non-monotonic. */
    v2[0] = 'X';
    assert(!render_faint_stars_header(v2, sizeof(v2), RENDER_FAINT_STAR_CAPACITY, &count));
    assert(render_faint_stars_decode(v2, sizeof(v2), stars, 3) == 0);
    v2[0] = 'S';
    write_le_i24(v2 + 11, -8388608);
    assert(render_faint_stars_decode(v2, sizeof(v2), stars, 3) == 0);
    write_le_i24(v2 + 11, 8388607);
    write_le_u16(v2 + 14, 600); /* <= 600 rejected */
    assert(render_faint_stars_decode(v2, sizeof(v2), stars, 3) == 0);
    write_le_u16(v2 + 14, 615);
    write_le_u16(v2 + 24, 610); /* breaks brightest-first order */
    assert(render_faint_stars_decode(v2, sizeof(v2), stars, 3) == 0);
    write_le_u16(v2 + 24, 700);
    write_le_u16(v2 + 34, 850); /* > 8.00 */
    assert(render_faint_stars_decode(v2, sizeof(v2), stars, 3) == 0);
    write_le_u16(v2 + 34, 795);
    write_le_u16(v2 + 36, 5001); /* bv > 5.0 */
    assert(render_faint_stars_decode(v2, sizeof(v2), stars, 3) == 0);
    write_le_u32(v2 + 4, 0);
    assert(!render_faint_stars_header(v2, 8, RENDER_FAINT_STAR_CAPACITY, &count));

    /* Legacy SSTF 16-bit format still decodes and rejects dec = -32768. */
    unsigned char buf[8 + 2 * 8];
    memcpy(buf, "SSTF", 4);
    write_le_u32(buf + 4, 2);
    write_le_u16(buf + 8, 0);
    write_le_u16(buf + 10, 32767);
    write_le_u16(buf + 12, 615);
    write_le_u16(buf + 14, 0);
    write_le_u16(buf + 16, 16384);
    write_le_u16(buf + 18, 0);
    write_le_u16(buf + 20, 700);
    write_le_u16(buf + 22, 650);
    assert(render_faint_stars_decode(buf, sizeof(buf), stars, 2) == 2);
    write_le_u16(buf + 10, 0x8000u); /* -32768 rejected */
    assert(render_faint_stars_decode(buf, sizeof(buf), stars, 2) == 0);

    /* Chunking keeps every mesh <= 16,000 quads (<= 64,000 vertices) and resists overflow. */
    size_t chunks[RENDER_FAINT_STAR_MAX_CHUNKS] = {0};
    assert(render_faint_star_chunks(0, RENDER_FAINT_STAR_CHUNK_CAPACITY, chunks, RENDER_FAINT_STAR_MAX_CHUNKS) == 0);
    assert(render_faint_star_chunks(16000, RENDER_FAINT_STAR_CHUNK_CAPACITY, chunks, RENDER_FAINT_STAR_MAX_CHUNKS) == 1);
    assert(chunks[0] == 16000);
    assert(render_faint_star_chunks(16001, RENDER_FAINT_STAR_CHUNK_CAPACITY, chunks, RENDER_FAINT_STAR_MAX_CHUNKS) == 2);
    assert(chunks[0] == 16000 && chunks[1] == 1);
    assert(render_faint_star_chunks(36367, RENDER_FAINT_STAR_CHUNK_CAPACITY, chunks, RENDER_FAINT_STAR_MAX_CHUNKS) == 3);
    assert(chunks[0] == 16000 && chunks[1] == 16000 && chunks[2] == 4367);
    assert(render_faint_star_chunks(RENDER_FAINT_STAR_CAPACITY + 1, RENDER_FAINT_STAR_CHUNK_CAPACITY, chunks,
        RENDER_FAINT_STAR_MAX_CHUNKS) == 0);
    assert(render_faint_star_chunks(SIZE_MAX, SIZE_MAX / 2, chunks, 4) == 3);

    /* Magnitude slicing across sorted faint stars. */
    const short mags[4] = {605, 650, 725, 800};
    assert(render_faint_star_draw_count(mags, 4, 6.0) == 0);
    assert(render_faint_star_draw_count(mags, 4, 6.49) == 1);
    assert(render_faint_star_draw_count(mags, 4, 7.25) == 3);
    assert(render_faint_star_draw_count(mags, 4, 8.0) == 4);

    /* Verify the pinned SST2 asset on disk. */
    FILE *asset = fopen("assets/sky/stars_faint.bin", "rb");
    assert(asset);
    fseek(asset, 0, SEEK_END);
    long len = ftell(asset);
    fseek(asset, 0, SEEK_SET);
    assert(len > 8);
    unsigned char *raw = malloc((size_t)len);
    assert(raw && fread(raw, 1, (size_t)len, asset) == (size_t)len);
    fclose(asset);
    assert(memcmp(raw, "SST2", 4) == 0);
    assert(render_faint_stars_header(raw, (size_t)len, RENDER_FAINT_STAR_CAPACITY, &count));
    assert(count > 20000 && count <= RENDER_FAINT_STAR_CAPACITY);
    RenderFaintStar *decoded = malloc(count * sizeof(*decoded));
    assert(decoded && render_faint_stars_decode(raw, (size_t)len, decoded, count) == count);
    for (size_t k = 0; k < count; ++k) {
        assert(fabs(vec3d_length(decoded[k].direction) - 1.0) < 1e-6);
        assert(decoded[k].magnitude > 6.0f && decoded[k].magnitude <= 8.0f);
        if (k > 0) assert(decoded[k].mag_centi >= decoded[k - 1].mag_centi);
    }
    free(decoded);
    free(raw);
}

static void test_mesh_16bit_overflow_and_frustum_guards(void)
{
    float dummy_f[16];
    unsigned short dummy_i[16];
    /* 16-bit vertex overflow (> 65535) and NULL guards. */
    assert(!render_build_sphere(260, 260, dummy_f, dummy_f, dummy_f, dummy_i));
    assert(!render_build_sphere(16, 8, NULL, dummy_f, dummy_f, dummy_i));
    assert(!render_build_ring(40000, 1.2f, 2.4f, dummy_f, dummy_f, dummy_f, dummy_i));
    assert(!render_build_ring(16, 1.2f, 2.4f, NULL, dummy_f, dummy_f, dummy_i));

    /* Degenerate frustum inputs must produce finite normals, never NaN. */
    RenderFrustum f0 = render_frustum((Vec3d){0, 0, 0}, (Vec3d){0, 0, 0}, (Vec3d){0, 1, 0}, 45.0, 0.0, 0.05);
    RenderFrustum f1 = render_frustum((Vec3d){0, 0, 0}, (Vec3d){0, 1, 0}, (Vec3d){0, 1, 0}, NAN, INFINITY, -1.0);
    for (int k = 0; k < 4; ++k) {
        assert(isfinite(f0.normal[k].x) && isfinite(f0.normal[k].y) && isfinite(f0.normal[k].z));
        assert(isfinite(f1.normal[k].x) && isfinite(f1.normal[k].y) && isfinite(f1.normal[k].z));
    }
}

static void test_sun_corona_glare_size_and_icy_sheen(void)
{
    assert(render_sun_corona_intensity(0.0) == 1.0f);
    assert(render_sun_corona_intensity(1.0 / 2.2) == 1.0f);
    assert(render_sun_corona_intensity(1.0) == 0.0f && render_sun_corona_intensity(1.5) == 0.0f);
    assert(render_sun_corona_intensity(NAN) == 0.0f);
    float prev = 1.0f;
    for (double r = 0.45; r <= 1.0; r += 0.05) {
        float c = render_sun_corona_intensity(r);
        assert(c >= 0.0f && c <= prev + 1e-6f);
        prev = c;
    }
    assert(render_sun_corona_intensity(0.55) > 0.45f && render_sun_corona_intensity(1.5 / 2.2) > 0.14f);
    assert(render_sun_corona_intensity(0.85) > 0.0f);

    /* Orbit mode keeps original floor; From Earth lifts wide-field solar presence
     * while returning to 7 * R_sun in zoomed telescope fields. */
    double sun_r = 0.0465, ref = 10.0;
    float orbit_sz = render_sun_glare_size(sun_r, ref, 45.0, false);
    float sky_wide = render_sun_glare_size(sun_r, ref, 40.0, true);
    float sky_wider = render_sun_glare_size(sun_r, ref, 70.0, true);
    float sky_zoom = render_sun_glare_size(sun_r, ref, 1.0, true);
    assert(fabsf(orbit_sz - 0.5f) < 1e-5f);
    assert(sky_wide > orbit_sz * 1.5f && sky_wider > sky_wide);
    assert(fabsf(sky_zoom - (float)(sun_r * 7.0)) < 1e-5f);

    /* Icy sheen applies ONLY to Europa and Enceladus. */
    assert(render_icy_sheen_for_body(BODY_ID_EUROPA) > 0.0f);
    assert(render_icy_sheen_for_body(BODY_ID_ENCELADUS) >= render_icy_sheen_for_body(BODY_ID_EUROPA));
    const BodyId matte[] = {BODY_ID_SUN, BODY_ID_EARTH, BODY_ID_MOON, BODY_ID_MARS, BODY_ID_VESTA,
        BODY_ID_JUPITER, BODY_ID_IO, BODY_ID_GANYMEDE, BODY_ID_CALLISTO, BODY_ID_SATURN,
        BODY_ID_TITAN, (BodyId)603, (BodyId)604, (BodyId)605, BODY_ID_TRITON, BODY_ID_PLUTO, BODY_ID_NONE};
    for (size_t i = 0; i < sizeof(matte) / sizeof(matte[0]); ++i)
        assert(render_icy_sheen_for_body(matte[i]) == 0.0f);
}

static void test_frustum_culls_oriented_ellipse_conservatively(void)
{
    RenderFrustum f = render_frustum((Vec3d){0, 0, 0}, (Vec3d){0, 0, -1}, (Vec3d){0, 1, 0}, 45.0, 1.0, 0.05);

    /* 1. Camera sits inside the parent-centered bounding sphere (0.15 < 1.8),
     * yet the inclined ellipse lies entirely behind the camera (z = +0.15). */
    assert(render_frustum_culls_ellipse(&f, (Vec3d){0, 0, 0.15}, (Vec3d){1, 0, 0}, (Vec3d){0, 1, 0},
        1.8, 1.7, 0.2, 1.0, 0.0));

    /* 2. Ellipse off to the right in view space: culled until clearance pushes
     * its bounding box into the frustum. */
    assert(render_frustum_culls_ellipse(&f, (Vec3d){2.5, 0, -2.0}, (Vec3d){1, 0, 0}, (Vec3d){0, 0, -1},
        0.5, 0.5, 0.0, 1.0, 0.0));
    assert(!render_frustum_culls_ellipse(&f, (Vec3d){2.5, 0, -2.0}, (Vec3d){1, 0, 0}, (Vec3d){0, 0, -1},
        0.5, 0.5, 0.0, 1.0, 1.5));

    /* 3. Horizontal orbit encircling the camera and crossing the forward view
     * cannot be culled. */
    assert(!render_frustum_culls_ellipse(&f, (Vec3d){0, 0, 0.15}, (Vec3d){1, 0, 0}, (Vec3d){0, 0, -1},
        1.8, 1.7, 0.1, 1.0, 0.15));

    /* 3b. Steeply tilted ellipse passing behind camera on the view axis (y + z
     * = 0.07 when camera is at (0, 0, 0) looking -Z with 45 deg FOV): its
     * plane misses the entire forward pyramid even though corners straddle. */
    assert(render_frustum_culls_ellipse(&f, (Vec3d){0, 0, 0.07},
        (Vec3d){0.0, 0.7071067811865475, -0.7071067811865475}, (Vec3d){1, 0, 0},
        1.8, 1.8, 0.0, 1.0, 0.25));

    /* 4. Exhaustive zero-false-cull check across tilts, eccentricities,
     * spreads and clearances: if culled, every sampled point must lie outside. */
    const double pi = 3.14159265358979323846;
    for (int c = 0; c < 36; ++c) {
        double yaw = c * 0.41, tilt = 0.25 + (c % 5) * 0.3;
        Vec3d focus = {1.5 * cos(yaw), 0.7 * sin(c * 0.7), -1.2 + 2.2 * sin(yaw)};
        Vec3d p = {cos(tilt), sin(tilt), 0.0};
        Vec3d q = {0.0, 0.0, -1.0};
        double a = 0.6 + (c % 4) * 0.35, e = 0.05 + (c % 6) * 0.12;
        double b = a * sqrt(1.0 - e * e);
        double spread = (c % 3 == 0) ? 2.5 : 1.0, pad = 0.08 * (c % 4);
        if (render_frustum_culls_ellipse(&f, focus, p, q, a, b, e, spread, pad)) {
            for (int k = 0; k < 64; ++k) {
                double E = 2.0 * pi * (double)k / 64.0;
                Vec3d rel_true = vec3d_add(vec3d_scale(p, a * (cos(E) - e)), vec3d_scale(q, b * sin(E)));
                double len = vec3d_length(rel_true);
                Vec3d pt = vec3d_add(focus, vec3d_scale(rel_true, len > 0.0 ? (len * spread + pad) / len : spread));
                assert(render_frustum_outcode(&f, pt) != 0);
            }
        }
    }

    /* 5. Belt mesh bounds registry. */
    float max_apo = 0.0f, max_a = 0.0f;
    assert(!render_belt_get_mesh_bounds(1u, NULL, &max_apo, &max_a));
    int dummy_key = 0;
    render_belt_set_mesh_bounds(0u, &dummy_key, 4.25f, 3.5f);
    assert(render_belt_get_mesh_bounds(0u, &dummy_key, &max_apo, &max_a));
    assert(fabsf(max_apo - 4.25f) < 1e-6f && fabsf(max_a - 3.5f) < 1e-6f);
    render_belt_clear_mesh_bounds(0u, &dummy_key);
    assert(!render_belt_get_mesh_bounds(0u, &dummy_key, &max_apo, &max_a));
}

int main(void)
{
    test_frustum_culls_oriented_ellipse_conservatively();
    test_faint_star_binary_format_and_chunking();
    test_mesh_16bit_overflow_and_frustum_guards();
    test_sun_corona_glare_size_and_icy_sheen();
    test_trails_about_a_parent_keep_the_last_orbits();
    test_captions_clear_page_panels_they_would_cross();
    test_texture_inventory_matches_assets();
    test_atmospheres_only_where_bodies_have_air();
    test_orientation_vectors_are_orthonormal();
    test_spin_axes_reproduce_known_obliquities();
    test_venus_and_uranus_spin_backwards();
    test_greenwich_points_at_its_j2000_sidereal_angle();
    test_trail_and_grid_fades();
    test_grid_levels_cross_fade_by_decade();
    test_projected_radius_follows_pinhole_camera();
    test_labels_name_planets_and_zoomed_in_moons();
    test_declutter_keeps_the_most_important_labels();
    test_declutter_avoids_panels_and_other_discs();
    test_trail_detail_follows_screen_extent();
    test_frustum_outcodes_skip_only_invisible_segments();
    test_small_wire_markers_become_dots();
    test_trail_segments_stop_at_the_body_surface();
    test_chord_clip_splits_segments_piercing_a_sphere();
    test_own_path_fades_over_its_disc();
    test_star_catalogue_and_looks();
    test_planetshine_orders_sources_physically();
    test_edge_on_orbits_dim();
    test_sun_glare_fades_once_the_disc_is_resolved();
    test_sphere_matches_simulation_handedness_and_map_layout();
    test_ring_annulus_spans_requested_radii();
    test_orbit_guide_reproduces_the_conic_through_the_state();
    test_orbit_guide_skips_open_or_degenerate_orbits();
    test_orbit_guide_detail_follows_screen_size();
    test_markers_find_small_planets_and_frame_the_selection();
    test_eclipse_fraction_covers_umbra_penumbra_and_annulus();
    test_pick_prefers_the_body_under_the_pointer();
    test_resolution_governor_steps_down_only_under_sustained_load();
    test_eclipse_caster_is_a_scaled_copy_of_the_true_geometry();
    test_sky_map_puts_stars_in_their_true_directions();
    test_edge_anchor_follows_the_direction_to_the_body();
    test_markers_slide_past_floating_panels();
    test_belt_sample_decodes_and_matches_the_atlas_conic();
    test_ring_strips_follow_the_ring_tables();
    test_scale_bar_picks_a_round_distance();
    test_constellation_lines_sit_on_their_stars();
    puts("test_scene_style passed");
    return 0;
}
