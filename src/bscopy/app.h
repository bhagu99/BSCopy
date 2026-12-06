/* app.h - state shared by main.c (logic) and ui.c (drawing) */
#ifndef BSC_APP_H
#define BSC_APP_H

#include <limits.h>
#include <stddef.h>
#include <stdint.h>

#include "browse.h"
#include "copy.h"
#include "storage.h"

#define APP_NAME "BSCopy"
#define MAX_DRIVES 16
#define MAX_HITS 256

enum { PANE_SRC, PANE_DST };
enum { V_HOME, V_SETTINGS, V_COPY };
enum { O_NONE, O_PICK, O_CONFIRM, O_STOP_ASK, O_DONE, O_DETAILS, O_MSG, O_ORIENT, O_POWER_ASK, O_SCREEN };

enum {
    A_NONE,
    A_BLOCK,      /* swallows taps (dialog background) */
    A_CHIP,       /* pane: open the drive list */
    A_SWAP,
    A_SETTINGS,
    A_UP,         /* pane */
    A_ROW,        /* pane, arg = entry */
    A_CHECK,      /* arg = entry (source pane) */
    A_SELALL,
    A_CLEAR,
    A_COPY,
    A_PICK,       /* arg = drive */
    A_EJECT,      /* arg = drive */
    A_CLOSE,
    A_CONFLICT,   /* arg = CONFLICT_* (confirm dialog) */
    A_VERIFY,     /* confirm dialog */
    A_START,
    A_STOP,       /* copying: ask to cancel */
    A_STOP_YES,
    A_STOP_NO,
    A_DONE_OK,
    A_DETAILS,
    A_DONE_EJECT,
    A_BACK,
    A_SET_CONFLICT, /* arg */
    A_SET_VERIFY,
    A_SET_HIDDEN,
    A_SET_ORIENT,   /* open the orientation list */
    A_ORIENT_PICK,  /* arg */
    A_POWEROFF,
    A_REBOOT,
    A_POWER_YES,
    A_MSG_OK,
    A_SET_SCREEN,   /* open the screen size list */
    A_SCREEN_PICK,  /* arg */
};

typedef struct {
    int x, y, w, h, action, pane, arg;
} hit_t;

typedef struct {
    char drive[DRIVE_PATH]; /* mount point shown, "" = none */
    char rel[PATH_MAX];     /* folder inside the drive, "" = its root */
    listing_t ls;
    unsigned char *sel;     /* source pane: selected entries */
    int scroll;             /* pixels */
    int err;                /* listing failed (-errno) */
} pane_t;

typedef struct {
    int conflict;      /* CONFLICT_* default */
    int verify;
    int show_hidden;
    int touch_orient;  /* 0..7 */
    int screen;        /* index into the screen sizes (0 = automatic) */
} settings_t;

typedef struct {
    int view, overlay;
    int pick_pane;                 /* O_PICK: which pane chooses */
    drive_t drives[MAX_DRIVES];
    int ndrives;
    pane_t pane[2];
    settings_t set;
    int job_conflict, job_verify;  /* confirm dialog */
    copy_status_t st;              /* last status read from the engine */
    char msg_title[96], msg_text[512];
    int power_reboot;              /* O_POWER_ASK: 1 restart, 0 power off */
    int details_scroll;
    int taps;                      /* touch taps seen (Settings info) */
    char screen_info[96], kernel[64], touch_info[256];
    int appliance;
    /* filled by ui_render */
    hit_t hits[MAX_HITS];
    int nhits;
    int list_x[2], list_y[2], list_w[2], list_h[2], row_h;
} app_t;

extern app_t A;

/* main.c helpers used by ui.c */
const drive_t *pane_drive(int p);
/* drives that are mounted (state DS_READY) */
int drives_ready(void);
int pane_nsel(uint64_t *bytes);
const char *orient_name(int i);
/* screen sizes for Settings: 0 automatic, 1 whole picture, then panels */
int screen_count(void);
const char *screen_name(int i);
extern const char *const conflict_names[CONFLICT_COUNT];

/* ui.c */
void ui_render(void);
const hit_t *ui_hit(int x, int y);
void fmt_size(char *b, size_t n, uint64_t v);
void fmt_duration(char *b, size_t n, double sec);
int ui_list_content_h(int pane);

#endif
