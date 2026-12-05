/* copy.h - the copy engine: counts the selection, then copies it in a
 *          worker thread and reports progress through an eventfd. */
#ifndef BSC_COPY_H
#define BSC_COPY_H

#include <limits.h>
#include <stdint.h>

enum { CONFLICT_KEEP_BOTH, CONFLICT_REPLACE, CONFLICT_SKIP, CONFLICT_COUNT };
enum { CS_IDLE, CS_SCANNING, CS_READY, CS_COPYING, CS_DONE };

/* FAT32 cannot store files of 4 GiB or more */
#define FAT32_MAX_FILE 0xFFFFFFFFull

typedef struct {
    char src_dir[PATH_MAX]; /* folder the selected names are in */
    char dst_dir[PATH_MAX]; /* folder they are copied into */
    char **names;           /* selected entries of src_dir */
    int nnames;
    int conflict;           /* CONFLICT_* */
    int verify;             /* read each copy back and compare */
    int fat32;              /* destination is FAT32: skip files >= 4 GiB */
} copy_job_t;

typedef struct {
    int state;                         /* CS_* */
    uint64_t bytes_total, bytes_done;  /* bytes_total leaves out files that cannot be copied */
    int files_total, files_done;       /* done = copied + skipped + failed */
    int files_copied, files_skipped, errors;
    int dirs_total;
    int too_big;                       /* files over FAT32's limit (scan) */
    int verifying;                     /* the current file is being read back */
    int cancelled;                     /* stopped by the user */
    char fatal[256];                   /* scan: blocks the copy; copy: why it stopped */
    char current[PATH_MAX];            /* file being copied (relative) */
    double speed;                      /* bytes per second, smoothed */
    int64_t t_start, t_end;            /* ms */
} copy_status_t;

void copy_init(void);
int copy_event_fd(void);
/* reads and clears the eventfd */
void copy_take_event(void);
/* counts the job in the background: CS_SCANNING, then CS_READY (fatal set
 * when it cannot be copied). The job is copied. Returns -1 when busy. */
int copy_prepare(const copy_job_t *job);
/* options chosen in the confirm dialog after counting */
void copy_set_options(int conflict, int verify);
/* CS_READY -> CS_COPYING. Returns -1 if not ready. */
int copy_go(void);
/* scanning/ready: back to idle; copying: stop after the current block */
void copy_cancel(void);
void copy_get_status(copy_status_t *st);
/* error lines of the last copy ("path: reason"); valid until copy_reset */
int copy_error_lines(const char *const **lines);
/* done -> idle; frees the job */
void copy_reset(void);
/* waits for the worker thread (shutdown, tests) */
void copy_wait(void);

#endif
