/* Headless throughput probe for the actual fixed-step scene and trail policy.
 * Compile natively or with Emscripten/Node; browser rendering is measured in UI. */
#if !defined(_POSIX_C_SOURCE) && !defined(_WIN32)
#define _POSIX_C_SOURCE 200809L
#endif

#include <stdio.h>
#include <string.h>
#include <time.h>

#include "app/body_trails.h"
#include "app/input_file.h"
#include "app/simulation_step.h"
#include "sim/constants.h"
#include "sim/experiment.h"
#include "sim/lessons.h"

static bool read_monotonic_time(struct timespec *out)
{
#if defined(CLOCK_MONOTONIC)
    return clock_gettime(CLOCK_MONOTONIC, out) == 0;
#else
    return timespec_get(out, TIME_UTC) == TIME_UTC;
#endif
}

/* Usage: benchmark_simulation [EXPERIMENT_FILE | --scene NAME] */
int main(int argc, char **argv)
{
    SolarSystem system = solar_system_create_current();
    char names[SOLAR_EXPERIMENT_CAPACITY][SOLAR_EXPERIMENT_NAME_BYTES];
    if (argc == 3 && strcmp(argv[1], "--scene") == 0) {
        LessonPreset scene = LESSON_COUNT;
        for (int i = 0; i < LESSON_COUNT; ++i) {
            if (strcmp(argv[2], lesson_name((LessonPreset)i)) == 0) scene = (LessonPreset)i;
        }
        if (scene == LESSON_COUNT || !lesson_is_scene(scene) || !lesson_create(scene, 1.0, &system)) {
            fprintf(stderr, "Unknown scene: %s\n", argv[2]);
            return 1;
        }
    } else if (argc == 2 && argv[1][0] != '-') {
        char input[SOLAR_EXPERIMENT_TEXT_BYTES];
        if (!solar_read_text_file(argv[1], input, sizeof(input)) || !experiment_parse(input, &system, names)) {
            fprintf(stderr, "Failed to read or parse experiment: %s\n", argv[1]);
            return 1;
        }
    } else if (argc != 1) {
        fprintf(stderr, "Usage: %s [EXPERIMENT_FILE | --scene NAME]\n", argv[0]);
        return 2;
    }

    BodyTrails trails = body_trails_create();
    body_trails_record_system(&trails, &system);
    struct timespec start = {0}, stop = {0};
    bool timed_start = read_monotonic_time(&start);
    SimulationClock clock = {0};
    solar_app_step_system_with_trails(&system, &trails, &clock, 15.0 * SOLAR_DAY_SECONDS, 86400);
    bool timed_stop = read_monotonic_time(&stop);
    double real_seconds = timed_start && timed_stop
        ? (double)(stop.tv_sec - start.tv_sec) + (double)(stop.tv_nsec - start.tv_nsec) / 1e9
        : 0.0;
    if (real_seconds > 0.0) {
        printf("%zu bodies, %.0f simulated seconds in %.6f wall seconds: %.3f days/second\n",
            system.body_count, system.elapsed_seconds, real_seconds,
            system.elapsed_seconds / SOLAR_DAY_SECONDS / real_seconds);
    } else {
        printf("%zu bodies, %.0f simulated seconds (elapsed time below clock resolution)\n",
            system.body_count, system.elapsed_seconds);
    }
    body_trails_destroy(&trails);
    return 0;
}
