/* main.c - BSCopy: state, touch handling, drive and copy events.
 *
 *   bscopy                         run on the display (DRM/KMS, fbdev fallback)
 *   bscopy --media DIR ...         treat folders as drives (desktop testing)
 *   bscopy --render-test PFX       draw every screen to PFX-<screen>.ppm
 *   bscopy --copy-test SRC DST     copy everything in SRC into DST and report */
#include "app.h"
#include "font.h"
#include "gfx.h"
#include "input.h"
#include "util.h"

#include <errno.h>
#include <fcntl.h>
#include <linux/input.h>
#include <linux/kd.h>
#include <poll.h>
#include <signal.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/signalfd.h>
#include <sys/utsname.h>
#include <unistd.h>

#ifndef BSC_VERSION
#define BSC_VERSION "dev"
#endif

app_t A;

const char *const conflict_names[CONFLICT_COUNT] = { "Keep both", "Replace", "Skip" };
static const char *const conflict_ids[CONFLICT_COUNT] = { "keep-both", "replace", "skip" };

static const char *const orient_names[8] = {
    "Normal",          "Rotated 90\xC2\xB0",    "Rotated 180\xC2\xB0", "Rotated 270\xC2\xB0",
    "Mirrored left-right", "Mirrored up-down", "Swapped axes",     "Swapped and mirrored",
};

const char *orient_name(int i)
{
    return orient_names[i & 7];
}

/* the part of the picture the panel shows: HDMI touch screens that do not
 * report their size get a 1024x768 picture of which a 1024x600 panel shows
 * only the top */
static const struct {
    const char *id, *name;
    int w, h;
} screens[] = {
    { "auto", "Automatic", 0, 0 },           { "full", "Whole picture", 0, 0 },
    { "800x480", "800 x 480", 800, 480 },    { "1024x600", "1024 x 600", 1024, 600 },
    { "1280x720", "1280 x 720", 1280, 720 }, { "1280x800", "1280 x 800", 1280, 800 },
};

int screen_count(void)
{
    return (int)ARRAY_LEN(screens);
}

const char *screen_name(int i)
{
    return screens[i >= 0 && i < screen_count() ? i : 0].name;
}

static struct {
    char data_dir[PATH_MAX], settings_file[PATH_MAX];
    int running, dirty, tty_fd;
    int mouse_x, mouse_y, cursor_vis;
    /* touch / left button */
    int down, scrolling, start_x, start_y, start_scroll, start_pane;
    hit_t start_hit;
    int64_t display_retry_at;
} M = { .tty_fd = -1, .start_pane = -1 };

static void apply_screen(void);

/* ------------------------------------------------------------------ settings */

static void settings_load(void)
{
    A.set.conflict = CONFLICT_KEEP_BOTH;
    FILE *f = fopen(M.settings_file, "re");
    if (!f)
        return;
    char line[256];
    while (fgets(line, sizeof line, f)) {
        char *eq = strchr(line, '=');
        if (!eq)
            continue;
        *eq = 0;
        char *v = eq + 1;
        v[strcspn(v, "\r\n")] = 0;
        if (!strcmp(line, "conflict")) {
            for (int i = 0; i < CONFLICT_COUNT; i++)
                if (!strcmp(v, conflict_ids[i]))
                    A.set.conflict = i;
        } else if (!strcmp(line, "verify")) {
            A.set.verify = atoi(v) != 0;
        } else if (!strcmp(line, "show_hidden")) {
            A.set.show_hidden = atoi(v) != 0;
        } else if (!strcmp(line, "touch_orient")) {
            A.set.touch_orient = atoi(v) & 7;
        } else if (!strcmp(line, "screen")) {
            for (int i = 0; i < screen_count(); i++)
                if (!strcmp(v, screens[i].id))
                    A.set.screen = i;
        }
    }
    fclose(f);
}

static void settings_save(void)
{
    char buf[256];
    int n = snprintf(buf, sizeof buf, "conflict=%s\nverify=%d\nshow_hidden=%d\ntouch_orient=%d\nscreen=%s\n",
                     conflict_ids[A.set.conflict], A.set.verify, A.set.show_hidden, A.set.touch_orient,
                     screens[A.set.screen].id);
    if (write_file_atomic(M.settings_file, buf, (size_t)n) < 0)
        LOG("settings: cannot write %s", M.settings_file);
}

/* ------------------------------------------------------------------ panes */

const drive_t *pane_drive(int p)
{
    if (!A.pane[p].drive[0])
        return NULL;
    for (int i = 0; i < A.ndrives; i++)
        if (!strcmp(A.drives[i].dir, A.pane[p].drive))
            return &A.drives[i];
    return NULL;
}

static void pane_path(int p, char *out, size_t n)
{
    if (A.pane[p].rel[0])
        snprintf(out, n, "%s/%s", A.pane[p].drive, A.pane[p].rel);
    else
        snprintf(out, n, "%s", A.pane[p].drive);
}

int pane_nsel(uint64_t *bytes)
{
    pane_t *pn = &A.pane[PANE_SRC];
    int n = 0;
    uint64_t b = 0;
    for (int i = 0; pn->sel && i < pn->ls.n; i++)
        if (pn->sel[i]) {
            n++;
            b += pn->ls.e[i].size; /* folders: counted when the copy starts */
        }
    if (bytes)
        *bytes = b;
    return n;
}

static void pane_clamp(int p)
{
    pane_t *pn = &A.pane[p];
    int max = ui_list_content_h(p) - A.list_h[p];
    if (pn->scroll > max)
        pn->scroll = max;
    if (pn->scroll < 0)
        pn->scroll = 0;
}

/* (re)reads the pane's folder; keep = keep scroll and selection by name */
static void pane_load(int p, int keep)
{
    pane_t *pn = &A.pane[p];
    char **oldsel = NULL;
    int nold = 0;
    if (keep && pn->sel)
        for (int i = 0; i < pn->ls.n; i++)
            if (pn->sel[i]) {
                oldsel = xrealloc(oldsel, (size_t)(nold + 1) * sizeof *oldsel);
                oldsel[nold++] = xstrdup(pn->ls.e[i].name);
            }
    browse_free(&pn->ls);
    free(pn->sel);
    pn->sel = NULL;
    pn->err = 0;
    if (!keep)
        pn->scroll = 0;
    if (pn->drive[0]) {
        char path[PATH_MAX];
        pane_path(p, path, sizeof path);
        pn->err = browse_list(path, A.set.show_hidden, &pn->ls);
        if (pn->err && pn->rel[0]) { /* the folder is gone: back to the drive's top */
            pn->rel[0] = 0;
            pane_path(p, path, sizeof path);
            pn->err = browse_list(path, A.set.show_hidden, &pn->ls);
        }
    }
    pn->sel = xcalloc((size_t)pn->ls.n + 1, 1);
    for (int k = 0; k < nold; k++) {
        for (int i = 0; i < pn->ls.n; i++)
            if (!strcmp(pn->ls.e[i].name, oldsel[k]))
                pn->sel[i] = 1;
        free(oldsel[k]);
    }
    free(oldsel);
    pane_clamp(p);
    M.dirty = 1;
}

static void pane_set_drive(int p, const char *dir)
{
    str_copy(A.pane[p].drive, sizeof A.pane[p].drive, dir ? dir : "");
    A.pane[p].rel[0] = 0;
    pane_load(p, 0);
}

int drives_ready(void)
{
    int n = 0;
    for (int i = 0; i < A.ndrives; i++)
        n += A.drives[i].state == DS_READY;
    return n;
}

static void refresh_drives(void)
{
    drive_t old[MAX_DRIVES];
    int nold = A.ndrives;
    memcpy(old, A.drives, sizeof old);
    memset(A.drives, 0, sizeof A.drives);
    A.ndrives = storage_scan(A.drives, MAX_DRIVES);
    if (A.ndrives == nold && !memcmp(old, A.drives, sizeof old))
        return; /* nothing changed: no redraw */
    for (int p = 0; p < 2; p++)
        if (A.pane[p].drive[0] && !pane_drive(p)) {
            LOG("main: drive %s gone", A.pane[p].drive);
            pane_set_drive(p, NULL);
        }
    /* new drives fill the empty sides: FROM first, then TO (another drive) */
    for (int i = 0; i < A.ndrives; i++) {
        const char *d = A.drives[i].dir;
        if (A.drives[i].state != DS_READY)
            continue;
        if (!strcmp(d, A.pane[0].drive) || !strcmp(d, A.pane[1].drive))
            continue;
        if (!A.pane[PANE_SRC].drive[0])
            pane_set_drive(PANE_SRC, d);
        else if (!A.pane[PANE_DST].drive[0])
            pane_set_drive(PANE_DST, d);
    }
    M.dirty = 1;
}

/* ------------------------------------------------------------------ dialogs */

static void message(const char *title, const char *fmt, ...) __attribute__((format(printf, 2, 3)));
static void message(const char *title, const char *fmt, ...)
{
    str_copy(A.msg_title, sizeof A.msg_title, title);
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(A.msg_text, sizeof A.msg_text, fmt, ap);
    va_end(ap);
    A.overlay = O_MSG;
    M.dirty = 1;
}

static void start_confirm(void)
{
    const drive_t *dd = pane_drive(PANE_DST);
    pane_t *sp = &A.pane[PANE_SRC];
    if (!dd || !pane_drive(PANE_SRC))
        return;
    copy_job_t j;
    memset(&j, 0, sizeof j);
    char path[PATH_MAX];
    pane_path(PANE_SRC, path, sizeof path);
    str_copy(j.src_dir, sizeof j.src_dir, path);
    pane_path(PANE_DST, path, sizeof path);
    str_copy(j.dst_dir, sizeof j.dst_dir, path);
    char **names = xcalloc((size_t)sp->ls.n + 1, sizeof *names);
    for (int i = 0; i < sp->ls.n; i++)
        if (sp->sel[i])
            names[j.nnames++] = sp->ls.e[i].name;
    j.names = names;
    j.conflict = A.job_conflict = A.set.conflict;
    j.verify = A.job_verify = A.set.verify;
    j.fat32 = !strcmp(dd->fstype, "vfat") || !strcmp(dd->fstype, "msdos");
    copy_reset();
    if (copy_prepare(&j) == 0) {
        copy_get_status(&A.st);
        A.overlay = O_CONFIRM;
    }
    free(names);
    M.dirty = 1;
}

static void start_copy(void)
{
    const drive_t *dd = pane_drive(PANE_DST);
    char msg[256];
    if (!dd)
        return;
    if (storage_action("rw", dd, msg, sizeof msg) < 0) {
        copy_cancel();
        copy_reset();
        message("Cannot write to this drive", "%s", msg);
        return;
    }
    copy_set_options(A.job_conflict, A.job_verify);
    if (copy_go() == 0) {
        A.view = V_COPY;
        A.overlay = O_NONE;
        copy_get_status(&A.st);
    }
    M.dirty = 1;
}

static void copy_finished(void)
{
    const drive_t *dd = pane_drive(PANE_DST);
    char msg[256];
    if (dd)
        storage_action("ro", dd, msg, sizeof msg);
    refresh_drives();
    pane_load(PANE_DST, 1);
    A.overlay = O_DONE;
    A.details_scroll = 0;
    M.dirty = 1;
}

static int eject(const drive_t *d)
{
    char msg[256], label[64];
    str_copy(label, sizeof label, d->label);
    if (storage_action("eject", d, msg, sizeof msg) < 0) {
        message("Cannot eject", "%s: %s", label, msg);
        return -1;
    }
    char disk[16], model[48];
    str_copy(disk, sizeof disk, d->disk);
    str_copy(model, sizeof model, d->model);
    refresh_drives();
    if (!A.appliance || d->is_static)
        return 0;
    /* another partition of the same disk is still open */
    for (int i = 0; i < A.ndrives; i++)
        if (disk[0] && !strcmp(A.drives[i].disk, disk) && A.drives[i].state == DS_READY) {
            message("Partition closed", "%s is closed. %s still has %s open: eject it too before unplugging.",
                    label, model, A.drives[i].label);
            return 0;
        }
    message("Safe to unplug", "%s can be unplugged now.", label);
    return 0;
}

static void power(int reboot)
{
    /* eject every real drive first: unplugging the Pi is then always safe */
    for (int i = A.ndrives - 1; i >= 0; i--)
        if (!A.drives[i].is_static && A.drives[i].state == DS_READY)
            storage_action("eject", &A.drives[i], NULL, 0);
    if (!A.appliance) {
        M.running = 0;
        return;
    }
    storage_action(reboot ? "reboot" : "poweroff", NULL, NULL, 0);
}

/* ------------------------------------------------------------------ actions */

static void open_entry(int p, int i)
{
    pane_t *pn = &A.pane[p];
    if (i < 0 || i >= pn->ls.n)
        return;
    const entry_t *e = &pn->ls.e[i];
    if (e->is_dir) {
        char rel[PATH_MAX];
        if (pn->rel[0])
            snprintf(rel, sizeof rel, "%s/%s", pn->rel, e->name);
        else
            snprintf(rel, sizeof rel, "%s", e->name);
        str_copy(pn->rel, sizeof pn->rel, rel);
        pane_load(p, 0);
    } else if (p == PANE_SRC) {
        pn->sel[i] = !pn->sel[i];
        M.dirty = 1;
    }
}

static void go_up(int p)
{
    pane_t *pn = &A.pane[p];
    char *slash = strrchr(pn->rel, '/');
    if (slash)
        *slash = 0;
    else
        pn->rel[0] = 0;
    pane_load(p, 0);
}

static void do_action(const hit_t *h)
{
    M.dirty = 1;
    switch (h->action) {
    case A_CHIP:
        if (A.ndrives) {
            A.pick_pane = h->pane;
            A.overlay = O_PICK;
        }
        break;
    case A_SWAP: {
        pane_t t = A.pane[0];
        A.pane[0] = A.pane[1];
        A.pane[1] = t;
        pane_load(0, 0);
        pane_load(1, 0);
        break;
    }
    case A_SETTINGS:
        A.view = V_SETTINGS;
        A.touch_info[0] = 0;
        input_describe(A.touch_info, sizeof A.touch_info);
        for (char *c = A.touch_info; *c; c++)
            if (*c == '\n')
                *c = ' ';
        break;
    case A_UP:
        if (h->pane == 9)
            A.details_scroll = MAX(0, A.details_scroll - h->arg);
        else
            go_up(h->pane);
        break;
    case A_ROW:
        if (h->pane == 9)
            A.details_scroll += h->arg;
        else
            open_entry(h->pane, h->arg);
        break;
    case A_CHECK:
        if (A.pane[0].sel && h->arg < A.pane[0].ls.n)
            A.pane[0].sel[h->arg] = !A.pane[0].sel[h->arg];
        break;
    case A_SELALL:
        memset(A.pane[0].sel, 1, (size_t)A.pane[0].ls.n);
        break;
    case A_CLEAR:
        memset(A.pane[0].sel, 0, (size_t)A.pane[0].ls.n);
        break;
    case A_COPY:
        start_confirm();
        break;
    case A_PICK:
        if (h->arg < A.ndrives && A.drives[h->arg].state == DS_READY) {
            pane_set_drive(h->pane, A.drives[h->arg].dir);
            A.overlay = O_NONE;
        }
        break;
    case A_EJECT:
        if (h->arg < A.ndrives && A.drives[h->arg].state == DS_READY) {
            drive_t d = A.drives[h->arg];
            A.overlay = O_NONE;
            eject(&d);
        }
        break;
    case A_CLOSE:
        if (A.overlay == O_CONFIRM) {
            copy_cancel();
            copy_reset();
            A.overlay = O_NONE;
        } else if (A.overlay == O_DETAILS) {
            A.overlay = O_DONE;
        } else {
            A.overlay = O_NONE;
        }
        break;
    case A_CONFLICT:
        A.job_conflict = h->arg;
        break;
    case A_VERIFY:
        A.job_verify = !A.job_verify;
        break;
    case A_START:
        start_copy();
        break;
    case A_STOP:
        A.overlay = O_STOP_ASK;
        break;
    case A_STOP_YES:
        copy_cancel();
        A.overlay = O_NONE;
        break;
    case A_STOP_NO:
        A.overlay = O_NONE;
        break;
    case A_DETAILS:
        A.overlay = O_DETAILS;
        break;
    case A_DONE_OK:
    case A_DONE_EJECT:
        copy_reset();
        A.view = V_HOME;
        A.overlay = O_NONE;
        if (A.pane[0].sel)
            memset(A.pane[0].sel, 0, (size_t)A.pane[0].ls.n);
        if (h->action == A_DONE_EJECT && pane_drive(PANE_DST)) {
            drive_t d = *pane_drive(PANE_DST);
            eject(&d);
        }
        break;
    case A_BACK:
        A.view = V_HOME;
        break;
    case A_SET_CONFLICT:
        A.set.conflict = h->arg;
        settings_save();
        break;
    case A_SET_VERIFY:
        A.set.verify = !A.set.verify;
        settings_save();
        break;
    case A_SET_HIDDEN:
        A.set.show_hidden = !A.set.show_hidden;
        settings_save();
        pane_load(0, 1);
        pane_load(1, 1);
        break;
    case A_SET_ORIENT:
        A.overlay = O_ORIENT;
        break;
    case A_ORIENT_PICK:
        A.set.touch_orient = h->arg & 7;
        A.overlay = O_NONE;
        settings_save();
        break;
    case A_POWEROFF:
    case A_REBOOT:
        A.power_reboot = h->action == A_REBOOT;
        A.overlay = O_POWER_ASK;
        break;
    case A_POWER_YES:
        A.overlay = O_NONE;
        power(A.power_reboot);
        break;
    case A_MSG_OK:
        A.overlay = O_NONE;
        break;
    case A_SET_SCREEN:
        A.overlay = O_SCREEN;
        break;
    case A_SCREEN_PICK:
        if (h->arg >= 0 && h->arg < screen_count())
            A.set.screen = h->arg;
        A.overlay = O_NONE;
        settings_save();
        apply_screen();
        break;
    }
}

/* ------------------------------------------------------------------ input */

static void touch_transform(int *x, int *y)
{
    const int K = 65535;
    int ax = *x, ay = *y;
    switch (A.set.touch_orient) {
    case 1: *x = K - ay; *y = ax; break;
    case 2: *x = K - ax; *y = K - ay; break;
    case 3: *x = ay; *y = K - ax; break;
    case 4: *x = K - ax; break;
    case 5: *y = K - ay; break;
    case 6: *x = ay; *y = ax; break;
    case 7: *x = K - ay; *y = K - ax; break;
    }
}

static int list_at(int x, int y)
{
    if (A.view != V_HOME || A.overlay != O_NONE)
        return -1;
    for (int p = 0; p < 2; p++)
        if (x >= A.list_x[p] && x < A.list_x[p] + A.list_w[p] && y >= A.list_y[p] && y < A.list_y[p] + A.list_h[p])
            return p;
    return -1;
}

static void press(void)
{
    M.down = 1;
    M.scrolling = 0;
    M.start_x = M.mouse_x;
    M.start_y = M.mouse_y;
    M.start_pane = list_at(M.mouse_x, M.mouse_y);
    if (M.start_pane >= 0)
        M.start_scroll = A.pane[M.start_pane].scroll;
    const hit_t *h = ui_hit(M.mouse_x, M.mouse_y);
    M.start_hit = h ? *h : (hit_t){ 0 };
}

static void drag(void)
{
    int dy = M.mouse_y - M.start_y, dx = M.mouse_x - M.start_x;
    int slop = MAX(10, A.row_h / 4);
    if (!M.scrolling && M.start_pane >= 0 && abs(dy) > slop && abs(dy) > abs(dx))
        M.scrolling = 1;
    if (M.scrolling) {
        A.pane[M.start_pane].scroll = M.start_scroll - dy;
        pane_clamp(M.start_pane);
        M.dirty = 1;
    }
}

static void release(void)
{
    M.down = 0;
    A.taps++;
    if (A.view == V_SETTINGS)
        M.dirty = 1;
    if (M.scrolling)
        return;
    const hit_t *h = ui_hit(M.mouse_x, M.mouse_y);
    /* a tap acts on what was under the finger when it went down */
    if (h && h->action == M.start_hit.action && h->pane == M.start_hit.pane && h->arg == M.start_hit.arg &&
        h->action != A_BLOCK)
        do_action(h);
}

static void on_key(int code, int value)
{
    if (!value)
        return;
    switch (code) {
    case KEY_ESC:
    case KEY_BACKSPACE:
        if (A.overlay == O_CONFIRM || A.overlay == O_PICK || A.overlay == O_ORIENT || A.overlay == O_MSG ||
            A.overlay == O_DETAILS || A.overlay == O_SCREEN) {
            hit_t h = { .action = A_CLOSE };
            do_action(&h);
        } else if (A.view == V_SETTINGS) {
            A.view = V_HOME;
        } else if (A.view == V_HOME && A.pane[0].rel[0]) {
            go_up(PANE_SRC);
        }
        M.dirty = 1;
        break;
    }
}

static void on_input(const in_event_t *e, void *ud)
{
    (void)ud;
    surface_t *s = gfx_surface();
    int sw = s ? s->w : 800, sh = s ? s->h : 480;
    switch (e->type) {
    case IE_KEY:
        on_key(e->code, e->value);
        break;
    case IE_MOVE:
        M.mouse_x = CLAMP(M.mouse_x + e->dx, 0, sw - 1);
        M.mouse_y = CLAMP(M.mouse_y + e->dy, 0, sh - 1);
        M.cursor_vis = 1;
        if (M.down)
            drag();
        if (gfx_ready())
            gfx_set_cursor(M.mouse_x, M.mouse_y, 1);
        break;
    case IE_ABS: {
        int ax = e->ax, ay = e->ay;
        if (e->touch)
            touch_transform(&ax, &ay);
        M.mouse_x = (int)((int64_t)ax * (sw - 1) / 65535);
        M.mouse_y = (int)((int64_t)ay * (sh - 1) / 65535);
        if (e->touch && M.cursor_vis && gfx_ready()) {
            M.cursor_vis = 0;
            gfx_set_cursor(0, 0, 0);
        }
        if (M.down)
            drag();
        break;
    }
    case IE_BUTTON:
        if (e->code == BTN_LEFT) {
            if (e->value && !M.down)
                press();
            else if (!e->value && M.down)
                release();
        } else if (e->code == BTN_RIGHT && e->value) {
            on_key(KEY_ESC, 1); /* right click = back */
        }
        break;
    case IE_WHEEL: {
        int p = list_at(M.mouse_x, M.mouse_y);
        if (p >= 0) {
            A.pane[p].scroll -= e->value * A.row_h;
            pane_clamp(p);
            M.dirty = 1;
        }
        break;
    }
    }
}

/* ------------------------------------------------------------------ system */

static void console_graphics(int on)
{
    if (M.tty_fd < 0)
        M.tty_fd = open("/dev/tty1", O_RDWR | O_CLOEXEC);
    if (M.tty_fd >= 0)
        ioctl(M.tty_fd, KDSETMODE, on ? KD_GRAPHICS : KD_TEXT);
}

static void system_info(void)
{
    struct utsname u;
    char rel[96] = "";
    read_small_file("/etc/bscopy-release", rel, sizeof rel);
    rel[strcspn(rel, "\n")] = 0;
    if (uname(&u) == 0)
        snprintf(A.kernel, sizeof A.kernel, "%s \xC2\xB7 Linux %s", rel[0] ? rel : APP_NAME " " BSC_VERSION,
                 u.release);
    surface_t *s = gfx_surface();
    int fw = 0, fh = 0, guessed = 0;
    gfx_full_size(&fw, &fh, &guessed);
    if (s && (s->w != fw || s->h != fh))
        snprintf(A.screen_info, sizeof A.screen_info, "Screen %dx%d, using %dx%d (%s)", fw, fh, s->w, s->h,
                 gfx_backend());
    else if (s)
        snprintf(A.screen_info, sizeof A.screen_info, "Screen %dx%d (%s%s)", s->w, s->h, gfx_backend(),
                 guessed ? ", size not reported by the screen" : "");
}

/* chooses the drawing area: bscopy.screen=WxH on the kernel command line,
 * else the Settings choice, else (screen size unknown) what the touch
 * screen reveals */
static void apply_screen(void)
{
    if (!gfx_ready())
        return;
    int fw, fh, guessed, w = 0, h = 0;
    gfx_full_size(&fw, &fh, &guessed);
    char cmd[1024] = "";
    const char *p = NULL;
    if (A.appliance && read_small_file("/proc/cmdline", cmd, sizeof cmd) > 0)
        p = strstr(cmd, "bscopy.screen=");
    if (p && sscanf(p + 14, "%dx%d", &w, &h) == 2) {
        /* forced on the kernel command line */
    } else if (A.set.screen >= 2) {
        w = screens[A.set.screen].w;
        h = screens[A.set.screen].h;
    } else if (A.set.screen == 1 || !guessed || !input_panel_size(&w, &h)) {
        w = h = 0; /* the whole picture */
    }
    if (gfx_set_area(w, h)) {
        system_info();
        surface_t *s = gfx_surface();
        M.mouse_x = MIN(M.mouse_x, s->w - 1);
        M.mouse_y = MIN(M.mouse_y, s->h - 1);
        for (int i = 0; i < 2; i++)
            A.pane[i].scroll = 0;
        M.dirty = 1;
    }
}

/* ------------------------------------------------------------------ tests */

static int save(const char *pfx, const char *name)
{
    char path[PATH_MAX];
    snprintf(path, sizeof path, "%s-%s.ppm", pfx, name);
    ui_render();
    if (gfx_save_ppm(path) < 0) {
        fprintf(stderr, "cannot write %s\n", path);
        return 1;
    }
    printf("rendered %s\n", path);
    return 0;
}

static int render_test(const char *pfx)
{
    int rc = 0;
    system_info();
    str_copy(A.touch_info, sizeof A.touch_info, "Touch: (render test, no input devices)");
    if (A.ndrives == 0)
        return save(pfx, "0-no-drive");
    /* open the last folder on each side ("Photos" / "Backups" in the test
     * data), then select a folder and two files */
    for (int p = 0; p < 2; p++) {
        int last = -1;
        for (int i = 0; i < A.pane[p].ls.n; i++)
            if (A.pane[p].ls.e[i].is_dir)
                last = i;
        open_entry(p, last);
    }
    for (int i = 0; i < A.pane[0].ls.n && i < 5; i += 2)
        A.pane[0].sel[i] = 1;
    rc |= save(pfx, "1-home");

    /* the drive list with disk details: a card reader, and a hard disk
     * with two partitions of which the second is still being opened */
    if (A.ndrives == 2) {
        drive_t *a = &A.drives[0], *b = &A.drives[1], *c = &A.drives[2];
        str_copy(a->disk, sizeof a->disk, "sda");
        str_copy(a->model, sizeof a->model, "SanDisk SDDR-B531");
        a->partno = 1;
        a->nparts = 1;
        a->disk_size = 64000000000ull;
        str_copy(b->disk, sizeof b->disk, "sdb");
        str_copy(b->model, sizeof b->model, "Seagate Expansion");
        b->partno = 1;
        b->nparts = 2;
        b->disk_size = 2000398934016ull;
        memset(c, 0, sizeof *c);
        *c = *b;
        c->dir[0] = 0;
        str_copy(c->label, sizeof c->label, "MEDIA");
        str_copy(c->fstype, sizeof c->fstype, "ntfs");
        c->partno = 2;
        c->state = DS_WAIT;
        c->is_static = 0;
        c->total = 1000000000000ull;
        c->avail = 0;
        str_copy(c->note, sizeof c->note, "Opening NTFS\xE2\x80\xA6");
        A.ndrives = 3;
    }
    A.pick_pane = PANE_DST;
    A.overlay = O_PICK;
    rc |= save(pfx, "2-pick-drive");

    memset(&A.st, 0, sizeof A.st);
    A.st.state = CS_READY;
    A.st.files_total = 353;
    A.st.bytes_total = 1460000000ull;
    A.st.too_big = 1;
    A.job_conflict = CONFLICT_KEEP_BOTH;
    A.overlay = O_CONFIRM;
    rc |= save(pfx, "3-confirm");

    A.overlay = O_NONE;
    A.view = V_COPY;
    A.st.state = CS_COPYING;
    A.st.bytes_done = 905000000ull;
    A.st.files_done = 219;
    A.st.speed = 21400000;
    str_copy(A.st.current, sizeof A.st.current, "March/IMG_2210.jpg");
    rc |= save(pfx, "4-copying");

    A.st.state = CS_DONE;
    A.st.files_copied = 351;
    A.st.files_skipped = 2;
    A.st.bytes_done = A.st.bytes_total;
    A.st.t_start = 0;
    A.st.t_end = 69000;
    A.overlay = O_DONE;
    rc |= save(pfx, "5-done");

    A.view = V_SETTINGS;
    A.overlay = O_NONE;
    rc |= save(pfx, "6-settings");

    A.overlay = O_ORIENT;
    rc |= save(pfx, "7-touch-orientation");

    A.overlay = O_SCREEN;
    rc |= save(pfx, "7-screen-size");

    A.view = V_HOME;
    message("Cannot write to this drive",
            "This NTFS drive was not safely removed in Windows. Eject it there first (and turn off Fast Startup).");
    rc |= save(pfx, "8-message");

    /* files ticked, but nothing chosen on the TO side yet */
    A.overlay = O_NONE;
    pane_t to = A.pane[PANE_DST];
    A.pane[PANE_DST].drive[0] = 0;
    A.pane[PANE_DST].ls.n = 0;
    rc |= save(pfx, "9-no-destination");
    A.pane[PANE_DST] = to;

    /* only a drive that is still starting */
    if (A.ndrives == 3) {
        A.drives[0] = A.drives[2];
        A.drives[0].state = DS_WAIT;
        str_copy(A.drives[0].note, sizeof A.drives[0].note, "Starting the drive\xE2\x80\xA6");
        A.ndrives = 1;
        A.pane[0].drive[0] = A.pane[1].drive[0] = 0;
        rc |= save(pfx, "0-drive-starting");
    }
    A.ndrives = 0;
    rc |= save(pfx, "0-no-drive");
    return rc;
}

static int copy_test(const char *src, const char *dst, int conflict, int verify, int fat32)
{
    listing_t ls;
    if (browse_list(src, 1, &ls) < 0) {
        fprintf(stderr, "cannot list %s\n", src);
        return 2;
    }
    copy_job_t j;
    memset(&j, 0, sizeof j);
    str_copy(j.src_dir, sizeof j.src_dir, src);
    str_copy(j.dst_dir, sizeof j.dst_dir, dst);
    j.names = xcalloc((size_t)ls.n + 1, sizeof *j.names);
    for (int i = 0; i < ls.n; i++)
        j.names[j.nnames++] = ls.e[i].name;
    j.conflict = conflict;
    j.verify = verify;
    j.fat32 = fat32;
    copy_init();
    if (copy_prepare(&j) < 0)
        return 2;
    copy_wait();
    copy_status_t st;
    copy_get_status(&st);
    printf("counted: %d files, %d folders, %llu bytes, %d too big for FAT32\n", st.files_total, st.dirs_total,
           (unsigned long long)st.bytes_total, st.too_big);
    if (st.fatal[0]) {
        printf("blocked: %s\n", st.fatal);
        return 3;
    }
    copy_go();
    copy_wait();
    copy_get_status(&st);
    printf("copied: %d, skipped: %d, errors: %d, bytes: %llu, cancelled: %d%s%s\n", st.files_copied,
           st.files_skipped, st.errors, (unsigned long long)st.bytes_done, st.cancelled,
           st.fatal[0] ? ", stopped: " : "", st.fatal);
    const char *const *lines;
    int n = copy_error_lines(&lines);
    for (int i = 0; i < n; i++)
        printf("  error: %s\n", lines[i]);
    free(j.names);
    browse_free(&ls);
    return st.fatal[0] ? 4 : st.errors ? 1 : 0;
}

/* ------------------------------------------------------------------ main */

static void usage(void)
{
    printf("BSCopy %s - copy files between two drives\n"
           "usage: bscopy [options]\n"
           "  --data DIR            settings directory (default /data/bscopy)\n"
           "  --media DIR           treat DIR as a drive (desktop testing; repeatable)\n"
           "  --render-test PFX     draw every screen to PFX-<screen>.ppm and exit\n"
           "  --size WxH            resolution for --render-test (default 800x480)\n"
           "  --copy-test SRC DST   copy everything in SRC into DST and report\n"
           "      --conflict keep-both|replace|skip   --verify   --fat32\n"
           "  --version\n",
           BSC_VERSION);
}

int main(int argc, char **argv)
{
    sigset_t mask;
    sigemptyset(&mask);
    sigaddset(&mask, SIGTERM);
    sigaddset(&mask, SIGINT);
    sigaddset(&mask, SIGHUP);
    sigprocmask(SIG_BLOCK, &mask, NULL);
    signal(SIGPIPE, SIG_IGN);
    setvbuf(stderr, NULL, _IOLBF, 0);
    setvbuf(stdout, NULL, _IOLBF, 0);

    const char *data = getenv("BSCOPY_DATA") ? getenv("BSCOPY_DATA") : "/data/bscopy";
    const char *render = NULL, *csrc = NULL, *cdst = NULL;
    int rw = 800, rh = 480, conflict = CONFLICT_KEEP_BOTH, verify = 0, fat32 = 0;
    A.appliance = getenv("BSCOPY_APPLIANCE") != NULL;
    const char *medias[8];
    int nmedia = 0;
    for (int i = 1; i < argc; i++) {
        if (!strcmp(argv[i], "--data") && i + 1 < argc) {
            data = argv[++i];
        } else if (!strcmp(argv[i], "--media") && i + 1 < argc) {
            if (nmedia < 8)
                medias[nmedia++] = argv[++i];
            else
                i++;
        } else if (!strcmp(argv[i], "--render-test") && i + 1 < argc) {
            render = argv[++i];
        } else if (!strcmp(argv[i], "--size") && i + 1 < argc) {
            if (sscanf(argv[++i], "%dx%d", &rw, &rh) != 2 || rw < 320 || rh < 240) {
                fprintf(stderr, "bad --size\n");
                return 2;
            }
        } else if (!strcmp(argv[i], "--copy-test") && i + 2 < argc) {
            csrc = argv[++i];
            cdst = argv[++i];
        } else if (!strcmp(argv[i], "--conflict") && i + 1 < argc) {
            i++;
            for (int k = 0; k < CONFLICT_COUNT; k++)
                if (!strcmp(argv[i], conflict_ids[k]))
                    conflict = k;
        } else if (!strcmp(argv[i], "--verify")) {
            verify = 1;
        } else if (!strcmp(argv[i], "--fat32")) {
            fat32 = 1;
        } else if (!strcmp(argv[i], "--version")) {
            printf("BSCopy %s\n", BSC_VERSION);
            return 0;
        } else {
            usage();
            return strcmp(argv[i], "--help") ? 2 : 0;
        }
    }
    if (csrc)
        return copy_test(csrc, cdst, conflict, verify, fat32);

    LOG("BSCopy %s starting (appliance=%d)", BSC_VERSION, A.appliance);
    str_copy(M.data_dir, sizeof M.data_dir, data);
    snprintf(M.settings_file, sizeof M.settings_file, "%s/settings.conf", M.data_dir);
    mkdir_p(M.data_dir);
    if (!render)
        settings_load();
    else
        A.set.conflict = CONFLICT_KEEP_BOTH;

    storage_init(A.appliance && !render);
    for (int i = 0; i < nmedia; i++)
        storage_add_static(medias[i]);
    copy_init();
    if (font_init() < 0)
        LOG("main: fonts unavailable, the screen will stay blank");

    if (render) {
        gfx_init(rw, rh);
        refresh_drives();
        return render_test(render);
    }

    if (A.appliance)
        console_graphics(1);
    if (gfx_init(0, 0) < 0) {
        LOG("main: no display yet, retrying");
        M.display_retry_at = now_ms() + 5000;
    }
    system_info();
    input_init(A.appliance);
    apply_screen();
    refresh_drives();
    surface_t *s = gfx_surface();
    M.mouse_x = s ? s->w / 2 : 0;
    M.mouse_y = s ? s->h / 2 : 0;

    int sfd = signalfd(-1, &mask, SFD_NONBLOCK | SFD_CLOEXEC);
    M.running = 1;
    M.dirty = 1;
    int64_t last_scan = now_ms();
    struct pollfd pfd[24];
    while (M.running) {
        int64_t now = now_ms();
        input_tick();
        if (M.display_retry_at && now >= M.display_retry_at) {
            if (gfx_init(0, 0) == 0) {
                M.display_retry_at = 0;
                system_info();
                apply_screen();
                M.dirty = 1;
            } else {
                M.display_retry_at = now + 5000;
            }
        }
        /* free space, and drives that finish starting: every 5 s, every
         * 2 s while one is still being mounted (not while copying) */
        if (A.view != V_COPY && now - last_scan >= (drives_ready() < A.ndrives ? 2000 : 5000)) {
            last_scan = now;
            refresh_drives();
            apply_screen(); /* a touch screen plugged in later can reveal the panel size */
        }
        if (M.dirty && gfx_ready()) {
            ui_render();
            if (M.cursor_vis)
                gfx_set_cursor(M.mouse_x, M.mouse_y, 1);
            M.dirty = 0;
        }
        int n = 0;
        pfd[n++] = (struct pollfd){ .fd = sfd, .events = POLLIN };
        pfd[n++] = (struct pollfd){ .fd = storage_fd(), .events = POLLPRI };
        pfd[n++] = (struct pollfd){ .fd = copy_event_fd(), .events = POLLIN };
        int in0 = n;
        n += input_pollfds(pfd + n, (int)ARRAY_LEN(pfd) - n);
        int r = poll(pfd, (nfds_t)n, 1000);
        if (r < 0 && errno != EINTR)
            break;
        if (r <= 0)
            continue;
        if (pfd[0].revents) {
            struct signalfd_siginfo si;
            if (read(sfd, &si, sizeof si) == (ssize_t)sizeof si) {
                LOG("main: signal %u, exiting", si.ssi_signo);
                M.running = 0;
            }
        }
        if (pfd[1].revents & (POLLPRI | POLLERR))
            refresh_drives();
        if (pfd[2].revents) {
            copy_take_event();
            int was = A.st.state;
            copy_get_status(&A.st);
            if (A.st.state == CS_DONE && was != CS_DONE && A.view == V_COPY)
                copy_finished();
            M.dirty = 1;
        }
        input_dispatch(pfd + in0, n - in0, on_input, NULL);
    }

    /* stop a running copy cleanly: the partial file is removed */
    if (A.st.state == CS_COPYING) {
        copy_cancel();
        copy_wait();
        const drive_t *dd = pane_drive(PANE_DST);
        if (dd)
            storage_action("ro", dd, NULL, 0);
    }
    if (A.appliance)
        console_graphics(0);
    gfx_shutdown();
    return 0;
}
