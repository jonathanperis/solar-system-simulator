#ifndef _WIN32
#define _POSIX_C_SOURCE 200809L
#endif

#include "input_file.h"

#include <stdio.h>
#include <string.h>
#ifndef _WIN32
#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>
#endif

bool solar_read_text_file(const char *path, char *text, size_t size)
{
    if (!text || size == 0) return false;
    text[0] = '\0';
    if (!path || !*path) return false;
#ifdef _WIN32
    FILE *file = fopen(path, "rb");
    if (!file) return false;
#else
    /* Open non-blocking and require a regular file so a FIFO with no writer or
     * a special device passed to --compare/--experiment never hangs the CLI. */
    int fd = open(path, O_RDONLY | O_NONBLOCK);
    if (fd < 0) return false;
    struct stat info;
    if (fstat(fd, &info) != 0 || !S_ISREG(info.st_mode)) {
        close(fd);
        return false;
    }
    FILE *file = fdopen(fd, "rb");
    if (!file) {
        close(fd);
        return false;
    }
#endif
    size_t bytes = fread(text, 1, size - 1, file);
    /* Reading one more byte distinguishes "exactly filled the buffer" from
     * "the file continues": only EOF here proves the whole file was read. */
    bool complete = !ferror(file) && fgetc(file) == EOF && !ferror(file);
    fclose(file);
    text[bytes] = '\0';
    return complete && !memchr(text, '\0', bytes);
}
