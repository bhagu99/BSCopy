/* storage.c - drives under /media, free space and drive actions */
#include "storage.h"
#include "util.h"

#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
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
    if (d->state != DS_READY || !d->dir[0])
        return;
    struct statvfs v;
    if (statvfs(d->dir, &v) == 0) {
        d->total = (uint64_t)v.f_blocks * v.f_frsize;
        d->avail = (uint64_t)v.f_bavail * v.f_frsize;
    }
}

/* ------------------------------------------------------------ disks (sysfs) */

#define SYS_BLOCK "/sys/class/block"
#define DRIVE_STATUS "/run/bscopy/drives"

static void trim(char *s)
{
    size_t n = strlen(s);
    while (n && (s[n - 1] == ' ' || s[n - 1] == '\n' || s[n - 1] == '\t'))
        s[--n] = 0;
    size_t k = 0;
    while (s[k] == ' ' || s[k] == '\t')
        k++;
    if (k)
        memmove(s, s + k, n - k + 1);
}

static int sys_read(char *buf, size_t n, const char *fmt, const char *name)
{
    char path[160];
    snprintf(path, sizeof path, fmt, name);
    buf[0] = 0;
    if (read_small_file(path, buf, n) < 0)
        return -1;
    trim(buf);
    return 0;
}

static uint64_t sys_sectors(const char *name)
{
    char b[32];
    if (sys_read(b, sizeof b, SYS_BLOCK "/%s/size", name) < 0)
        return 0;
    return strtoull(b, NULL, 10) * 512u;
}

/* sda1 -> disk "sda", partition 1; sda -> disk "sda", partition 0 */
static void disk_info(drive_t *d, const char *name)
{
    char b[64], vendor[32], model[48];
    d->partno = 0;
    str_copy(d->disk, sizeof d->disk, name);
    if (sys_read(b, sizeof b, SYS_BLOCK "/%s/partition", name) == 0) {
        d->partno = atoi(b);
        size_t k = strlen(d->disk);
        while (k && d->disk[k - 1] >= '0' && d->disk[k - 1] <= '9')
            d->disk[--k] = 0;
    }
    d->disk_size = sys_sectors(d->disk);
    sys_read(vendor, sizeof vendor, SYS_BLOCK "/%s/device/vendor", d->disk);
    sys_read(model, sizeof model, SYS_BLOCK "/%s/device/model", d->disk);
    /* "Generic", "USB", "ATA" say nothing; a model that repeats the vendor
     * does not need it twice */
    if (vendor[0] && strcasecmp(vendor, "Generic") && strcasecmp(vendor, "USB") && strcasecmp(vendor, "ATA") &&
        strncasecmp(model, vendor, strlen(vendor)))
        snprintf(d->model, sizeof d->model, "%s %s", vendor, model);
    else
        str_copy(d->model, sizeof d->model, model[0] ? model : "USB drive");
    trim(d->model);
}

static int is_partitioned_disk(const char *name)
{
    char path[160];
    struct stat st;
    snprintf(path, sizeof path, SYS_BLOCK "/%s/partition", name);
    if (stat(path, &st) == 0)
        return 0; /* a partition */
    DIR *dir;
    snprintf(path, sizeof path, SYS_BLOCK "/%s", name);
    if (!(dir = opendir(path)))
        return 0;
    struct dirent *de;
    size_t n = strlen(name);
    int found = 0;
    while (!found && (de = readdir(dir)))
        found = !strncmp(de->d_name, name, n) && de->d_name[n] >= '0' && de->d_name[n] <= '9';
    closedir(dir);
    return found;
}

/* partitions that are plugged in but not mounted: the automount worker
 * leaves "state|TYPE|LABEL" in /run/bscopy/drives/<dev> */
static int scan_pending(drive_t *out, int n, int max)
{
    DIR *dir = opendir(SYS_BLOCK);
    if (!dir)
        return n;
    struct dirent *de;
    while (n < max && (de = readdir(dir))) {
        const char *name = de->d_name;
        if (strncmp(name, "sd", 2) || strlen(name) >= 16 || is_partitioned_disk(name))
            continue;
        char dev[64];
        snprintf(dev, sizeof dev, "/dev/%s", name);
        int mounted = 0;
        for (int i = 0; i < n && !mounted; i++)
            mounted = !strcmp(out[i].dev, dev);
        if (mounted)
            continue;
        char line[192], path[96];
        snprintf(path, sizeof path, DRIVE_STATUS "/%s", name);
        if (read_small_file(path, line, sizeof line) < 0)
            continue; /* not handled yet, or ejected */
        line[strcspn(line, "\n")] = 0;
        char *type = strchr(line, '|');
        char *label = type ? strchr(type + 1, '|') : NULL;
        if (!type || !label)
            continue;
        *type++ = 0;
        *label++ = 0;
        int wait = !strcmp(line, "wait") || !strcmp(line, "mount");
        if (!wait && strcmp(line, "fail"))
            continue; /* "nofs": nothing to show */

        drive_t *d = &out[n];
        memset(d, 0, sizeof *d);
        str_copy(d->dev, sizeof d->dev, dev);
        str_copy(d->fstype, sizeof d->fstype, type);
        disk_info(d, name);
        d->total = sys_sectors(name);
        if (d->total < 1024 * 1024)
            continue; /* extended-partition stub */
        if (label[0])
            str_copy(d->label, sizeof d->label, label);
        else if (d->partno)
            snprintf(d->label, sizeof d->label, "Partition %d", d->partno);
        else
            str_copy(d->label, sizeof d->label, d->model);
        d->state = wait ? DS_WAIT : DS_FAILED;
        if (!strcmp(line, "wait"))
            str_copy(d->note, sizeof d->note, "Starting the drive\xE2\x80\xA6");
        else if (wait)
            snprintf(d->note, sizeof d->note, "Opening %s\xE2\x80\xA6", storage_fs_name(type));
        else if (type[0])
            snprintf(d->note, sizeof d->note, "Cannot open (%s)", storage_fs_name(type));
        else
            str_copy(d->note, sizeof d->note, "Cannot read this drive");
        n++;
    }
    closedir(dir);
    return n;
}

static int cmp_drive(const void *a, const void *b)
{
    const drive_t *x = a, *y = b;
    if (x->is_static != y->is_static)
        return y->is_static - x->is_static; /* --media folders first */
    if (x->is_static)
        return natcmp(x->label, y->label);
    int c = natcmp(x->disk, y->disk);
    if (c)
        return c;
    if (x->partno != y->partno)
        return x->partno - y->partno;
    return natcmp(x->label, y->label);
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
            if (!strncmp(dev, "/dev/", 5))
                disk_info(d, dev + 5);
            storage_space(d);
            n++;
        }
        if (f)
            fclose(f);
        n = scan_pending(out, n, max);
    }
    qsort(out, (size_t)n, sizeof *out, cmp_drive);
    /* partitions per disk, for "Partition 2 of 2" */
    for (int i = 0; i < n; i++) {
        out[i].nparts = 0;
        for (int k = 0; k < n && out[i].disk[0]; k++)
            out[i].nparts += !strcmp(out[i].disk, out[k].disk);
    }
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
