/* storage.h - drives mounted under /media (or given with --media), their
 *             space, and drive actions (writable, read-only, eject). */
#ifndef BSC_STORAGE_H
#define BSC_STORAGE_H

#include <stddef.h>
#include <stdint.h>

#define DRIVE_PATH 256

/* drive_t.state */
enum {
    DS_READY,   /* mounted: can be browsed and copied to */
    DS_WAIT,    /* plugged in, being started or mounted */
    DS_FAILED,  /* plugged in, cannot be used (note says why) */
};

typedef struct {
    char dir[DRIVE_PATH]; /* mount point, e.g. /media/SANDISK */
    char label[64];       /* shown name */
    char dev[64];         /* /dev/sda1 ("" for --media folders) */
    char fstype[16];      /* vfat, exfat, ntfs3, ext4, ... */
    uint64_t total, avail;
    int rw;               /* mounted writable right now */
    int is_static;        /* a --media folder (desktop testing) */
    int state;            /* DS_* (DS_WAIT/DS_FAILED have no dir) */
    char note[64];        /* DS_WAIT/DS_FAILED: what is happening */
    /* the physical device ("" for --media folders) */
    char disk[16];        /* sda */
    char model[48];       /* "Seagate Expansion" */
    uint64_t disk_size;   /* bytes */
    int partno;           /* partition number, 0 = whole disk */
    int nparts;           /* partitions of this disk in the list */
} drive_t;

/* appliance = 1: drives come from /proc/self/mounts and actions run the
 * helper script; 0: only --media folders, actions succeed without doing
 * anything. */
int storage_init(int appliance);
void storage_add_static(const char *dir);
/* poll() this fd for POLLPRI: the mount table changed */
int storage_fd(void);
/* fills out[] (at most max): mounted drives, and partitions still being
 * mounted or unusable, grouped by disk in partition order; returns the
 * count */
int storage_scan(drive_t *out, int max);
/* updates total/avail of one drive */
void storage_space(drive_t *d);
/* "rw", "ro", "eject", "poweroff", "reboot". Returns 0 on success; on
 * failure msg holds one line for the screen. */
int storage_action(const char *action, const drive_t *d, char *msg, size_t n);
/* user-facing file system name: "FAT32", "exFAT", "NTFS", "ext4", ... */
const char *storage_fs_name(const char *fstype);

#endif
