/* copy.c - the copy engine.
 *
 * Safety rules:
 *  - each file is written to a temporary name (.bscopy-N.part) in the target
 *    folder, flushed with fsync, given the source's times, then renamed: a
 *    power cut or an unplugged drive never leaves a half file under the
 *    real name;
 *  - a cancelled or failed file's temporary file is removed;
 *  - errors on the destination that affect everything (full, removed,
 *    read-only, I/O error) stop the copy; errors of single files (a name the
 *    file system does not allow, an unreadable source file) are listed and
 *    the copy goes on. */
#include "copy.h"
#include "browse.h"
#include "util.h"

#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/eventfd.h>
#include <sys/stat.h>
#include <unistd.h>

#define CHUNK (1024 * 1024)
#define MAX_ERRORS 500

typedef struct {
    char *rel;    /* path relative to src_dir, starts with names[top] */
    int top;      /* index into job.names */
    int is_dir;
    uint64_t size;
    struct timespec atime, mtime;
} item_t;

static struct {
    pthread_mutex_t mu;
    int efd;
    pthread_t th;
    int th_live;
    volatile int cancel;
    copy_job_t job;
    item_t *items;
    int nitems, cap;
    copy_status_t st;
    char **errs;
    int nerrs;
    int64_t last_event, last_speed_t;
    uint64_t last_speed_bytes;
    unsigned tmp_seq;
} C = { .mu = PTHREAD_MUTEX_INITIALIZER, .efd = -1 };

void copy_init(void)
{
    if (C.efd < 0)
        C.efd = eventfd(0, EFD_NONBLOCK | EFD_CLOEXEC);
}

int copy_event_fd(void)
{
    return C.efd;
}

void copy_take_event(void)
{
    uint64_t v;
    if (C.efd >= 0)
        while (read(C.efd, &v, sizeof v) == (ssize_t)sizeof v)
            ;
}

static void notify(int force)
{
    int64_t now = now_ms();
    if (!force && now - C.last_event < 100)
        return;
    C.last_event = now;
    uint64_t one = 1;
    if (C.efd >= 0 && write(C.efd, &one, sizeof one) < 0) {
        /* counter full: the UI is behind anyway */
    }
}

static void set_state(int s)
{
    pthread_mutex_lock(&C.mu);
    C.st.state = s;
    pthread_mutex_unlock(&C.mu);
    notify(1);
}

static void add_error(const char *rel, const char *why)
{
    pthread_mutex_lock(&C.mu);
    C.st.errors++;
    if (C.nerrs < MAX_ERRORS) {
        C.errs = xrealloc(C.errs, (size_t)(C.nerrs + 1) * sizeof *C.errs);
        C.errs[C.nerrs++] = xasprintf("%s: %s", rel, why);
    }
    pthread_mutex_unlock(&C.mu);
    LOG("copy: %s: %s", rel, why);
}

static void free_job(void)
{
    for (int i = 0; i < C.job.nnames; i++)
        free(C.job.names[i]);
    free(C.job.names);
    C.job.names = NULL;
    C.job.nnames = 0;
    for (int i = 0; i < C.nitems; i++)
        free(C.items[i].rel);
    free(C.items);
    C.items = NULL;
    C.nitems = C.cap = 0;
    for (int i = 0; i < C.nerrs; i++)
        free(C.errs[i]);
    free(C.errs);
    C.errs = NULL;
    C.nerrs = 0;
}

static void join_worker(void)
{
    if (C.th_live) {
        pthread_join(C.th, NULL);
        C.th_live = 0;
    }
}

/* ------------------------------------------------------------------ scan */

/* entries that are never copied: BSCopy's partial files, Windows' system
 * folders, ext4's lost+found */
static int skip_always(const char *nm)
{
    return !strncmp(nm, PART_PREFIX, strlen(PART_PREFIX)) || !strcasecmp(nm, "System Volume Information") ||
           !strcasecmp(nm, "$RECYCLE.BIN") || !strcmp(nm, "lost+found");
}

static void add_item(const char *rel, int top, const struct stat *st)
{
    if (C.nitems == C.cap) {
        C.cap = C.cap ? C.cap * 2 : 256;
        C.items = xrealloc(C.items, (size_t)C.cap * sizeof *C.items);
    }
    item_t *it = &C.items[C.nitems++];
    it->rel = xstrdup(rel);
    it->top = top;
    it->is_dir = S_ISDIR(st->st_mode);
    it->size = it->is_dir ? 0 : (uint64_t)st->st_size;
    it->atime = st->st_atim;
    it->mtime = st->st_mtim;

    pthread_mutex_lock(&C.mu);
    if (it->is_dir) {
        C.st.dirs_total++;
    } else {
        C.st.files_total++;
        if (C.job.fat32 && it->size > FAT32_MAX_FILE)
            C.st.too_big++;
        else
            C.st.bytes_total += it->size;
    }
    pthread_mutex_unlock(&C.mu);
    notify(0);
}

static void walk(const char *rel, int top)
{
    if (C.cancel)
        return;
    char *path = xasprintf("%s/%s", C.job.src_dir, rel);
    struct stat st;
    if (stat(path, &st) < 0) {
        add_error(rel, strerror(errno));
        free(path);
        return;
    }
    if (!S_ISDIR(st.st_mode) && !S_ISREG(st.st_mode)) {
        free(path);
        return;
    }
    add_item(rel, top, &st);
    if (S_ISDIR(st.st_mode)) {
        DIR *d = opendir(path);
        if (!d) {
            add_error(rel, strerror(errno));
        } else {
            /* children in natural order, so the copy runs in the order shown */
            char **names = NULL;
            int n = 0;
            struct dirent *de;
            while ((de = readdir(d))) {
                if (!strcmp(de->d_name, ".") || !strcmp(de->d_name, "..") || skip_always(de->d_name))
                    continue;
                names = xrealloc(names, (size_t)(n + 1) * sizeof *names);
                names[n++] = xstrdup(de->d_name);
            }
            closedir(d);
            for (int i = 1; i < n; i++) /* insertion sort: folders are small */
                for (int j = i; j > 0 && natcmp(names[j - 1], names[j]) > 0; j--) {
                    char *t = names[j];
                    names[j] = names[j - 1];
                    names[j - 1] = t;
                }
            for (int i = 0; i < n; i++) {
                char *child = xasprintf("%s/%s", rel, names[i]);
                walk(child, top);
                free(child);
                free(names[i]);
            }
            free(names);
        }
    }
    free(path);
}

static void *scan_main(void *arg)
{
    (void)arg;
    char rs[PATH_MAX], rd[PATH_MAX];
    int under = 0;
    if (realpath(C.job.src_dir, rs) && realpath(C.job.dst_dir, rd)) {
        for (int i = 0; i < C.job.nnames && !under; i++) {
            char *p = xasprintf("%s/%s", rs, C.job.names[i]);
            under = path_is_under(rd, p);
            free(p);
        }
        if (!strcmp(rs, rd)) {
            pthread_mutex_lock(&C.mu);
            snprintf(C.st.fatal, sizeof C.st.fatal, "The source and destination are the same folder.");
            pthread_mutex_unlock(&C.mu);
        }
    }
    if (under) {
        pthread_mutex_lock(&C.mu);
        snprintf(C.st.fatal, sizeof C.st.fatal, "Cannot copy a folder into itself.");
        pthread_mutex_unlock(&C.mu);
    }
    for (int i = 0; i < C.job.nnames && !C.cancel; i++)
        walk(C.job.names[i], i);
    if (C.cancel) {
        set_state(CS_IDLE);
        return NULL;
    }
    LOG("copy: counted %d files, %d folders, %llu bytes (%d too big for FAT32)", C.st.files_total, C.st.dirs_total,
        (unsigned long long)C.st.bytes_total, C.st.too_big);
    set_state(CS_READY);
    return NULL;
}

int copy_prepare(const copy_job_t *job)
{
    if (C.st.state != CS_IDLE)
        return -1;
    join_worker();
    free_job();
    C.job = *job;
    C.job.names = xcalloc((size_t)job->nnames + 1, sizeof *C.job.names);
    for (int i = 0; i < job->nnames; i++)
        C.job.names[i] = xstrdup(job->names[i]);
    memset(&C.st, 0, sizeof C.st);
    C.cancel = 0;
    C.st.state = CS_SCANNING;
    if (pthread_create(&C.th, NULL, scan_main, NULL) != 0) {
        C.st.state = CS_IDLE;
        return -1;
    }
    C.th_live = 1;
    return 0;
}

void copy_set_options(int conflict, int verify)
{
    C.job.conflict = conflict;
    C.job.verify = verify;
}

/* ------------------------------------------------------------------ copy */

typedef struct {
    uint64_t h;
} fnv_t;

static void fnv_update(fnv_t *f, const unsigned char *p, size_t n)
{
    uint64_t h = f->h;
    for (size_t i = 0; i < n; i++) {
        h ^= p[i];
        h *= 1099511628211ULL;
    }
    f->h = h;
}

/* errors on the destination that make every further file fail */
static int fatal_errno(int e)
{
    return e == ENOSPC || e == EDQUOT || e == EROFS || e == EIO || e == ENODEV || e == ENXIO || e == ESHUTDOWN;
}

static const char *why(int e)
{
    switch (e) {
    case ENOSPC:
    case EDQUOT: return "the destination drive is full";
    case EROFS: return "the destination drive is read-only";
    case EIO: return "read/write error (damaged or removed drive)";
    case ENODEV:
    case ENXIO:
    case ESHUTDOWN: return "the drive was removed";
    case EINVAL: return "this name is not allowed on the destination drive";
    case ENAMETOOLONG: return "the name is too long for the destination drive";
    case EFBIG: return "the file is too large for the destination drive";
    default: return strerror(e);
    }
}

static void stop_fatal(const char *what, int e)
{
    pthread_mutex_lock(&C.mu);
    if (!C.st.fatal[0])
        snprintf(C.st.fatal, sizeof C.st.fatal, "%s%s%s", what ? what : "", what ? ": " : "", why(e));
    pthread_mutex_unlock(&C.mu);
    C.cancel = 2;
}

static void progress(uint64_t add)
{
    int64_t now = now_ms();
    pthread_mutex_lock(&C.mu);
    C.st.bytes_done += add;
    if (now - C.last_speed_t >= 500) {
        double inst = (double)(C.st.bytes_done - C.last_speed_bytes) * 1000.0 / (double)(now - C.last_speed_t);
        C.st.speed = C.st.speed > 0 ? C.st.speed * 0.7 + inst * 0.3 : inst;
        C.last_speed_t = now;
        C.last_speed_bytes = C.st.bytes_done;
    }
    pthread_mutex_unlock(&C.mu);
    notify(0);
}

static int exists(const char *p)
{
    struct stat st;
    return lstat(p, &st) == 0;
}

/* "dir/name.ext" -> "dir/name (2).ext" (first free number) */
static char *unique_name(const char *dir, const char *name, int is_dir)
{
    const char *dot = is_dir ? NULL : strrchr(name, '.');
    if (dot == name)
        dot = NULL;
    size_t stem = dot ? (size_t)(dot - name) : strlen(name);
    for (int k = 2; k < 100000; k++) {
        char *p = xasprintf("%s/%.*s (%d)%s", dir, (int)stem, name, k, dot ? dot : "");
        if (!exists(p))
            return p;
        free(p);
    }
    return xasprintf("%s/%s", dir, name);
}

/* copies one file; returns 0 ok, 1 skipped/failed (listed), -1 stop */
static int copy_file(const item_t *it, const char *src, const char *dst)
{
    static unsigned char *buf;
    if (!buf)
        buf = xmalloc(CHUNK);

    int sfd = open(src, O_RDONLY | O_CLOEXEC);
    if (sfd < 0) {
        if (access(C.job.src_dir, F_OK) < 0) {
            stop_fatal("The source drive was removed", ENODEV);
            return -1;
        }
        add_error(it->rel, strerror(errno));
        return 1;
    }
    posix_fadvise(sfd, 0, 0, POSIX_FADV_SEQUENTIAL);

    char *dir = path_dirname_dup(dst);
    char *tmp = xasprintf("%s/" PART_PREFIX "%u.part", dir, ++C.tmp_seq);
    int dfd = open(tmp, O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, 0644);
    if (dfd < 0) {
        int e = errno;
        close(sfd);
        free(tmp);
        free(dir);
        if (fatal_errno(e) || access(C.job.dst_dir, F_OK) < 0) {
            stop_fatal(NULL, e);
            return -1;
        }
        add_error(it->rel, why(e));
        return 1;
    }
    free(dir);

    fnv_t hs = { 1469598103934665603ULL };
    uint64_t left = it->size, copied = 0;
    int rc = 0;
    for (;;) {
        if (C.cancel) {
            rc = -1;
            break;
        }
        ssize_t r = read(sfd, buf, CHUNK);
        if (r < 0) {
            if (errno == EINTR)
                continue;
            add_error(it->rel, errno == EIO ? "read error on the source drive" : strerror(errno));
            rc = 1;
            break;
        }
        if (r == 0)
            break;
        if (C.job.verify)
            fnv_update(&hs, buf, (size_t)r);
        for (ssize_t off = 0; off < r;) {
            ssize_t w = write(dfd, buf + off, (size_t)(r - off));
            if (w < 0 && errno == EINTR)
                continue;
            if (w <= 0) {
                int e = w < 0 ? errno : ENOSPC;
                if (fatal_errno(e) || e == EFBIG) {
                    if (e == EFBIG)
                        add_error(it->rel, why(e));
                    else
                        stop_fatal(NULL, e);
                    rc = e == EFBIG ? 1 : -1;
                } else {
                    add_error(it->rel, why(e));
                    rc = 1;
                }
                break;
            }
            off += w;
        }
        if (rc)
            break;
        copied += (uint64_t)r;
        progress((uint64_t)r);
        if (left >= (uint64_t)r)
            left -= (uint64_t)r;
    }
    close(sfd);

    if (rc == 0 && fsync(dfd) < 0) {
        stop_fatal(NULL, errno);
        rc = -1;
    }
    if (rc == 0) {
        struct timespec ts[2] = { it->atime, it->mtime };
        futimens(dfd, ts);
        posix_fadvise(dfd, 0, 0, POSIX_FADV_DONTNEED); /* verify reads the drive, not the cache */
    }
    if (close(dfd) < 0 && rc == 0) {
        stop_fatal(NULL, errno);
        rc = -1;
    }
    if (rc == 0 && rename(tmp, dst) < 0) {
        int e = errno;
        if (fatal_errno(e)) {
            stop_fatal(NULL, e);
            rc = -1;
        } else {
            add_error(it->rel, why(e));
            rc = 1;
        }
    }
    if (rc != 0) {
        unlink(tmp);
        free(tmp);
        /* bytes of a file that was not copied still count as handled */
        if (rc == 1 && it->size > copied)
            progress(it->size - copied);
        return rc;
    }
    free(tmp);

    if (C.job.verify) {
        pthread_mutex_lock(&C.mu);
        C.st.verifying = 1;
        pthread_mutex_unlock(&C.mu);
        notify(1);
        fnv_t hd = { 1469598103934665603ULL };
        int vfd = open(dst, O_RDONLY | O_CLOEXEC);
        int bad = vfd < 0;
        if (vfd >= 0) {
            posix_fadvise(vfd, 0, 0, POSIX_FADV_DONTNEED);
            ssize_t r;
            while ((r = read(vfd, buf, CHUNK)) > 0 && !C.cancel)
                fnv_update(&hd, buf, (size_t)r);
            bad = r < 0;
            close(vfd);
        }
        pthread_mutex_lock(&C.mu);
        C.st.verifying = 0;
        pthread_mutex_unlock(&C.mu);
        if (C.cancel)
            return -1;
        if (bad || hd.h != hs.h) {
            add_error(it->rel, "verification failed: the copy differs from the original");
            unlink(dst);
            return 1;
        }
    }
    return 0;
}

static void count_done(int copied, int skipped)
{
    pthread_mutex_lock(&C.mu);
    C.st.files_done++;
    if (copied)
        C.st.files_copied++;
    if (skipped)
        C.st.files_skipped++;
    pthread_mutex_unlock(&C.mu);
    notify(0);
}

static void *copy_main(void *arg)
{
    (void)arg;
    const copy_job_t *j = &C.job;
    /* where each selected entry goes (Keep both: a new name if it exists) */
    char **topdst = xcalloc((size_t)j->nnames + 1, sizeof *topdst);
    int *topskip = xcalloc((size_t)j->nnames + 1, sizeof *topskip);
    for (int i = 0; i < j->nnames; i++) {
        char *src = xasprintf("%s/%s", j->src_dir, j->names[i]);
        char *dst = xasprintf("%s/%s", j->dst_dir, j->names[i]);
        struct stat ss, ds;
        int sdir = stat(src, &ss) == 0 && S_ISDIR(ss.st_mode);
        if (lstat(dst, &ds) == 0) {
            int ddir = S_ISDIR(ds.st_mode);
            if (j->conflict == CONFLICT_KEEP_BOTH || (sdir != ddir && j->conflict == CONFLICT_REPLACE)) {
                free(dst);
                dst = unique_name(j->dst_dir, j->names[i], sdir);
            } else if (sdir != ddir) {
                topskip[i] = 1; /* Skip: a file and a folder with the same name */
            }
        }
        topdst[i] = dst;
        free(src);
    }

    const char *skip_under = NULL; /* a folder that could not be created */
    for (int k = 0; k < C.nitems && !C.cancel; k++) {
        const item_t *it = &C.items[k];
        if (skip_under && path_is_under(it->rel, skip_under)) {
            if (!it->is_dir) {
                progress(it->size);
                count_done(0, 1);
            }
            continue;
        }
        skip_under = NULL;
        if (topskip[it->top]) {
            if (!it->is_dir) {
                progress(it->size);
                count_done(0, 1);
            }
            continue;
        }
        const char *rest = it->rel + strlen(j->names[it->top]);
        char *src = xasprintf("%s/%s", j->src_dir, it->rel);
        char *dst = xasprintf("%s%s", topdst[it->top], rest);
        pthread_mutex_lock(&C.mu);
        str_copy(C.st.current, sizeof C.st.current, it->rel);
        pthread_mutex_unlock(&C.mu);

        if (it->is_dir) {
            if (mkdir(dst, 0755) < 0) {
                int e = errno;
                struct stat st;
                if (!(e == EEXIST && stat(dst, &st) == 0 && S_ISDIR(st.st_mode))) {
                    if (fatal_errno(e)) {
                        stop_fatal(NULL, e);
                    } else {
                        add_error(it->rel, why(e));
                        skip_under = it->rel;
                    }
                }
            }
        } else if (j->fat32 && it->size > FAT32_MAX_FILE) {
            add_error(it->rel, "larger than 4 GB: FAT32 drives cannot store it");
            count_done(0, 0);
        } else if (exists(dst) && j->conflict == CONFLICT_SKIP) {
            progress(it->size);
            count_done(0, 1);
        } else {
            if (exists(dst) && j->conflict == CONFLICT_KEEP_BOTH) {
                char *d = path_dirname_dup(dst);
                char *u = unique_name(d, path_basename(dst), 0);
                free(d);
                free(dst);
                dst = u;
            }
            int r = copy_file(it, src, dst);
            if (r >= 0)
                count_done(r == 0, 0);
        }
        free(src);
        free(dst);
    }
    for (int i = 0; i < j->nnames; i++)
        free(topdst[i]);
    free(topdst);
    free(topskip);

    sync();
    pthread_mutex_lock(&C.mu);
    C.st.cancelled = C.cancel == 1;
    C.st.t_end = now_ms();
    C.st.current[0] = 0;
    pthread_mutex_unlock(&C.mu);
    LOG("copy: finished: %d copied, %d skipped, %d errors%s%s%s", C.st.files_copied, C.st.files_skipped,
        C.st.errors, C.st.cancelled ? " (cancelled)" : "", C.st.fatal[0] ? " - stopped: " : "", C.st.fatal);
    set_state(CS_DONE);
    return NULL;
}

int copy_go(void)
{
    if (C.st.state != CS_READY)
        return -1;
    join_worker();
    C.cancel = 0;
    pthread_mutex_lock(&C.mu);
    C.st.state = CS_COPYING;
    C.st.t_start = C.last_speed_t = now_ms();
    C.last_speed_bytes = 0;
    /* files that could not be read while counting stay in the error list */
    pthread_mutex_unlock(&C.mu);
    if (pthread_create(&C.th, NULL, copy_main, NULL) != 0) {
        C.st.state = CS_READY;
        return -1;
    }
    C.th_live = 1;
    notify(1);
    return 0;
}

void copy_cancel(void)
{
    switch (C.st.state) {
    case CS_SCANNING:
        C.cancel = 1;
        join_worker();
        C.st.state = CS_IDLE;
        break;
    case CS_READY:
        join_worker();
        C.st.state = CS_IDLE;
        break;
    case CS_COPYING:
        C.cancel = 1;
        break;
    }
}

void copy_get_status(copy_status_t *st)
{
    pthread_mutex_lock(&C.mu);
    *st = C.st;
    pthread_mutex_unlock(&C.mu);
}

int copy_error_lines(const char *const **lines)
{
    *lines = (const char *const *)C.errs;
    return C.nerrs;
}

void copy_reset(void)
{
    if (C.st.state == CS_COPYING || C.st.state == CS_SCANNING)
        return;
    join_worker();
    free_job();
    memset(&C.st, 0, sizeof C.st);
    C.st.state = CS_IDLE;
}

void copy_wait(void)
{
    join_worker();
}
