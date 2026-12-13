#ifndef _WIN32
#define _POSIX_C_SOURCE 200809L
#endif

#include "require_assert.h"

#include <assert.h>
#include <stdio.h>
#include <string.h>
#ifndef _WIN32
#include <sys/stat.h>
#include <unistd.h>
#endif

#include "app/input_file.h"

/* Fixtures live in a per-process directory beside this binary and are removed
 * on exit so parallel runs never collide and build/ stays clean. */
static char fixture_dir[512] = ".";

static const char *fixture_path(const char *name)
{
    static char path[640];
    snprintf(path, sizeof(path), "%s/%s", fixture_dir, name);
    return path;
}

static const char *write_fixture(const char *name, const char *bytes, size_t length)
{
    const char *path = fixture_path(name);
    FILE *file = fopen(path, "wb");
    assert(file);
    assert(fwrite(bytes, 1, length, file) == length);
    assert(fclose(file) == 0);
    return path;
}

static void test_reads_complete_text_and_terminates_it(void)
{
    char text[16];
    memset(text, 'x', sizeof(text));
    assert(solar_read_text_file(write_fixture("input-ok.txt", "abc\n", 4), text, sizeof(text)));
    assert(strcmp(text, "abc\n") == 0);
    /* The largest accepted input fills every byte but the terminator. */
    assert(solar_read_text_file(write_fixture("input-full.txt", "0123456789abcde", 15), text, sizeof(text)));
    assert(strlen(text) == 15);
    assert(solar_read_text_file(write_fixture("input-empty.txt", "", 0), text, sizeof(text)));
    assert(text[0] == '\0');
    /* size == 1 fits only an empty file plus NUL. */
    char tiny[1] = {'x'};
    assert(solar_read_text_file(fixture_path("input-empty.txt"), tiny, sizeof(tiny)));
    assert(tiny[0] == '\0');
    tiny[0] = 'x';
    assert(!solar_read_text_file(fixture_path("input-ok.txt"), tiny, sizeof(tiny)));
    assert(tiny[0] == '\0');
}

static void test_rejects_truncated_missing_nul_null_dir_and_fifo_inputs(void)
{
    char text[16];
    /* Fill text with non-NUL bytes before EVERY failing call and verify it is
     * still NUL-terminated afterward. */
    memset(text, 'x', sizeof(text));
    assert(!solar_read_text_file(write_fixture("input-long.txt", "0123456789abcdef", 16), text, sizeof(text)));
    assert(memchr(text, '\0', sizeof(text)) != NULL);

    memset(text, 'x', sizeof(text));
    assert(!solar_read_text_file(write_fixture("input-nul.txt", "ab\0cd", 5), text, sizeof(text)));
    assert(memchr(text, '\0', sizeof(text)) != NULL);

    memset(text, 'x', sizeof(text));
    assert(!solar_read_text_file(fixture_path("input-does-not-exist.txt"), text, sizeof(text)));
    assert(text[0] == '\0');

    memset(text, 'x', sizeof(text));
    assert(!solar_read_text_file(NULL, text, sizeof(text)));
    assert(text[0] == '\0');

    assert(!solar_read_text_file(fixture_path("input-ok.txt"), NULL, sizeof(text)));
    assert(!solar_read_text_file(fixture_path("input-ok.txt"), text, 0));

#ifndef _WIN32
    /* Directories and FIFOs are refused without blocking. */
    memset(text, 'x', sizeof(text));
    assert(!solar_read_text_file(fixture_dir, text, sizeof(text)));
    assert(text[0] == '\0');

    char fifo[640];
    snprintf(fifo, sizeof(fifo), "%s", fixture_path("input-fifo"));
    assert(mkfifo(fifo, 0600) == 0);
    memset(text, 'x', sizeof(text));
    assert(!solar_read_text_file(fifo, text, sizeof(text)));
    assert(text[0] == '\0');
    unlink(fifo);
#endif
}

int main(int argc, char **argv)
{
    const char *slash = argc > 0 ? strrchr(argv[0], '/') : NULL;
#ifndef _WIN32
    snprintf(fixture_dir, sizeof(fixture_dir), "%.*s/input-file-%ld",
        slash ? (int)(slash - argv[0]) : 1, slash ? argv[0] : ".", (long)getpid());
    assert(mkdir(fixture_dir, 0700) == 0);
#else
    if (slash && (size_t)(slash - argv[0]) < sizeof(fixture_dir))
        snprintf(fixture_dir, sizeof(fixture_dir), "%.*s", (int)(slash - argv[0]), argv[0]);
#endif
    test_reads_complete_text_and_terminates_it();
    test_rejects_truncated_missing_nul_null_dir_and_fifo_inputs();
#ifndef _WIN32
    unlink(fixture_path("input-ok.txt"));
    unlink(fixture_path("input-full.txt"));
    unlink(fixture_path("input-empty.txt"));
    unlink(fixture_path("input-long.txt"));
    unlink(fixture_path("input-nul.txt"));
    assert(rmdir(fixture_dir) == 0);
#endif
    puts("test_input_file passed");
    return 0;
}
