#include "lab_config.h"
#include <errno.h>
#include <float.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

bool lab_ticks_for(double seconds, double step, uint64_t *ticks)
{
    if (!ticks || !isfinite(seconds) || !isfinite(step) || seconds <= 0 || step <= 0) return false;
    double value = seconds / step;
    if (!isfinite(value)) return false;
    /* Round first and scale the alignment tolerance with magnitude: near
     * SOLAR_LAB_MAX_TICKS (1e9), one binary64 ULP is ~1.19e-7, larger than a
     * fixed 1e-8 threshold even for exact decimal ratios like 7e7 / 0.07. */
    double whole = round(value);
    double tolerance = fmax(1e-8, 8.0 * DBL_EPSILON * whole);
    if (whole < 1.0 || whole > (double)SOLAR_LAB_MAX_TICKS || fabs(value - whole) > tolerance) return false;
    *ticks = (uint64_t)whole;
    return true;
}

bool lab_configuration_valid(const LabConfiguration *config)
{
    if (!config) return false;
    uint64_t samples;
    if (!lab_ticks_for(config->duration_seconds, config->sample_seconds, &samples)) return false;
    for (size_t side = 0; side < 2; ++side) {
        uint64_t per_sample, total;
        if (!lesson_configuration_valid(config->lesson, config->velocity_factor, config->integrator[side],
            config->step_seconds[side], config->collision[side]) ||
            !lab_ticks_for(config->sample_seconds, config->step_seconds[side], &per_sample) ||
            !lab_ticks_for(config->duration_seconds, config->step_seconds[side], &total) ||
            per_sample > UINT64_MAX / samples || per_sample * samples != total) return false;
    }
    return true;
}

typedef struct LabToken { const char *text; size_t length; } LabToken;

static bool token_equals(LabToken token, const char *literal)
{
    return strlen(literal) == token.length && memcmp(token.text, literal, token.length) == 0;
}

/* Numbers are plain finite decimals: optional sign, digits, optional fraction
 * and exponent. Restricting the alphabet before strtod rejects leading
 * whitespace, hex floats, "inf", and "nan"; checking end rejects trailing junk. */
static bool parse_decimal(LabToken token, double *value)
{
    char buffer[64];
    if (token.length == 0 || token.length >= sizeof(buffer)) return false;
    memcpy(buffer, token.text, token.length);
    buffer[token.length] = '\0';
    if (strspn(buffer, "0123456789+-.eE") != token.length) return false;
    char *end;
    errno = 0;
    *value = strtod(buffer, &end);
    return errno == 0 && end == buffer + token.length && isfinite(*value);
}

bool lab_configuration_parse(const char *text, LabConfiguration *config)
{
    if (!text || !config || strlen(text) >= SOLAR_LAB_CONFIG_BYTES) return false;
    static const char header[] = "SOLAR_LAB_V1 ";
    const size_t header_length = sizeof(header) - 1;
    if (strncmp(text, header, header_length) != 0) return false;
    text += header_length;

    LabToken tokens[10];
    for (size_t i = 0; i < 10; ++i) {
        size_t length = 0;
        while (text[length] && text[length] != ' ' && text[length] != '\n') {
            unsigned char c = (unsigned char)text[length];
            if (c < 0x20 || c == 0x7f) return false;
            ++length;
        }
        if (length == 0) return false;
        tokens[i] = (LabToken){text, length};
        char terminator = text[length];
        if (i < 9) {
            if (terminator != ' ') return false;
            text += length + 1;
        } else {
            if (terminator == '\n') ++length;
            if (text[length] != '\0') return false;
        }
    }

    LabConfiguration candidate = {.lesson = LESSON_CATALOG};
    for (int i = 0; i < LESSON_COUNT; ++i) {
        if (token_equals(tokens[0], lesson_name((LessonPreset)i))) {
            candidate.lesson = (LessonPreset)i;
            break;
        }
    }
    if (candidate.lesson == LESSON_CATALOG || !parse_decimal(tokens[1], &candidate.velocity_factor)) return false;
    for (size_t side = 0; side < 2; ++side) {
        size_t base = 2 + side * 3;
        bool matched_integrator = false;
        for (int method = PHYSICS_VERLET; method <= PHYSICS_YOSHIDA4; ++method) {
            if (token_equals(tokens[base], physics_integrator_name((PhysicsIntegrator)method))) {
                candidate.integrator[side] = (PhysicsIntegrator)method;
                matched_integrator = true;
                break;
            }
        }
        if (!matched_integrator) return false;
        if (!parse_decimal(tokens[base + 1], &candidate.step_seconds[side])) return false;
        bool matched_collision = false;
        for (int mode = COLLISION_NONE; mode <= COLLISION_MERGE; ++mode) {
            if (token_equals(tokens[base + 2], collision_mode_name((CollisionMode)mode))) {
                candidate.collision[side] = (CollisionMode)mode;
                matched_collision = true;
                break;
            }
        }
        if (!matched_collision) return false;
    }
    if (!parse_decimal(tokens[8], &candidate.sample_seconds) ||
        !parse_decimal(tokens[9], &candidate.duration_seconds)) return false;
    if (!lab_configuration_valid(&candidate)) return false;
    *config = candidate;
    return true;
}

bool lab_configuration_format(const LabConfiguration *config, char *out, size_t size)
{
    if (!out || size == 0 || !lab_configuration_valid(config)) return false;
    int count = snprintf(out, size, "SOLAR_LAB_V1 %s %.17g %s %.17g %s %s %.17g %s %.17g %.17g\n",
        lesson_name(config->lesson), config->velocity_factor,
        physics_integrator_name(config->integrator[0]), config->step_seconds[0], collision_mode_name(config->collision[0]),
        physics_integrator_name(config->integrator[1]), config->step_seconds[1], collision_mode_name(config->collision[1]),
        config->sample_seconds, config->duration_seconds);
    return count >= 0 && (size_t)count < size;
}
