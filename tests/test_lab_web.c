#include "require_assert.h"

#include <assert.h>
#include <limits.h>
#include <math.h>
#include <stdio.h>
#include <string.h>

/* Exercises src/lab_web.c natively with tools/analysis-stubs under ASan/UBSan. */
extern const char *lab_revision(void);
extern const char *lab_field_name(int field);
extern int lab_field_count(void);
extern const char *lab_normalize(const char *text);
extern int lab_start(const char *text);
extern int lab_advance(int budget, int one_checkpoint);
extern double lab_status(int field);
extern double lab_minimum_velocity_factor(const char *scene);
extern int lab_point_count(void);
extern double lab_point(int index, int side, int field);
extern const char *lab_subject(void);
extern int lab_force_count(int side);
extern const char *lab_force_name(int side, int index);
extern double lab_force(int side, int index, int field);
extern const char *lab_export_csv(void);

static void test_unconfigured_and_null_oob_guards(void)
{
    assert(lab_revision() != NULL && lab_revision()[0] != '\0');
    assert(lab_field_count() > 0);
    assert(strcmp(lab_field_name(0), "radius_m") == 0);
    assert(strcmp(lab_field_name(-1), "") == 0);
    assert(strcmp(lab_field_name(999), "") == 0);

    assert(lab_status(0) == 0.0); /* not configured */
    assert(isnan(lab_status(-1)) && isnan(lab_status(99)));
    assert(lab_advance(8192, 0) == 0);
    assert(lab_point_count() == 0);
    assert(isnan(lab_point(0, 0, 0)) && isnan(lab_point(-1, 0, 0)));
    assert(strcmp(lab_subject(), "") == 0);
    assert(lab_force_count(0) == 0 && lab_force_count(-1) == 0 && lab_force_count(2) == 0);
    assert(strcmp(lab_force_name(0, 0), "") == 0);
    assert(isnan(lab_force(0, 0, 0)));
    assert(lab_export_csv() == NULL);

    /* NULL / invalid string entrypoints fail closed without crashing. */
    assert(isnan(lab_minimum_velocity_factor(NULL)));
    assert(isnan(lab_minimum_velocity_factor("no-such-lesson")));
    assert(isfinite(lab_minimum_velocity_factor("circular")));
    assert(lab_normalize(NULL) == NULL);
    assert(lab_normalize("SOLAR_LAB_V99 bad") == NULL);
    assert(lab_start(NULL) == 0);
    assert(lab_start("SOLAR_LAB_V99 bad") == 0);
}

static void test_cached_forces_progression_and_csv_lifecycle(void)
{
    const char *circular = "SOLAR_LAB_V1 circular 1 verlet 300 none yoshida4 300 none 3600 7200";
    const char *norm = lab_normalize(circular);
    assert(norm != NULL && strstr(norm, "SOLAR_LAB_V1 circular") != NULL);
    assert(lab_start(circular) == 1);
    assert(lab_status(0) == 1.0 && lab_status(1) == 0.0 && lab_status(2) == 0.0);
    assert(strcmp(lab_subject(), "Earth") == 0);
    assert(lab_point_count() == 1);

    /* Querying forces repeatedly at sample 0 hits the cache and stays consistent. */
    int count0 = lab_force_count(0);
    assert(count0 == 1);
    assert(strcmp(lab_force_name(0, 0), "Sun") == 0);
    double mag0 = lab_force(0, 0, 0);
    double frac0 = lab_force(0, 0, 1);
    double ax0 = lab_force(0, 0, 2);
    assert(isfinite(mag0) && mag0 > 0.0 && fabs(frac0 - 1.0) < 1e-12);
    assert(lab_force(0, 0, 0) == mag0 && lab_force(0, 0, 2) == ax0);
    /* OOB force queries stay safe. */
    assert(strcmp(lab_force_name(0, -1), "") == 0 && strcmp(lab_force_name(0, count0), "") == 0);
    assert(isnan(lab_force(0, -1, 0)) && isnan(lab_force(0, count0, 0)) && isnan(lab_force(0, 0, 5)));
    assert(isnan(lab_point(0, -1, 0)) && isnan(lab_point(0, 2, 0)) && isnan(lab_point(0, 0, 999)));

    /* Advance one checkpoint: force vector updates as Earth moves along its orbit. */
    assert(lab_advance(8192, 1) == 1);
    assert(lab_status(3) == 1.0);
    double ax1 = lab_force(0, 0, 2);
    assert(isfinite(ax1) && ax1 != ax0);

    /* Finish run and export CSV. */
    assert(lab_advance(8192, 0) == 2);
    assert(lab_status(1) == 1.0 && lab_status(2) == 0.0);
    assert(lab_point_count() == 3);
    assert(lab_point(2, 0, -1) == 7200.0);
    assert(isfinite(lab_point(2, 0, -2)));
    const char *csv = lab_export_csv();
    assert(csv != NULL && strstr(csv, "# solar-comparison-v1\n") != NULL);

    /* Starting a DIFFERENT lesson at sample_index == 0 invalidates force cache
     * and releases the retained CSV buffer cleanly (checked by ASan). */
    const char *phobos = "SOLAR_LAB_V1 phobos 1 verlet 300 none verlet 150 none 3600 7200";
    assert(lab_start(phobos) == 1);
    assert(strcmp(lab_subject(), "Phobos") == 0);
    assert(lab_force_count(0) == 1);
    assert(strcmp(lab_force_name(0, 0), "Mars") == 0);
    /* Reference-less lesson reports NAN maximum_phase_error (status 7 and 8). */
    const char *gr = "SOLAR_LAB_V1 gr-precession 1 verlet 300 none yoshida4 300 none 3600 7200";
    assert(lab_start(gr) == 1);
    assert(lab_advance(8192, 0) == 2);
    assert(isnan(lab_status(7)) && isnan(lab_status(8)));
    /* Re-export and then call lab_start(NULL) to ensure csv is freed before exit. */
    assert(lab_export_csv() != NULL);
    assert(lab_start(NULL) == 0);
}

static void test_advance_budget_bounds_and_large_batches(void)
{
    /* 172800 / 15 * 2 = 23040 ticks across 48 checkpoints (480 ticks each). */
    const char *circular_fine = "SOLAR_LAB_V1 circular 1 verlet 15 none verlet 15 none 3600 172800";
    assert(lab_start(circular_fine) == 1);
    assert(lab_advance(0, 0) == 1 && lab_status(3) == 0.0);
    assert(lab_advance(-100, 0) == 1 && lab_status(3) == 0.0);
    assert(lab_advance(8192, 0) == 1 && lab_status(3) == 17.0);

    /* Budgets > 8192 complete the 23040-tick run in a single call. */
    assert(lab_start(circular_fine) == 1);
    assert(lab_advance(32768, 0) == 2);
    assert(lab_status(1) == 1.0 && lab_status(3) == 48.0);
    assert(lab_point(48, 0, -1) == 172800.0);

    /* one_checkpoint=1 stops after the first checkpoint even with a large budget. */
    assert(lab_start(circular_fine) == 1);
    assert(lab_advance(65536, 1) == 1 && lab_status(3) == 1.0);

    /* Huge budgets stay clamped to SOLAR_LAB_WEB_MAX_BUDGET (1048576):
     * 9000000 / 15 * 2 = 1200000 ticks (2500 checkpoints) cannot finish in 1 call. */
    const char *long_circular = "SOLAR_LAB_V1 circular 1 verlet 15 none verlet 15 none 3600 9000000";
    assert(lab_start(long_circular) == 1);
    assert(lab_advance(INT_MAX, 0) == 1);
    assert(lab_status(1) == 0.0 && lab_status(3) == 2184.0);
    assert(lab_advance(INT_MAX, 0) == 2);
    assert(lab_status(1) == 1.0 && lab_status(3) == 2500.0);
    assert(lab_point(lab_point_count() - 1, 0, -1) == 9000000.0);
    assert(lab_advance(INT_MAX, 0) == 2);
    assert(lab_start(NULL) == 0);
}

int main(void)
{
    test_unconfigured_and_null_oob_guards();
    test_cached_forces_progression_and_csv_lifecycle();
    test_advance_budget_bounds_and_large_batches();
    puts("test_lab_web passed");
    return 0;
}
