#ifndef _WIN32
#define _POSIX_C_SOURCE 200809L
#endif

#include "csv_export.h"
#include "revision.h"
#include <errno.h>
#include <fcntl.h>
#include <math.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#ifdef _WIN32
#include <io.h>
#else
#include <unistd.h>
#endif

const char *solar_build_revision(void) { return SOLAR_BUILD_REVISION; }

/* Close a descriptor without letting close() overwrite the errno that
 * explains the original failure. */
static void close_preserving_errno(int descriptor)
{
    int error = errno;
#ifdef _WIN32
    _close(descriptor);
#else
    close(descriptor);
#endif
    errno = error;
}

FILE *simulation_csv_create_new(const char *path)
{
    if (!path) {
        errno = EINVAL;
        return NULL;
    }
#ifdef _WIN32
    int descriptor = _open(path, _O_WRONLY | _O_CREAT | _O_EXCL | _O_TEXT, _S_IREAD | _S_IWRITE);
    if (descriptor < 0) return NULL;
    FILE *stream = _fdopen(descriptor, "w");
    if (!stream) {
        close_preserving_errno(descriptor);
        int error = errno;
        _unlink(path);
        errno = error;
    }
#else
    /* O_EXCL fails if anything at all already has this name, including a
     * symlink or FIFO, so this call can never write through or block on one. */
    int descriptor = open(path, O_WRONLY | O_CREAT | O_EXCL, S_IRUSR | S_IWUSR);
    if (descriptor < 0) return NULL;
    /* The creation mode is filtered by umask; set 0600 explicitly instead. */
    if (fchmod(descriptor, S_IRUSR | S_IWUSR) != 0) {
        close_preserving_errno(descriptor);
        int error = errno;
        unlink(path);
        errno = error;
        return NULL;
    }
    FILE *stream = fdopen(descriptor, "w");
    if (!stream) {
        close_preserving_errno(descriptor);
        int error = errno;
        unlink(path);
        errno = error;
    }
#endif
    return stream;
}

FILE *simulation_csv_create_numbered(const char *stem, int max_count, char *path, size_t size)
{
    for (int number = 1; number <= max_count; ++number) {
        int length = snprintf(path, size, "%s-%03d.csv", stem, number);
        if (length < 0 || (size_t)length >= size) {
            errno = ENAMETOOLONG;
            return NULL;
        }
        FILE *stream = simulation_csv_create_new(path);
        /* Only "name taken" moves on to the next number; any other failure
         * (permissions, a missing directory) would repeat for every name. */
        if (stream || errno != EEXIST) return stream;
    }
    errno = EEXIST;
    return NULL;
}

static void release_output(CsvOutputFile *output)
{
    free(output->path);
    free(output->temp_path);
    *output = (CsvOutputFile){0};
}

bool simulation_csv_output_open(CsvOutputFile *output, const char *path)
{
    *output = (CsvOutputFile){0};
#ifdef _WIN32
    /* No atomic replace here: Windows writes the destination in place. */
    int descriptor = _open(path, _O_WRONLY | _O_CREAT | _O_TRUNC | _O_TEXT, _S_IREAD | _S_IWRITE);
    if (descriptor < 0) return false;
    output->stream = _fdopen(descriptor, "w");
    if (!output->stream) close_preserving_errno(descriptor);
    return output->stream != NULL;
#else
    /* lstat describes the name itself rather than whatever a symlink points
     * at. Only a missing path or an existing regular file is an acceptable
     * destination; links, FIFOs, devices and directories are refused. */
    struct stat existing;
    mode_t mode = S_IRUSR | S_IWUSR;
    if (!*path) {
        errno = ENOENT;
        return false;
    }
    if (lstat(path, &existing) == 0) {
        if (!S_ISREG(existing.st_mode)) {
            errno = S_ISLNK(existing.st_mode) ? ELOOP : EINVAL;
            return false;
        }
        /* rename() needs permission on the directory, not on the file, so it
         * would silently replace a read-only file. Ask first, keeping the old
         * O_TRUNC behaviour: a file you cannot write is refused (EACCES). */
        if (access(path, W_OK) != 0) return false;
        mode = existing.st_mode & (S_IRWXU | S_IRWXG | S_IRWXO);
    } else if (errno != ENOENT) {
        return false;
    }

    /* The temporary file lives beside the destination so the final rename()
     * stays within one filesystem, where POSIX makes it atomic. */
    static const char suffix[] = ".XXXXXX";
    size_t length = strlen(path);
    output->path = malloc(length + 1);
    output->temp_path = malloc(length + sizeof(suffix));
    if (!output->path || !output->temp_path) {
        release_output(output);
        errno = ENOMEM;
        return false;
    }
    memcpy(output->path, path, length + 1);
    memcpy(output->temp_path, path, length);
    memcpy(output->temp_path + length, suffix, sizeof(suffix));

    /* mkstemp creates a fresh, uniquely named 0600 file with O_EXCL, so it
     * never reuses or follows anything already present. A replaced file keeps
     * its permission bits; a new one stays owner-only even under umask 0. */
    int descriptor = mkstemp(output->temp_path);
    if (descriptor < 0) {
        release_output(output);
        return false;
    }
    if (fchmod(descriptor, mode) == 0) output->stream = fdopen(descriptor, "w");
    if (!output->stream) {
        close_preserving_errno(descriptor);
        int error = errno;
        simulation_csv_output_abort(output);
        errno = error;
        return false;
    }
    return true;
#endif
}

#ifndef _WIN32
/* The new name lives in the directory, so a crash right after rename() can
 * still lose it until the directory itself reaches the disk. Best effort:
 * the data is already complete, and some filesystems refuse to fsync a
 * directory, so failures here do not fail the export. */
static void sync_parent_directory(const char *path)
{
    const char *slash = strrchr(path, '/');
    size_t length = slash ? (size_t)(slash - path) : 0;
    char *directory = malloc(length + 2);
    if (!directory) return;
    if (!slash) memcpy(directory, ".", 2);
    else if (length == 0) memcpy(directory, "/", 2);
    else {
        memcpy(directory, path, length);
        directory[length] = '\0';
    }
    int descriptor = open(directory, O_RDONLY);
    free(directory);
    if (descriptor < 0) return;
    fsync(descriptor);
    close(descriptor);
}
#endif

bool simulation_csv_output_commit(CsvOutputFile *output)
{
    if (!output->stream) return false;
    bool ok = fflush(output->stream) == 0 && !ferror(output->stream);
#ifndef _WIN32
    /* Make the bytes durable before the name points at them; otherwise a crash
     * just after rename() could expose an empty file under the final name. */
    if (ok && fsync(fileno(output->stream)) != 0) ok = false;
#endif
    if (fclose(output->stream) != 0) ok = false;
    output->stream = NULL;
#ifndef _WIN32
    /* rename() replaces the destination's directory entry in one step and never
     * writes through it: readers see the old file or the complete new one. */
    if (ok && rename(output->temp_path, output->path) != 0) ok = false;
    if (!ok) {
        int error = errno;
        unlink(output->temp_path);
        errno = error;
    } else {
        sync_parent_directory(output->path);
    }
#endif
    release_output(output);
    return ok;
}

void simulation_csv_output_abort(CsvOutputFile *output)
{
    if (output->stream) fclose(output->stream);
#ifndef _WIN32
    /* Discard only our private temporary; the destination was never touched. */
    if (output->temp_path) unlink(output->temp_path);
#endif
    release_output(output);
}

bool simulation_csv_begin(FILE *stream, const SimulationSession *session)
{
    fprintf(stream, "# solar-lab-v1\n# revision: %s\n# scene: %s\n# integrator: %s\n# dt_seconds: %.17g\n"
        "# velocity_factor: %.17g\n# frame: absolute simulation SI; (x, y, z) = J2000 ecliptic (X, Z, -Y), +y north\n"
        "# initial_energy_j: %.17g\n# energy_normalization_j: %.17g\n",
        solar_build_revision(), session->catalog_experiment ? "catalog" : lesson_name(session->lesson),
        physics_integrator_name(session->clock.integrator),
        simulation_clock_step_seconds(&session->clock), session->velocity_factor,
        session->initial_energy_j, session->energy_scale_j);
    if (session->catalog_experiment) fprintf(stream, "# epoch_jd_tdb: %.1f\n", SOLAR_CATALOG_EPOCH_JD);
    fprintf(stream, "# collision_policy: %s\n", collision_mode_name(session->clock.collision_mode));
    fprintf(stream, "# contact_monitor: %s\n", session->clock.monitor_contact
        ? "on; contact_sphere_crossed=1 marks rows after a step's straight-line drift crossed a contact sphere"
          " (sum of radii; may be a coarse-step artifact); lesson reference errors are then withheld" : "off");
    fputs("time_s,tick,id,name,parent_id,mass_kg,radius_m,mass_quality,radius_quality,x_m,y_m,z_m,"
        "vx_mps,vy_mps,vz_mps,ax_mps2,ay_mps2,az_mps2,total_energy_j,normalized_energy_change,"
        "px_kg_mps,py_kg_mps,pz_kg_mps,lx_kg_m2ps,ly_kg_m2ps,lz_kg_m2ps,com_x_m,com_y_m,com_z_m,contact_sphere_crossed\n", stream);
    return !ferror(stream);
}

static size_t append_csv_bytes(char *buf, size_t pos, size_t cap, const char *src, size_t len)
{
    if (pos >= cap) return pos;
    if (len > cap - pos) len = cap - pos;
    memcpy(buf + pos, src, len);
    return pos + len;
}

static size_t append_csv_quoted(char *buf, size_t pos, size_t cap, const char *text)
{
    if (!text) text = "";
    if (pos < cap) buf[pos++] = '"';
    for (; *text && pos < cap; ++text) {
        if (*text == '"') {
            if (pos + 2 > cap) break;
            buf[pos++] = '"';
        }
        buf[pos++] = *text;
    }
    if (pos < cap) buf[pos++] = '"';
    return pos;
}

static size_t append_csv_double(char *buf, size_t pos, size_t cap, double value)
{
    if (pos < cap) buf[pos++] = ',';
    if (isfinite(value) && pos < cap) {
        char num[32];
        int written = snprintf(num, sizeof(num), "%.17g", value);
        if (written > 0) {
            size_t len = (size_t)written < sizeof(num) ? (size_t)written : sizeof(num) - 1;
            pos = append_csv_bytes(buf, pos, cap, num, len);
        }
    }
    return pos;
}

bool simulation_csv_sample(FILE *stream, const SimulationSession *session)
{
    static const char *const quality[] = {"measured", "estimated", "unknown", "published"};
    _Static_assert(sizeof(quality) / sizeof(quality[0]) == PHYSICAL_PUBLISHED + 1,
        "CSV quality table must cover every PhysicalQuality enumerator");
    PhysicsDiagnostics diagnostics = physics_diagnostics(&session->system);

    /* Format the sample-wide time/tick prefix and 12 shared diagnostic columns
     * once per sample instead of re-formatting them for every body row. */
    char prefix[64];
    int pw = isfinite(session->system.elapsed_seconds)
        ? snprintf(prefix, sizeof(prefix), "%.17g,%llu,",
            session->system.elapsed_seconds, (unsigned long long)session->clock.ticks)
        : snprintf(prefix, sizeof(prefix), ",%llu,",
            (unsigned long long)session->clock.ticks);
    size_t prefix_len = (pw > 0)
        ? ((size_t)pw < sizeof(prefix) ? (size_t)pw : sizeof(prefix) - 1) : 0;

    char diag_suffix[512];
    size_t suffix_len = 0;
    const double shared_diag[] = {
        diagnostics.total_energy_j,
        simulation_session_energy_change(session, &diagnostics),
        diagnostics.momentum_kg_mps.x, diagnostics.momentum_kg_mps.y, diagnostics.momentum_kg_mps.z,
        diagnostics.angular_momentum_kg_m2ps.x, diagnostics.angular_momentum_kg_m2ps.y, diagnostics.angular_momentum_kg_m2ps.z,
        diagnostics.center_of_mass_m.x, diagnostics.center_of_mass_m.y, diagnostics.center_of_mass_m.z
    };
    for (size_t j = 0; j < sizeof(shared_diag) / sizeof(shared_diag[0]); ++j) {
        suffix_len = append_csv_double(diag_suffix, suffix_len, sizeof(diag_suffix), shared_diag[j]);
    }
    if (suffix_len + 3 <= sizeof(diag_suffix)) {
        diag_suffix[suffix_len++] = ',';
        diag_suffix[suffix_len++] = session->clock.contact_tick != 0 ? '1' : '0';
        diag_suffix[suffix_len++] = '\n';
    }

    /* Batch formatted rows into a 16 KiB stack buffer so a 300-body sample
     * issues a handful of fwrite calls instead of ~5,400 locked stdio calls. */
    char out_buf[16384];
    size_t out_len = 0;
    for (size_t i = 0; i < session->system.body_count; ++i) {
        const Body *body = &session->system.bodies[i];
        char row[1024];
        size_t pos = append_csv_bytes(row, 0, sizeof(row), prefix, prefix_len);
        char tmp[64];
        int nw = snprintf(tmp, sizeof(tmp), "%d,", body->id);
        if (nw > 0) pos = append_csv_bytes(row, pos, sizeof(row), tmp, (size_t)nw < sizeof(tmp) ? (size_t)nw : sizeof(tmp) - 1);
        pos = append_csv_quoted(row, pos, sizeof(row), body->name);
        nw = snprintf(tmp, sizeof(tmp), ",%d,", body->parent_id);
        if (nw > 0) pos = append_csv_bytes(row, pos, sizeof(row), tmp, (size_t)nw < sizeof(tmp) ? (size_t)nw : sizeof(tmp) - 1);
        /* Empty physical fields represent unknown or non-finite data; the
         * internal zero mass of a tracer must not become a claimed measured zero. */
        if (body->mass_quality != PHYSICAL_UNKNOWN && isfinite(body->mass_kg)) {
            nw = snprintf(tmp, sizeof(tmp), "%.17g", body->mass_kg);
            if (nw > 0) pos = append_csv_bytes(row, pos, sizeof(row), tmp, (size_t)nw < sizeof(tmp) ? (size_t)nw : sizeof(tmp) - 1);
        }
        if (pos < sizeof(row)) row[pos++] = ',';
        if (body->radius_quality != PHYSICAL_UNKNOWN && isfinite(body->radius_m)) {
            nw = snprintf(tmp, sizeof(tmp), "%.17g", body->radius_m);
            if (nw > 0) pos = append_csv_bytes(row, pos, sizeof(row), tmp, (size_t)nw < sizeof(tmp) ? (size_t)nw : sizeof(tmp) - 1);
        }
        const char *mass_q = body->mass_quality >= 0 && body->mass_quality <= PHYSICAL_PUBLISHED
            ? quality[body->mass_quality] : "unknown";
        const char *radius_q = body->radius_quality >= 0 && body->radius_quality <= PHYSICAL_PUBLISHED
            ? quality[body->radius_quality] : "unknown";
        nw = snprintf(tmp, sizeof(tmp), ",%s,%s", mass_q, radius_q);
        if (nw > 0) pos = append_csv_bytes(row, pos, sizeof(row), tmp, (size_t)nw < sizeof(tmp) ? (size_t)nw : sizeof(tmp) - 1);

        const double ax = body->fixed ? 0.0 : body->acceleration_mps2.x;
        const double ay = body->fixed ? 0.0 : body->acceleration_mps2.y;
        const double az = body->fixed ? 0.0 : body->acceleration_mps2.z;
        const double px = body->position_m.x, py = body->position_m.y, pz = body->position_m.z;
        const double vx = body->velocity_mps.x, vy = body->velocity_mps.y, vz = body->velocity_mps.z;
        if (isfinite(px) && isfinite(py) && isfinite(pz) &&
            isfinite(vx) && isfinite(vy) && isfinite(vz) &&
            isfinite(ax) && isfinite(ay) && isfinite(az)) {
            char kin[320];
            int kw = snprintf(kin, sizeof(kin),
                ",%.17g,%.17g,%.17g,%.17g,%.17g,%.17g,%.17g,%.17g,%.17g",
                px, py, pz, vx, vy, vz, ax, ay, az);
            if (kw > 0) pos = append_csv_bytes(row, pos, sizeof(row), kin, (size_t)kw < sizeof(kin) ? (size_t)kw : sizeof(kin) - 1);
        } else {
            const double values[] = {px, py, pz, vx, vy, vz, ax, ay, az};
            for (size_t j = 0; j < sizeof(values) / sizeof(values[0]); ++j) {
                pos = append_csv_double(row, pos, sizeof(row), values[j]);
            }
        }
        pos = append_csv_bytes(row, pos, sizeof(row), diag_suffix, suffix_len);
        if (out_len + pos > sizeof(out_buf)) {
            if (out_len > 0) {
                fwrite(out_buf, 1, out_len, stream);
                out_len = 0;
            }
            if (pos > sizeof(out_buf)) {
                fwrite(row, 1, pos, stream);
                continue;
            }
        }
        memcpy(out_buf + out_len, row, pos);
        out_len += pos;
    }
    if (out_len > 0) fwrite(out_buf, 1, out_len, stream);
    return !ferror(stream);
}
