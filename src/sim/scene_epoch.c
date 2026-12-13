#include "scene_epoch.h"

#include <inttypes.h>
#include <math.h>
#include <stdint.h>
#include <stdio.h>

/* Horizons heliocentric states of the planetary-system barycenters (Mercury
 * and Venus have no moons, so their centres are their barycenters). */
static const double planet_states[8][6] = {
#include "planet_epoch.inc"
};

typedef struct EpochState {
    int code;
    double state[6];
} EpochState;

static const EpochState states[] = {
#include "scene_epoch.inc"
};

void scene_epoch_planet_state(size_t planet_index, Vec3d *position_m, Vec3d *velocity_mps)
{
    const double *s = planet_states[planet_index < 8 ? planet_index : 0];
    *position_m = (Vec3d){s[0], s[1], s[2]};
    *velocity_mps = (Vec3d){s[3], s[4], s[5]};
}

bool scene_epoch_state(int code, Vec3d *position_m, Vec3d *velocity_mps)
{
    for (size_t i = 0; i < sizeof(states) / sizeof(states[0]); ++i) {
        if (states[i].code != code) continue;
        const double *s = states[i].state;
        *position_m = (Vec3d){s[0], s[1], s[2]};
        *velocity_mps = (Vec3d){s[3], s[4], s[5]};
        return true;
    }
    return false;
}

bool scene_epoch_format_date(double elapsed_seconds, char *out, size_t size)
{
    if (!out || size == 0) return false;
    /* Days since 1970-01-01 00:00 (JD 2440587.5), split into a civil date
     * with Howard Hinnant's days-to-civil algorithm and a time of day. */
    double days = SOLAR_SCENE_EPOCH_JD - 2440587.5 + elapsed_seconds / 86400.0;
    if (!isfinite(days)) return false;
    double whole = floor(days);
    int64_t minutes = (int64_t)floor((days - whole) * 1440.0 + 1e-6);
    if (minutes < 0) minutes = 0;
    if (minutes >= 1440) { whole += 1.0; minutes -= 1440; }
    /* Bound whole days before double->int64 conversion (preventing C11 UB and
     * wasm32 truncation traps) and restrict to 4-digit Gregorian years 0000..9999. */
    if (!(whole >= -1000000.0 && whole <= 3000000.0)) return false;
    int64_t z = (int64_t)whole + 719468;
    int64_t era = (z >= 0 ? z : z - 146096) / 146097;
    int64_t doe = z - era * 146097;
    int64_t yoe = (doe - doe / 1460 + doe / 36524 - doe / 146096) / 365;
    int64_t day_of_year = doe - (365 * yoe + yoe / 4 - yoe / 100);
    int64_t mp = (5 * day_of_year + 2) / 153;
    int64_t day = day_of_year - (153 * mp + 2) / 5 + 1;
    int64_t month = mp < 10 ? mp + 3 : mp - 9;
    int64_t year = yoe + era * 400 + (month <= 2);
    if (year < 0 || year > 9999) return false;
    int written = snprintf(out, size, "%04" PRId64 "-%02" PRId64 "-%02" PRId64 " %02" PRId64 ":%02" PRId64 " TDB",
        year, month, day, minutes / 60, minutes % 60);
    return written > 0 && (size_t)written < size;
}

double scene_epoch_seconds_at_unix_time(double unix_seconds)
{
    return unix_seconds - (SOLAR_SCENE_EPOCH_JD - 2440587.5) * 86400.0 + 69.184;
}
