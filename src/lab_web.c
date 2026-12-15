/* The comparison page uses this graphics-free C module. Its clock, references,
 * collisions and measurements are identical to the native headless runner. */
#include <emscripten/emscripten.h>
#include <math.h>
#include <stdlib.h>
#include <string.h>
#include "app/comparison.h"
#include "app/csv_export.h"

#define SOLAR_LAB_WEB_MAX_BUDGET 1048576

static ComparisonRun lab;
static char normalized[SOLAR_LAB_CONFIG_BYTES];
static char *csv;
static uint64_t lab_generation;

typedef struct LabForceCache {
    bool valid;
    uint64_t generation;
    uint64_t sample_index;
    size_t count;
    ForceContribution rows[SOLAR_SYSTEM_BODY_CAPACITY];
} LabForceCache;

static LabForceCache force_cache[2];

EMSCRIPTEN_KEEPALIVE const char *lab_revision(void);
EMSCRIPTEN_KEEPALIVE const char *lab_field_name(int field);
EMSCRIPTEN_KEEPALIVE int lab_field_count(void);
EMSCRIPTEN_KEEPALIVE const char *lab_normalize(const char *text);
EMSCRIPTEN_KEEPALIVE int lab_start(const char *text);
EMSCRIPTEN_KEEPALIVE int lab_advance(int budget, int one_checkpoint);
EMSCRIPTEN_KEEPALIVE double lab_status(int field);
EMSCRIPTEN_KEEPALIVE double lab_minimum_velocity_factor(const char *scene);
EMSCRIPTEN_KEEPALIVE int lab_point_count(void);
EMSCRIPTEN_KEEPALIVE double lab_point(int index, int side, int field);
EMSCRIPTEN_KEEPALIVE const char *lab_subject(void);
EMSCRIPTEN_KEEPALIVE int lab_force_count(int side);
EMSCRIPTEN_KEEPALIVE const char *lab_force_name(int side, int index);
EMSCRIPTEN_KEEPALIVE double lab_force(int side, int index, int field);
EMSCRIPTEN_KEEPALIVE const char *lab_export_csv(void);

EMSCRIPTEN_KEEPALIVE const char *lab_revision(void) { return solar_build_revision(); }
EMSCRIPTEN_KEEPALIVE const char *lab_field_name(int field) { return comparison_field_name((LabField)field); }
EMSCRIPTEN_KEEPALIVE int lab_field_count(void) { return LAB_FIELD_COUNT; }

EMSCRIPTEN_KEEPALIVE const char *lab_normalize(const char *text)
{
    LabConfiguration config;
    return lab_configuration_parse(text, &config) && lab_configuration_format(&config, normalized, sizeof(normalized)) ? normalized : NULL;
}

EMSCRIPTEN_KEEPALIVE int lab_start(const char *text)
{
    /* Release any multi-MB CSV retained from a previous export before starting. */
    free(csv);
    csv = NULL;
    force_cache[0].valid = force_cache[1].valid = false;
    LabConfiguration config;
    if (!lab_configuration_parse(text, &config) || !comparison_start(&lab, &config)) return 0;
    ++lab_generation;
    return 1;
}

/* Returns 2 when complete, 1 while work remains, -1 after non-finite state,
 * and 0 when no comparison is configured: a caller must stop on 0 rather than
 * loop forever waiting for progress that cannot happen.
 * Allow up to SOLAR_LAB_WEB_MAX_BUDGET ticks per call so time-sliced browser
 * frames can drive lightweight lessons without artificial RAF throttling while
 * still bounding arbitrary caller budgets. */
EMSCRIPTEN_KEEPALIVE int lab_advance(int budget, int one_checkpoint)
{
    if (!lab.configured) return 0;
    size_t remaining = budget <= 0 ? 0
        : budget > SOLAR_LAB_WEB_MAX_BUDGET ? SOLAR_LAB_WEB_MAX_BUDGET : (size_t)budget;
    uint64_t before = lab.sample_index;
    while (remaining && !lab.complete && !lab.failed && lab.configured) {
        size_t used = comparison_advance(&lab, remaining);
        remaining -= used;
        if (!used || (one_checkpoint && lab.sample_index != before)) break;
    }
    return lab.failed ? -1 : lab.complete ? 2 : 1;
}

EMSCRIPTEN_KEEPALIVE double lab_status(int field)
{
    switch (field) {
        case 0: return lab.configured;
        case 1: return lab.complete;
        case 2: return lab.failed;
        case 3: return (double)lab.sample_index;
        case 4: return (double)lab.total_samples;
        case 5: return lab.latest.time_seconds;
        case 6: return (double)lab.stride;
        case 7: return lab.maximum_phase_error[0];
        case 8: return lab.maximum_phase_error[1];
        default: return NAN;
    }
}

/* Per-lesson lower initial-speed bound from C, so the form can explain rejection. */
EMSCRIPTEN_KEEPALIVE double lab_minimum_velocity_factor(const char *scene)
{
    if (!scene) return NAN;
    for (int i = 0; i < LESSON_COUNT; ++i)
        if (!strcmp(scene, lesson_name((LessonPreset)i))) return lesson_minimum_velocity_factor((LessonPreset)i);
    return NAN;
}

EMSCRIPTEN_KEEPALIVE int lab_point_count(void) { return (int)comparison_point_count(&lab); }

EMSCRIPTEN_KEEPALIVE double lab_point(int index, int side, int field)
{
    const ComparisonPoint *point = index < 0 ? NULL : comparison_point_at(&lab, (size_t)index);
    if (!point) return NAN;
    if (field == -1) return point->time_seconds;
    if (field == -2) return point->position_difference_m;
    return side >= 0 && side < 2 && field >= 0 && field < LAB_FIELD_COUNT ? point->run[side][field] : NAN;
}

EMSCRIPTEN_KEEPALIVE const char *lab_subject(void)
{
    return lab.configured ? lab.runs[0].initial_system.bodies[lesson_subject_index(lab.config.lesson)].name : "";
}

/* Cache each side's sorted force breakdown per (generation, sample_index) so
 * querying count + name + 5 fields across 6 rows does 1 breakdown per side
 * per checkpoint instead of up to 74 redundant breakdowns and sorts. */
static const LabForceCache *cached_forces_for(int side)
{
    if (!lab.configured || side < 0 || side > 1) return NULL;
    LabForceCache *cache = &force_cache[side];
    if (!cache->valid || cache->generation != lab_generation || cache->sample_index != lab.sample_index) {
        cache->count = 0;
        const SolarSystem *system = &lab.observed[side];
        for (size_t i = 0; i < system->body_count; ++i) {
            if (system->bodies[i].id == lab.subject_id) {
                cache->count = physics_force_breakdown(system, i, cache->rows, SOLAR_SYSTEM_BODY_CAPACITY);
                break;
            }
        }
        cache->generation = lab_generation;
        cache->sample_index = lab.sample_index;
        cache->valid = true;
    }
    return cache;
}

EMSCRIPTEN_KEEPALIVE int lab_force_count(int side)
{
    const LabForceCache *cache = cached_forces_for(side);
    return cache ? (int)cache->count : 0;
}

EMSCRIPTEN_KEEPALIVE const char *lab_force_name(int side, int index)
{
    const LabForceCache *cache = cached_forces_for(side);
    return cache && index >= 0 && (size_t)index < cache->count
        ? lab.observed[side].bodies[cache->rows[index].source_index].name : "";
}

EMSCRIPTEN_KEEPALIVE double lab_force(int side, int index, int field)
{
    const LabForceCache *cache = cached_forces_for(side);
    if (!cache || index < 0 || (size_t)index >= cache->count) return NAN;
    ForceContribution f = cache->rows[index];
    const double values[] = {f.magnitude_mps2, f.magnitude_fraction, f.acceleration_mps2.x, f.acceleration_mps2.y, f.acceleration_mps2.z};
    return field >= 0 && field < 5 ? values[field] : NAN;
}

EMSCRIPTEN_KEEPALIVE const char *lab_export_csv(void)
{
    if (!lab.configured) return NULL;
    free(csv); csv = NULL;
    FILE *stream = tmpfile();
    if (!stream) return NULL;
    bool ok = comparison_csv_begin(stream, &lab, true);
    for (size_t i = 0; ok && i < comparison_point_count(&lab); ++i) ok = comparison_csv_sample(stream, comparison_point_at(&lab, i));
    if (ok && fflush(stream) == 0 && fseek(stream, 0, SEEK_END) == 0) {
        long length = ftell(stream);
        if (length > 0) csv = malloc((size_t)length + 1);
        ok = csv && fseek(stream, 0, SEEK_SET) == 0 && fread(csv, 1, (size_t)length, stream) == (size_t)length;
        if (ok) csv[length] = 0;
    } else ok = false;
    if (fclose(stream)) ok = false;
    if (!ok) { free(csv); csv = NULL; }
    return csv;
}
