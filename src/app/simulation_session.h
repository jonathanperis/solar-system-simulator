#ifndef SOLAR_SIMULATION_SESSION_H
#define SOLAR_SIMULATION_SESSION_H

#include "simulation_step.h"
#include "../sim/experiment.h"
#include "../sim/lessons.h"
#include "../sim/diagnostics.h"

#define SOLAR_SPEED_PRESET_COUNT 5
#define SOLAR_APP_MAX_STEPS_PER_UPDATE 2048

typedef struct SimulationSession {
    SolarSystem system;
    SolarSystem initial_system;
    char imported_names[SOLAR_EXPERIMENT_CAPACITY][SOLAR_EXPERIMENT_NAME_BYTES];
    bool catalog_experiment;
    LessonPreset lesson;
    double velocity_factor;
    double initial_energy_j;
    double energy_scale_j;
    bool background;
    bool discard_resumed_frame;
    BodyTrails trails;
    SimulationClock clock;
    bool paused;
    int speed_preset;
    size_t selected_body_index;
    double achieved_time_scale;
    double rate_real_seconds;
    double rate_sim_seconds;
    /* Run until (A133): a target elapsed time to play to and pause at, or
     * negative for none. */
    double run_until_seconds;
    /* The speed preset a run found (A153), restored when it arrives, is
     * paused or reset; -1 when no run holds one. */
    int run_return_speed;
} SimulationSession;

typedef struct BodyInspection {
    const char *name;
    const char *parent_name;
    bool has_parent;
    double distance_m;
    double speed_mps;
    double mass_kg;
    double radius_m;
    double acceleration_mps2;
    double specific_energy_jpkg;
    /* Two-body period around the parent from the specific energy (Kepler's
     * third law with a = -mu / 2E), seconds; NAN when unbound or parentless. */
    double orbital_period_s;
    /* Distance from Earth's centre (A136), metres; NAN for Earth itself or a
     * scene without Earth. Light crosses it in earth_distance_m / c. */
    double earth_distance_m;
    /* Seen from Earth's centre (A145): the disc's apparent diameter,
     * 2 asin(R / d) in arcseconds (NAN for Earth, an unknown radius or no
     * Earth), and the elongation, the Sun-Earth-body angle in degrees that
     * decides whether it is in a night sky (NAN for Earth, the star, or a
     * scene without either). */
    double angular_diameter_arcsec;
    double elongation_deg;
    /* Fraction of the disc seen lit from Earth (A146): (1 + cos i) / 2,
     * with i the Sun-body-Earth phase angle; NAN where elongation is. */
    double illuminated_fraction;
    Vec3d relative_position_m;
    Vec3d relative_velocity_mps;
    Vec3d relative_acceleration_mps2;
    PhysicalQuality mass_quality;
    PhysicalQuality radius_quality;
} BodyInspection;

SimulationSession simulation_session_create(void);
bool simulation_session_start_lesson(SimulationSession *session, LessonPreset lesson, double velocity_factor,
    PhysicsIntegrator integrator, double step_seconds);
bool lesson_configuration_valid(LessonPreset lesson, double velocity_factor, PhysicsIntegrator integrator,
    double step_seconds, CollisionMode collision_mode);
bool simulation_session_start_configured_lesson(SimulationSession *session, LessonPreset lesson, double velocity_factor,
    PhysicsIntegrator integrator, double step_seconds, CollisionMode collision_mode);
void simulation_session_advance_tick(SimulationSession *session, bool record_history);
void simulation_session_set_background(SimulationSession *session, bool hidden);
double simulation_session_energy_change(const SimulationSession *session, const PhysicsDiagnostics *diagnostics);
bool simulation_session_start_experiment(SimulationSession *session, const char *text);
void simulation_session_demo(SimulationSession *session);
void simulation_session_destroy(SimulationSession *session);
void simulation_session_reset(SimulationSession *session);
void simulation_session_update(SimulationSession *session, double real_seconds);
void simulation_session_single_step(SimulationSession *session);
/* Pause or resume playback; pausing immediately cancels any active run-until
 * target and restores its saved speed preset so UI readouts stay coherent. */
void simulation_session_set_paused(SimulationSession *session, bool paused);
void simulation_session_set_speed(SimulationSession *session, int preset);
/* Play at the fastest preset to `target_seconds` of elapsed time and pause
 * within one tick of it (A133). Never skips time or enlarges a step: it is
 * ordinary playback that stops on time. A target behind the clock pauses at
 * once; pausing or resetting cancels the run. */
void simulation_session_run_until(SimulationSession *session, double target_seconds);
void simulation_session_select_body(SimulationSession *session, int index);
int simulation_session_find_body(const SimulationSession *session, const char *query, size_t start);
double simulation_session_time_scale(const SimulationSession *session);
/* False once any position or velocity is NaN or infinite: the integration
 * has broken down and no later state is physically meaningful. */
bool simulation_session_state_is_finite(const SimulationSession *session);
/* Physical inspection of the selected body. */
/* Catalog experiments and epoch presets run on the 2026-06-09 calendar. */
bool simulation_session_is_dated(const SimulationSession *session);
BodyInspection simulation_session_inspect(const SimulationSession *session);
/* The same parent-relative SI measurements for any body index, independent of
 * the inspector selection (comparisons measure their lesson subject). */
BodyInspection simulation_session_inspect_body(const SimulationSession *session, size_t index);

#endif
