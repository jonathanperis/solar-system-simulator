#define _POSIX_C_SOURCE 200809L

#include "require_assert.h"

#include <assert.h>
#include <errno.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#include "app/csv_export.h"

/* Fixtures live in a fresh directory beside this binary and are removed at exit. */
static char fixture_dir[512];

static const char *fixture_path(const char *name)
{
    static char path[640];
    snprintf(path, sizeof(path), "%s/%s", fixture_dir, name);
    return path;
}

static mode_t file_mode(const char *path)
{
    struct stat info;
    assert(lstat(path, &info) == 0);
    return info.st_mode & 0777;
}

static void write_text(const char *path, const char *text)
{
    FILE *file = fopen(path, "w");
    assert(file && fputs(text, file) >= 0 && fclose(file) == 0);
}

static void test_create_new_is_exclusive_and_owner_only(void)
{
    mode_t previous = umask(0);
    char path[640];
    snprintf(path, sizeof(path), "%s", fixture_path("new.csv"));
    FILE *stream = simulation_csv_create_new(path);
    assert(stream && fclose(stream) == 0);
    assert(file_mode(path) == 0600);
    /* Anything already at the name, even a dangling link, is refused. */
    errno = 0;
    assert(!simulation_csv_create_new(path) && errno == EEXIST);
    char target[640], link[640];
    snprintf(target, sizeof(target), "%s", fixture_path("missing-target.csv"));
    snprintf(link, sizeof(link), "%s", fixture_path("dangling.csv"));
    assert(strcmp(target, link) != 0);
    assert(symlink(target, link) == 0);
    assert(!simulation_csv_create_new(link) && errno == EEXIST);
    assert(access(target, F_OK) != 0);
    assert(!simulation_csv_create_new(NULL) && errno == EINVAL);
    unlink(path);
    unlink(link);
    umask(previous);
}

static void test_numbered_snapshots_skip_existing_names_and_report_exhaustion(void)
{
    mode_t previous = umask(0);
    char stem[640], path[700];
    snprintf(stem, sizeof(stem), "%s", fixture_path("snap"));
    write_text(fixture_path("snap-001.csv"), "earlier snapshot");
    FILE *stream = simulation_csv_create_numbered(stem, 3, path, sizeof(path));
    assert(stream && fclose(stream) == 0);
    assert(strcmp(path, fixture_path("snap-002.csv")) == 0);
    assert(file_mode(path) == 0600);
    stream = simulation_csv_create_numbered(stem, 3, path, sizeof(path));
    assert(stream && fclose(stream) == 0);
    assert(strcmp(path, fixture_path("snap-003.csv")) == 0);
    /* Every allowed name is taken: fail with EEXIST, never overwrite. */
    errno = 0;
    assert(!simulation_csv_create_numbered(stem, 3, path, sizeof(path)) && errno == EEXIST);
    FILE *earlier = fopen(fixture_path("snap-001.csv"), "r");
    char text[32] = {0};
    assert(earlier && fgets(text, sizeof(text), earlier) && fclose(earlier) == 0);
    assert(strcmp(text, "earlier snapshot") == 0);
    /* A buffer too small for the name is refused rather than truncated. */
    char tiny[4];
    assert(!simulation_csv_create_numbered(stem, 3, tiny, sizeof(tiny)) && errno == ENAMETOOLONG);
    unlink(fixture_path("snap-001.csv"));
    unlink(fixture_path("snap-002.csv"));
    unlink(fixture_path("snap-003.csv"));
    umask(previous);
}

static void test_output_replaces_writable_files_and_refuses_special_destinations(void)
{
    mode_t previous = umask(0);
    char fresh[640];
    snprintf(fresh, sizeof(fresh), "%s", fixture_path("fresh.csv"));
    CsvOutputFile output;
    assert(simulation_csv_output_open(&output, fresh));
    assert(fputs("fresh data", output.stream) >= 0);
    assert(simulation_csv_output_commit(&output));
    assert(file_mode(fresh) == 0600);
    unlink(fresh);
    umask(previous);

    char path[640];
    snprintf(path, sizeof(path), "%s", fixture_path("series.csv"));
    write_text(path, "old contents");
    assert(chmod(path, 0640) == 0);
    assert(simulation_csv_output_open(&output, path));
    char temp_copy[640];
    snprintf(temp_copy, sizeof(temp_copy), "%s", output.temp_path);
    assert(access(temp_copy, F_OK) == 0);
    /* Abort deletes the temporary file and leaves the existing file untouched. */
    simulation_csv_output_abort(&output);
    assert(output.stream == NULL && output.temp_path == NULL);
    assert(access(temp_copy, F_OK) != 0);
    FILE *check = fopen(path, "r");
    char text[32] = {0};
    assert(check && fgets(text, sizeof(text), check) && fclose(check) == 0);
    assert(strcmp(text, "old contents") == 0);

    assert(simulation_csv_output_open(&output, path));
    assert(fputs("new contents", output.stream) >= 0);
    assert(simulation_csv_output_commit(&output));
    assert(file_mode(path) == 0640);

    /* Symlink, FIFO, and existing directory are refused. */
    char link[640], fifo[640];
    snprintf(link, sizeof(link), "%s", fixture_path("link.csv"));
    snprintf(fifo, sizeof(fifo), "%s", fixture_path("fifo.csv"));
    assert(symlink(path, link) == 0);
    assert(mkfifo(fifo, 0600) == 0);
    errno = 0;
    assert(!simulation_csv_output_open(&output, link) && errno == ELOOP);
    errno = 0;
    assert(!simulation_csv_output_open(&output, fifo) && errno == EINVAL);
    errno = 0;
    assert(!simulation_csv_output_open(&output, fixture_dir) && errno == EINVAL);
    unlink(link);
    unlink(fifo);

    /* A read-only destination refuses writes, as the old O_TRUNC open did. */
    if (geteuid() != 0) {
        assert(chmod(path, 0444) == 0);
        errno = 0;
        assert(!simulation_csv_output_open(&output, path) && errno == EACCES);
        assert(output.stream == NULL && output.temp_path == NULL);
        assert(chmod(path, 0644) == 0);
    }
    errno = 0;
    assert(!simulation_csv_output_open(&output, "") && errno == ENOENT);
    unlink(path);
}

static void test_csv_begin_and_sample_format_unknown_quoted_and_non_finite_values(void)
{
    SimulationSession session = simulation_session_create();
    assert(simulation_session_start_lesson(&session, LESSON_CIRCULAR, 1.0, PHYSICS_VERLET, 15.0));
    session.system.bodies[1].name = "Body, \"A\"";
    session.system.bodies[1].mass_quality = PHYSICAL_UNKNOWN;
    session.system.bodies[1].radius_quality = PHYSICAL_UNKNOWN;
    session.system.bodies[1].position_m.x = NAN;
    session.system.bodies[1].velocity_mps.y = INFINITY;

    FILE *stream = tmpfile();
    assert(stream);
    assert(simulation_csv_begin(stream, &session));
    assert(simulation_csv_sample(stream, &session));
    assert(fflush(stream) == 0 && fseek(stream, 0, SEEK_SET) == 0);
    char buf[8192];
    size_t n = fread(buf, 1, sizeof(buf) - 1, stream);
    buf[n] = '\0';
    fclose(stream);

    assert(strstr(buf, "# solar-lab-v1\n") != NULL);
    assert(strstr(buf, "\"Body, \"\"A\"\"\"") != NULL);
    assert(strstr(buf, ",,unknown,unknown,") != NULL);
    /* Non-finite values emit empty cells, never platform-specific "nan"/"inf". */
    assert(strstr(buf, "nan") == NULL && strstr(buf, "NaN") == NULL);
    assert(strstr(buf, "inf") == NULL && strstr(buf, "Inf") == NULL);
    simulation_session_destroy(&session);
}

static void test_csv_batched_output_flushes_large_saturn_sample_intact(void)
{
    SimulationSession session = simulation_session_create();
    assert(simulation_session_start_lesson(&session, LESSON_SATURN_SYSTEM, 1.0, PHYSICS_VERLET, 15.0));
    FILE *stream = tmpfile();
    assert(stream);
    assert(simulation_csv_begin(stream, &session));
    assert(simulation_csv_sample(stream, &session));
    assert(fflush(stream) == 0 && fseek(stream, 0, SEEK_END) == 0);
    long len = ftell(stream);
    assert(len > 32768); /* spans multiple 16 KiB batch flushes */
    assert(fseek(stream, 0, SEEK_SET) == 0);
    char *buf = malloc((size_t)len + 1);
    assert(buf);
    assert(fread(buf, 1, (size_t)len, stream) == (size_t)len);
    buf[len] = '\0';
    fclose(stream);

    size_t data_lines = 0;
    for (const char *p = buf; *p; ) {
        const char *nl = strchr(p, '\n');
        if (*p != '#' && strncmp(p, "time_s,", 7) != 0) ++data_lines;
        p = nl ? nl + 1 : p + strlen(p);
    }
    assert(data_lines == session.system.body_count);
    free(buf);
    simulation_session_destroy(&session);
}

int main(int argc, char **argv)
{
    const char *slash = argc > 0 ? strrchr(argv[0], '/') : NULL;
    snprintf(fixture_dir, sizeof(fixture_dir), "%.*s/csv-export-%ld",
        slash ? (int)(slash - argv[0]) : 1, slash ? argv[0] : ".", (long)getpid());
    assert(mkdir(fixture_dir, 0700) == 0);
    test_create_new_is_exclusive_and_owner_only();
    test_numbered_snapshots_skip_existing_names_and_report_exhaustion();
    test_output_replaces_writable_files_and_refuses_special_destinations();
    test_csv_begin_and_sample_format_unknown_quoted_and_non_finite_values();
    test_csv_batched_output_flushes_large_saturn_sample_intact();
    assert(rmdir(fixture_dir) == 0);
    puts("test_csv_export passed");
    return 0;
}
