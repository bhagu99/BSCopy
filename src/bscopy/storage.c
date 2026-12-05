/* storage.c - drives under /media, free space and drive actions */
#include "storage.h"
#include "util.h"

#include <errno.h>
#include <fcntl.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/statvfs.h>
#include <sys/wait.h>
#include <unistd.h>

#define MAX_STATIC 8
#define HELPER "/usr/lib/bscopy/storage"

static struct {
    int appliance;
    int mounts_fd;
    char statics[MAX_STATIC][DRIVE_PATH];
    int nstatic;
} S = { .mounts_fd = -1 };

int storage_init(int appliance)
{
    S.appliance = appliance;
    if (appliance)
        S.mounts_fd = open("/proc/self/mounts", O_RDONLY | O_CLOEXEC);
    return 0;
}

void storage_add_static(const char *dir)
{
    if (S.nstatic < MAX_STATIC)
        str_copy(S.statics[S.nstatic++], DRIVE_PATH, dir);
}

int storage_fd(void)
{
    return S.mounts_fd;
}

/* /proc/mounts escapes space, tab, newline and backslash as \ooo */
static void unescape(char *s)
{
    char *o = s;
    while (*s) {
        if (s[0] == '\\' && s[1] >= '0' && s[1] <= '7' && s[2] >= '0' && s[2] <= '7' && s[3] >= '0' &&
            s[3] <= '7') {
            *o++ = (char)((s[1] - '0') * 64 + (s[2] - '0') * 8 + (s[3] - '0'));
            s += 4;
        } else {
            *o++ = *s++;
        }
    }
    *o = 0;
}

void storage_space(drive_t *d)
{
    struct statvfs v;
    if (statvfs(d->dir, &v) == 0) {
        d->total = (uint64_t)v.f_blocks * v.f_frsize;
        d->avail = (uint64_t)v.f_bavail * v.f_frsize;
    }
}

static int cmp_drive(const void *a, const void *b)
{
    return natcmp(((const drive_t *)a)->label, ((const drive_t *)b)->label);
}

int storage_scan(drive_t *out, int max)
{
    int n = 0;
    for (int i = 0; i < S.nstatic && n < max; i++) {
        drive_t *d = &out[n];
        memset(d, 0, sizeof *d);
        str_copy(d->dir, sizeof d->dir, S.statics[i]);
        str_copy(d->label, sizeof d->label, path_basename(S.statics[i]));
        str_copy(d->fstype, sizeof d->fstype, "folder");
        d->rw = access(d->dir, W_OK) == 0;
        d->is_static = 1;
        storage_space(d);
        n++;
    }
    if (S.appliance) {
        FILE *f = fopen("/proc/self/mounts", "re");
        char line[1024];
        while (f && n < max && fgets(line, sizeof line, f)) {
            char dev[256], dir[512], type[64], opts[512];
            if (sscanf(line, "%255s %511s %63s %511s", dev, dir, type, opts) != 4)
                continue;
            unescape(dir);
            if (strncmp(dir, "/media/", 7) != 0 || !dir[7] || strchr(dir + 7, '/'))
                continue;
            drive_t *d = &out[n];
            memset(d, 0, sizeof *d);
            str_copy(d->dir, sizeof d->dir, dir);
            str_copy(d->label, sizeof d->label, dir + 7);
            str_copy(d->dev, sizeof d->dev, dev);
            str_copy(d->fstype, sizeof d->fstype, type);
            d->rw = strncmp(opts, "rw", 2) == 0 && (opts[2] == ',' || opts[2] == 0);
            storage_space(d);
            n++;
        }
        if (f)
            fclose(f);
    }
    qsort(out, (size_t)n, sizeof *out, cmp_drive);
    return n;
}

const char *storage_fs_name(const char *t)
{
    if (!strcmp(t, "vfat") || !strcmp(t, "msdos"))
        return "FAT32";
    if (!strcmp(t, "exfat"))
        return "exFAT";
    if (!strcmp(t, "ntfs3") || !strcmp(t, "ntfs"))
        return "NTFS";
    if (!strcmp(t, "hfsplus"))
        return "HFS+";
    if (!strcmp(t, "folder"))
        return "Folder";
    return t;
}

int storage_action(const char *action, const drive_t *d, char *msg, size_t n)
{
    if (msg && n)
        msg[0] = 0;
    if (!S.appliance || (d && d->is_static))
        return 0; /* desktop testing: folders are always writable */

    const char *helper = getenv("BSCOPY_STORAGE_HELPER") ? getenv("BSCOPY_STORAGE_HELPER") : HELPER;
    int p[2];
    if (pipe(p) < 0)
        return -1;
    pid_t pid = fork();
    if (pid < 0) {
        close(p[0]);
        close(p[1]);
        return -1;
    }
    if (pid == 0) {
        dup2(p[1], 1);
        close(p[0]);
        close(p[1]);
        /* the parent blocks termination signals (signalfd): unblock them */
        sigset_t none;
        sigemptyset(&none);
        sigprocmask(SIG_SETMASK, &none, NULL);
        execl(helper, helper, action, d ? d->dir : "", (char *)NULL);
        _exit(127);
    }
    close(p[1]);
    char buf[512];
    size_t got = 0;
    ssize_t r;
    while (got < sizeof buf - 1 && (r = read(p[0], buf + got, sizeof buf - 1 - got)) != 0) {
        if (r < 0) {
            if (errno == EINTR)
                continue;
            break;
        }
        got += (size_t)r;
    }
    buf[got] = 0;
    close(p[0]);
    int status = 0;
    while (waitpid(pid, &status, 0) < 0 && errno == EINTR)
        ;
    int ok = WIFEXITED(status) && WEXITSTATUS(status) == 0;
    char *nl = strchr(buf, '\n');
    if (nl)
        *nl = 0;
    if (!ok && msg && n)
        snprintf(msg, n, "%s", buf[0] ? buf : "The drive did not respond.");
    LOG("storage: %s %s -> %s %s", action, d ? d->dir : "", ok ? "ok" : "failed", buf);
    return ok ? 0 : -1;
}
