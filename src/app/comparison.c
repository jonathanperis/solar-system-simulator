#include "comparison.h"
#include "csv_export.h"
#include <math.h>
#include <string.h>

const char *comparison_field_name(LabField field)
{
    static const char *const names[] = {"radius_m", "speed_mps", "energy_change", "total_energy_j", "phase_error_deg",
        "reference_error_m", "specific_energy_jpkg", "linear_momentum_kg_mps", "angular_momentum_kg_m2ps",
        "resonant_angle_deg", "minimum_distance_m", "collision_count", "kinetic_loss_j", "body_count",
        "x_m", "y_m", "z_m", "subject_present", "ticks", "contact_sphere_crossed"};
    _Static_assert(sizeof(names) / sizeof(names[0]) == LAB_FIELD_COUNT,
        "comparison field names must match LabField");
    return field >= 0 && field < LAB_FIELD_COUNT ? names[field] : "";
}

int comparison_subject_index(const ComparisonRun *run, size_t side)
{
    if (side > 1) return -1;
    const SolarSystem *system = &run->runs[side].system;
    for (size_t i = 0; i < system->body_count; ++i) if (system->bodies[i].id == run->subject_id) return (int)i;
    return -1;
}

static Vec3d relative_position(const SolarSystem *system, size_t index)
{
    int parent = solar_system_parent_index(system, index);
    return parent < 0 ? system->bodies[index].position_m : vec3d_sub(system->bodies[index].position_m, system->bodies[parent].position_m);
}

static void measure(ComparisonRun *run, size_t side)
{
    SimulationSession *session = &run->runs[side];
    const SolarSystem *system = &session->system;
    double *values = run->latest.run[side];
    for (size_t i = 0; i < LAB_FIELD_COUNT; ++i) values[i] = NAN;
    PhysicsDiagnostics d = physics_diagnostics(system);
    values[LAB_ENERGY_CHANGE] = simulation_session_energy_change(session, &d);
    values[LAB_TOTAL_ENERGY_J] = d.total_energy_j;
    values[LAB_LINEAR_MOMENTUM] = vec3d_length(d.momentum_kg_mps);
    values[LAB_ANGULAR_MOMENTUM] = vec3d_length(d.angular_momentum_kg_m2ps);
    values[LAB_RESONANT_ANGLE_DEG] = lesson_resonant_angle_degrees(system);
    values[LAB_COLLISION_COUNT] = (double)session->clock.collision_count;
    values[LAB_KINETIC_LOSS_J] = session->clock.dissipated_energy_j;
    values[LAB_BODY_COUNT] = (double)system->body_count;
    values[LAB_TICKS] = (double)session->clock.ticks;
    values[LAB_MIN_DISTANCE_M] = run->minimum_distance[side];
    values[LAB_CONTACT_SPHERE_CROSSED] = session->clock.contact_tick != 0;
    int index = comparison_subject_index(run, side);
    values[LAB_SUBJECT_PRESENT] = index >= 0;
    if (index < 0) return;
    Vec3d position = relative_position(system, (size_t)index);
    /* Measure the subject found by ID, never the inspector selection: a merge
     * renumbers bodies, and a viewer may select another body at any time. */
    BodyInspection body = simulation_session_inspect_body(session, (size_t)index);
    values[LAB_X_M] = position.x; values[LAB_Y_M] = position.y; values[LAB_Z_M] = position.z;
    values[LAB_RADIUS_M] = vec3d_length(position);
    values[LAB_SPEED_MPS] = body.has_parent ? body.speed_mps : vec3d_length(system->bodies[index].velocity_mps);
    values[LAB_SPECIFIC_ENERGY_JPKG] = body.has_parent ? body.specific_energy_jpkg : NAN;
    Vec3d expected;
    /* Once a step's straight-line drift has crossed a contact sphere the run
     * may have passed through the parent (or a coarse step merely cut across
     * the curved arc). Either way an error against the analytical orbit is no
     * longer trustworthy, so it is withheld conservatively.
     * Otherwise evaluate the reference at this side's own clock (ticks * dt),
     * the instant its state actually describes; it equals the published
     * checkpoint time up to the alignment tolerance of lab_ticks_for. */
    /* Non-Keplerian runs (1PN Schwarzschild) have no closed-form two-body
     * Kepler reference, so withhold reference/phase errors just like contact
     * crossings do. */
    if (!session->clock.contact_tick && !session->clock.relativistic_1pn
        && lesson_reference_position(&session->initial_system, lesson_subject_index(run->config.lesson), system->elapsed_seconds, &expected)) {
        values[LAB_REFERENCE_ERROR_M] = vec3d_length(vec3d_sub(position, expected));
        values[LAB_PHASE_ERROR_DEG] = atan2(vec3d_length(vec3d_cross(position, expected)), vec3d_dot(position, expected)) * 180 / acos(-1.0);
        run->maximum_phase_error[side] = fmax(run->maximum_phase_error[side], values[LAB_PHASE_ERROR_DEG]);
    }
    /* A pre-contact maximum must not later read as "budget met". */
    if (session->clock.contact_tick) run->maximum_phase_error[side] = NAN;
}

static void record_checkpoint(ComparisonRun *run)
{
    run->observed[0] = run->runs[0].system;
    run->observed[1] = run->runs[1].system;
    run->latest.time_seconds = (double)run->sample_index * run->config.sample_seconds;
    measure(run, 0); measure(run, 1);
    run->latest.position_difference_m = NAN;
    if (run->latest.run[0][LAB_SUBJECT_PRESENT] != 0.0 && run->latest.run[1][LAB_SUBJECT_PRESENT] != 0.0) {
        double *a = run->latest.run[0], *b = run->latest.run[1];
        run->latest.position_difference_m = vec3d_length((Vec3d){a[LAB_X_M]-b[LAB_X_M], a[LAB_Y_M]-b[LAB_Y_M], a[LAB_Z_M]-b[LAB_Z_M]});
    }
    if (run->sample_index % run->stride == 0) {
        run->points[run->stored_count++] = run->latest;
        if (run->stored_count == SOLAR_COMPARISON_MAX_POINTS) {
            size_t count = 0;
            for (size_t i = 0; i < run->stored_count; i += 2) run->points[count++] = run->points[i];
            run->stored_count = count;
            run->stride *= 2;
        }
    }
}

void comparison_destroy(ComparisonRun *run)
{
    if (run->initialized) for (size_t side = 0; side < 2; ++side) simulation_session_destroy(&run->runs[side]);
    memset(run, 0, sizeof(*run));
}

bool comparison_start(ComparisonRun *run, const LabConfiguration *config)
{
    if (!lab_configuration_valid(config)) return false;
    /* Copy first: callers may restart using run->config itself. */
    LabConfiguration next = *config;
    comparison_destroy(run);
    run->config = next;
    run->initialized = run->configured = true;
    run->stride = 1;
    run->maximum_phase_error[0] = NAN;
    run->maximum_phase_error[1] = NAN;
    lab_ticks_for(next.duration_seconds, next.sample_seconds, &run->total_samples);
    for (size_t side = 0; side < 2; ++side) {
        run->runs[side] = simulation_session_create();
        /* Lessons may reject configurations that pass descriptor validation
         * (for example a trajectory through the parent). Fail closed and leave
         * the run unconfigured rather than comparing the default scene. */
        if (!simulation_session_start_configured_lesson(&run->runs[side], next.lesson, next.velocity_factor,
            next.integrator[side], next.step_seconds[side], next.collision[side])) {
            /* A not-yet-created side is still zeroed, which destroy accepts. */
            comparison_destroy(run);
            return false;
        }
        lab_ticks_for(next.sample_seconds, next.step_seconds[side], &run->ticks_per_sample[side]);
        size_t index = lesson_subject_index(next.lesson);
        run->subject_id = run->runs[side].system.bodies[index].id;
        run->minimum_distance[side] = vec3d_length(relative_position(&run->runs[side].system, index));
    }
    record_checkpoint(run);
    return true;
}

size_t comparison_advance(ComparisonRun *run, size_t max_steps)
{
    if (!run->configured || run->complete || run->failed) return 0;
    size_t steps = 0;
    /* Neither plotting nor frame duration changes the physics sequence. Partial
     * work stays private until both integrators reach the next shared checkpoint. */
    while (steps < max_steps && !run->complete) {
        bool reached = true;
        for (size_t side = 0; side < 2; ++side) {
            uint64_t target = (run->sample_index + 1) * run->ticks_per_sample[side];
            SimulationSession *session = &run->runs[side];
            if (session->clock.ticks < target && steps < max_steps) {
                uint64_t need = target - session->clock.ticks;
                uint64_t avail = (uint64_t)(max_steps - steps);
                uint64_t chunk = avail < need ? avail : need;
                if (session->clock.collision_mode == COLLISION_NONE) {
                    int sub = comparison_subject_index(run, side);
                    int par = sub >= 0 ? solar_system_parent_index(&session->system, (size_t)sub) : -1;
                    PhysicsBatchTrack track = {
                        .subject_orig = sub,
                        .parent_orig = par,
                        .min_dist_sq = INFINITY,
                        .monitor_contact = session->clock.monitor_contact,
                        .contact_tick = session->clock.contact_tick,
                    };
                    simulation_clock_advance_ticks_tracked(&session->system, NULL, &session->clock, chunk, &track);
                    if (session->selected_body_index >= session->system.body_count) session->selected_body_index = 0;
                    if (sub >= 0 && isfinite(track.min_dist_sq)) {
                        run->minimum_distance[side] = fmin(run->minimum_distance[side], sqrt(track.min_dist_sq));
                    }
                    steps += (size_t)chunk;
                } else {
                    for (uint64_t s = 0; s < chunk; ++s) {
                        simulation_session_advance_tick(session, false);
                        ++steps;
                        int index = comparison_subject_index(run, side);
                        if (index >= 0) {
                            run->minimum_distance[side] = fmin(run->minimum_distance[side],
                                vec3d_length(relative_position(&session->system, (size_t)index)));
                        }
                    }
                }
            }
            if (session->clock.ticks != target) reached = false;
        }
        if (!reached) break;
        for (size_t side = 0; side < 2; ++side)
            if (!simulation_session_state_is_finite(&run->runs[side])) run->failed = true;
        if (run->failed) break;
        ++run->sample_index;
        record_checkpoint(run);
        run->complete = run->sample_index == run->total_samples;
        /* Return on a checkpoint so headless callers can stream every sample. */
        break;
    }
    return steps;
}

size_t comparison_point_count(const ComparisonRun *run)
{
    if (!run->configured || run->stored_count == 0) return 0;
    return run->stored_count + (run->points[run->stored_count - 1].time_seconds < run->latest.time_seconds ? 1 : 0);
}

const ComparisonPoint *comparison_point_at(const ComparisonRun *run, size_t index)
{
    if (index >= comparison_point_count(run)) return NULL;
    return index < run->stored_count ? &run->points[index] : &run->latest;
}

bool comparison_csv_begin(FILE *stream, const ComparisonRun *run, bool retained_history)
{
    char definition[SOLAR_LAB_CONFIG_BYTES];
    /* Never print an unformatted (uninitialized) buffer as provenance. */
    if (!lab_configuration_format(&run->config, definition, sizeof(definition))) return false;
    fprintf(stream, "# solar-comparison-v1\n# revision: %s\n# configuration: %s# samples: %s\n",
        solar_build_revision(), definition, retained_history ? "bounded uniformly coarsened history plus live endpoint" : "every configured checkpoint");
    fputs("time_s,position_difference_m", stream);
    for (size_t side = 0; side < 2; ++side) for (int field = 0; field < LAB_FIELD_COUNT; ++field)
        fprintf(stream, ",%s_%c", comparison_field_name((LabField)field), side == 0 ? 'a' : 'b');
    fputc('\n', stream);
    return !ferror(stream);
}

bool comparison_csv_sample(FILE *stream, const ComparisonPoint *point)
{
    fprintf(stream, "%.17g,", point->time_seconds);
    if (isfinite(point->position_difference_m)) fprintf(stream, "%.17g", point->position_difference_m);
    for (size_t side = 0; side < 2; ++side) for (size_t field = 0; field < LAB_FIELD_COUNT; ++field) {
        fputc(',', stream);
        if (isfinite(point->run[side][field])) fprintf(stream, "%.17g", point->run[side][field]);
    }
    fputc('\n', stream);
    return !ferror(stream);
}
