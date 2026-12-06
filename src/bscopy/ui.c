/* ui.c - draws every BSCopy screen and records the touch areas.
 *
 * Sizes are designed for 800x480 and scale with the screen (a bit less than
 * linearly, so 1080p is not oversized). Dark theme with a green accent. */
#include "app.h"
#include "font.h"
#include "gfx.h"
#include "util.h"

#include <stdio.h>
#include <string.h>

/* 0xAARRGGBB */
#define C_BG 0xFF0F1115u
#define C_BAR 0xFF14171Du
#define C_PANEL 0xFF181C23u
#define C_PANEL2 0xFF1F242Du
#define C_SEL 0xFF262E3Au
#define C_LINE 0xFF242A33u
#define C_ACCENT 0xFF3DDC97u
#define C_TEXT 0xFFECEFF3u
#define C_DIM 0xFFA0A7B1u
#define C_FAINT 0xFF6B737Eu
#define C_TRACK 0xFF2C323Cu
#define C_ON_ACCENT 0xFF0F1115u
#define C_DANGER 0xFFE5534Bu
#define C_WARN 0xFFE8B04Bu
#define C_FOLDER 0xFFE8B04Bu
#define C_SHADE 0xB0000000u

enum { B_NORMAL, B_ACCENT, B_DANGER, B_DISABLED, B_SELECTED };

static surface_t *S;
static float su; /* scale */

static int SC(float v)
{
    return (int)(v * su + 0.5f);
}

static void hit(int x, int y, int w, int h, int action, int pane, int arg)
{
    if (A.nhits < MAX_HITS)
        A.hits[A.nhits++] = (hit_t){ x, y, w, h, action, pane, arg };
}

const hit_t *ui_hit(int x, int y)
{
    for (int i = A.nhits - 1; i >= 0; i--) {
        const hit_t *h = &A.hits[i];
        if (x >= h->x && x < h->x + h->w && y >= h->y && y < h->y + h->h)
            return h->action == A_NONE ? NULL : h;
    }
    return NULL;
}

static font_t *F(int bold, float px)
{
    return font_get(bold, SC(px));
}

/* text vertically centred in a box of height h; returns the width */
static int text_mid(font_t *f, int x, int y, int h, uint32_t c, const char *t, int maxw)
{
    if (!f)
        return 0;
    return font_draw(S, f, x, y + (h - font_height(f)) / 2, c, t, maxw);
}

static int text_w(font_t *f, const char *t)
{
    return f ? font_width(f, t) : 0;
}

static void text_center(font_t *f, int x, int y, int w, int h, uint32_t c, const char *t)
{
    int tw = text_w(f, t);
    if (tw > w)
        tw = w;
    text_mid(f, x + (w - tw) / 2, y, h, c, t, w);
}

static void button(int x, int y, int w, int h, const char *label, int style, int action, int pane, int arg)
{
    uint32_t bg = C_PANEL2, fg = C_TEXT;
    switch (style) {
    case B_ACCENT: bg = C_ACCENT; fg = C_ON_ACCENT; break;
    case B_DANGER: bg = C_DANGER; fg = 0xFFFFFFFFu; break;
    case B_DISABLED: bg = C_PANEL2; fg = C_FAINT; break;
    case B_SELECTED: bg = C_SEL; fg = C_ACCENT; break;
    }
    draw_rrect(S, x, y, w, h, SC(8), bg);
    if (style == B_SELECTED) {
        draw_rect(S, x + SC(8), y + h - SC(3), w - SC(16), SC(3), C_ACCENT);
    }
    text_center(F(1, 16), x + SC(8), y, w - SC(16), h, fg, label);
    if (style != B_DISABLED)
        hit(x, y, w, h, action, pane, arg);
    else
        hit(x, y, w, h, A_BLOCK, pane, arg);
}

static int button_w(const char *label)
{
    return text_w(F(1, 16), label) + SC(32);
}

void fmt_size(char *b, size_t n, uint64_t v)
{
    /* decimal units, like drive makers label their drives */
    const char *u[] = { "B", "KB", "MB", "GB", "TB" };
    double d = (double)v;
    int i = 0;
    while (d >= 1000.0 && i < 4) {
        d /= 1000.0;
        i++;
    }
    if (i == 0)
        snprintf(b, n, "%llu B", (unsigned long long)v);
    else
        snprintf(b, n, d < 10 ? "%.2f %s" : d < 100 ? "%.1f %s" : "%.0f %s", d, u[i]);
}

void fmt_duration(char *b, size_t n, double sec)
{
    long s = (long)(sec + 0.5);
    if (s < 60)
        snprintf(b, n, "%ld s", s);
    else if (s < 3600)
        snprintf(b, n, "%ld min %ld s", s / 60, s % 60);
    else
        snprintf(b, n, "%ld h %ld min", s / 3600, (s / 60) % 60);
}

/* ------------------------------------------------------------------ icons */

static void icon_folder(int x, int y, int s)
{
    draw_rrect(S, x, y + s / 6, s * 4 / 10, s / 4, SC(2), C_FOLDER);
    draw_rrect(S, x, y + s / 4, s, s * 3 / 4 - s / 10, SC(3), C_FOLDER);
}

static void icon_file(int x, int y, int s)
{
    int w = s * 3 / 4, fold = s / 4;
    draw_rrect(S, x + (s - w) / 2, y, w, s, SC(2), C_DIM);
    draw_tri(S, (float)(x + (s - w) / 2 + w - fold), (float)y, (float)(x + (s - w) / 2 + w), (float)y,
             (float)(x + (s - w) / 2 + w), (float)(y + fold), C_PANEL);
}

static void icon_eject(int x, int y, int s, uint32_t c)
{
    draw_tri(S, (float)x + s * 0.5f, (float)y, (float)x + s, (float)y + s * 0.6f, (float)x, (float)y + s * 0.6f, c);
    draw_rect(S, x, y + s * 3 / 4, s, s / 4, c);
}

static void icon_usb(int cx, int cy, int s)
{
    draw_rrect(S, cx - s / 2, cy - s / 3, s, s * 2 / 3, SC(10), C_PANEL2);
    draw_rect(S, cx - s / 4, cy - s / 2 - s / 8, s / 2, s / 4, C_DIM);
    draw_rect(S, cx - s / 8, cy - s / 2 - s / 16, s / 14 + 1, s / 14 + 1, C_PANEL);
    draw_rect(S, cx + s / 16, cy - s / 2 - s / 16, s / 14 + 1, s / 14 + 1, C_PANEL);
    text_center(F(1, 20), cx - s / 2, cy - s / 3, s, s * 2 / 3, C_ACCENT, "USB");
}

static void checkbox(int x, int y, int s, int on)
{
    if (on) {
        draw_rrect(S, x, y, s, s, SC(6), C_ACCENT);
        text_center(F(1, 18), x, y, s, s, C_ON_ACCENT, "\xE2\x9C\x93"); /* check mark */
    } else {
        draw_rrect(S, x, y, s, s, SC(6), C_FAINT);
        draw_rrect(S, x + SC(2), y + SC(2), s - SC(4), s - SC(4), SC(5), C_PANEL);
    }
}

static void progress_bar(int x, int y, int w, int h, double frac, uint32_t c)
{
    if (frac < 0)
        frac = 0;
    if (frac > 1)
        frac = 1;
    draw_rrect(S, x, y, w, h, h / 2, C_TRACK);
    int fw = (int)(w * frac + 0.5);
    if (fw >= h)
        draw_rrect(S, x, y, fw, h, h / 2, c);
    else if (fw > 0)
        draw_rrect(S, x, y, h, h, h / 2, c);
}

/* ------------------------------------------------------------------ top bar */

static int top_bar(const char *title, int back)
{
    int H = SC(48);
    draw_rect(S, 0, 0, S->w, H, C_BAR);
    draw_rect(S, 0, H - 1, S->w, 1, C_LINE);
    int x = SC(14);
    if (back) {
        text_mid(F(1, 24), x, 0, H, C_ACCENT, "\xE2\x80\xB9", 0); /* single angle quote */
        hit(0, 0, SC(150), H, A_BACK, 0, 0);
        x += SC(24);
    } else {
        draw_rrect(S, x, H / 2 - SC(10), SC(20), SC(20), SC(5), C_ACCENT);
        draw_rrect(S, x + SC(5), H / 2 - SC(5), SC(10), SC(10), SC(2), C_BAR);
        x += SC(30);
    }
    text_mid(F(1, 20), x, 0, H, C_TEXT, title, S->w / 2);
    return H;
}

/* ------------------------------------------------------------------ home */

static void pane_draw(int p, int x, int y, int w, int h)
{
    pane_t *pn = &A.pane[p];
    const drive_t *d = pane_drive(p);
    char b[160], sz[32];
    int rowh = SC(48);

    /* drive row */
    int dh = SC(52);
    draw_rect(S, x, y, w, dh, C_PANEL);
    text_mid(F(1, 13), x + SC(12), y, dh, C_DIM, p == PANE_SRC ? "FROM" : "TO", 0);
    int cx = x + SC(60), cw = w * 46 / 100;
    snprintf(b, sizeof b, "%s  \xE2\x96\xBE", d ? d->label : (drives_ready() ? "Choose drive" : "No drive"));
    draw_rrect(S, cx, y + SC(8), cw, dh - SC(16), SC(8), d ? C_SEL : C_PANEL2);
    text_mid(F(1, 16), cx + SC(12), y + SC(8), dh - SC(16), d ? C_TEXT : C_DIM, b, cw - SC(20));
    hit(cx, y, cw, dh, A_CHIP, p, 0);
    if (d) {
        fmt_size(sz, sizeof sz, d->avail);
        if (d->nparts > 1 && d->partno)
            snprintf(b, sizeof b, "Part %d \xC2\xB7 %s \xC2\xB7 %s free", d->partno, storage_fs_name(d->fstype), sz);
        else
            snprintf(b, sizeof b, "%s \xC2\xB7 %s free", storage_fs_name(d->fstype), sz);
        int iw = x + w - (cx + cw) - SC(20);
        int tw = text_w(F(0, 13), b);
        text_mid(F(0, 13), x + w - SC(12) - MIN(tw, iw), y, dh, C_DIM, b, iw);
    }
    y += dh;
    h -= dh;

    /* path row */
    int ph = SC(38);
    draw_rect(S, x, y, w, ph, C_PANEL);
    draw_rect(S, x, y + ph - 1, w, 1, C_LINE);
    int can_up = d && pn->rel[0];
    text_mid(F(1, 24), x + SC(14), y - SC(2), ph, can_up ? C_ACCENT : C_FAINT, "\xE2\x80\xB9", 0);
    if (can_up)
        hit(x, y, SC(56), ph, A_UP, p, 0);
    snprintf(b, sizeof b, "/%s", pn->rel);
    text_mid(F(0, 15), x + SC(40), y, ph, C_TEXT, d ? b : "", w - SC(52));
    y += ph;
    h -= ph;

    /* list */
    A.list_x[p] = x;
    A.list_y[p] = y;
    A.list_w[p] = w;
    A.list_h[p] = h;
    A.row_h = rowh;
    hit(x, y, w, h, A_NONE, p, 0); /* gaps in the list do nothing */
    font_t *fn = F(0, 16), *fs = F(0, 13);
    if (!d) {
        char m1[128], m2[128];
        const drive_t *wait = NULL, *ready = NULL;
        for (int i = 0; i < A.ndrives; i++) {
            if (!wait && A.drives[i].state == DS_WAIT)
                wait = &A.drives[i];
            if (!ready && A.drives[i].state == DS_READY)
                ready = &A.drives[i];
        }
        if (wait) {
            snprintf(m1, sizeof m1, "%s", wait->note);
            if (wait->partno)
                snprintf(m2, sizeof m2, "%s, partition %d (%s)", wait->model, wait->partno, wait->label);
            else
                snprintf(m2, sizeof m2, "%s (%s)", wait->model, wait->label);
        } else {
            snprintf(m1, sizeof m1, "%s", p == PANE_SRC ? "Plug in the drive to copy from" : "Plug in a second drive,");
            if (p == PANE_DST && ready)
                snprintf(m2, sizeof m2, "or tap the chip to copy within %s", ready->label);
            else
                snprintf(m2, sizeof m2, "%s", p == PANE_SRC ? "" : "then choose it with the chip above");
        }
        text_center(F(1, 16), x, y + h / 2 - SC(30), w, SC(30), wait ? C_ACCENT : C_DIM, m1);
        text_center(fs, x, y + h / 2, w, SC(24), C_FAINT, m2);
        return;
    }
    if (pn->err) {
        snprintf(b, sizeof b, "Cannot open this folder (%s)", strerror(-pn->err));
        text_center(fs, x, y + h / 2 - SC(12), w, SC(24), C_DANGER, b);
        return;
    }
    if (pn->ls.n == 0) {
        text_center(F(0, 15), x, y + h / 2 - SC(12), w, SC(24), C_FAINT, "This folder is empty");
        return;
    }
    gfx_clip(S, x, y, w, h);
    int first = pn->scroll / rowh;
    for (int i = first; i < pn->ls.n; i++) {
        int ry = y + i * rowh - pn->scroll;
        if (ry >= y + h)
            break;
        const entry_t *e = &pn->ls.e[i];
        int sel = p == PANE_SRC && pn->sel && pn->sel[i];
        if (sel)
            draw_rect(S, x, ry, w, rowh, C_SEL);
        draw_rect(S, x + SC(12), ry + rowh - 1, w - SC(24), 1, C_LINE);
        int ix = x + SC(14);
        if (p == PANE_SRC) {
            checkbox(ix, ry + (rowh - SC(26)) / 2, SC(26), sel);
            hit(x, ry, SC(52), rowh, A_CHECK, p, i);
            ix += SC(40);
        }
        int is = SC(22);
        if (e->is_dir)
            icon_folder(ix, ry + (rowh - is) / 2, is);
        else
            icon_file(ix, ry + (rowh - is) / 2, is);
        if (e->is_dir) {
            if (e->nitems >= 1000)
                snprintf(sz, sizeof sz, "999+ items");
            else if (e->nitems >= 0)
                snprintf(sz, sizeof sz, "%d item%s", e->nitems, e->nitems == 1 ? "" : "s");
            else
                sz[0] = 0;
        } else {
            fmt_size(sz, sizeof sz, e->size);
        }
        int sw = text_w(fs, sz);
        int nx = ix + is + SC(12);
        int dimmed = p == PANE_DST && !e->is_dir;
        text_mid(fn, nx, ry, rowh, dimmed ? C_FAINT : C_TEXT, e->name, x + w - nx - sw - SC(28));
        text_mid(fs, x + w - SC(16) - sw, ry, rowh, C_DIM, sz, 0);
        hit(p == PANE_SRC ? x + SC(52) : x, ry, p == PANE_SRC ? w - SC(52) : w, rowh, A_ROW, p, i);
    }
    /* scroll bar */
    int content = pn->ls.n * rowh;
    if (content > h) {
        int bh = MAX(SC(30), h * h / content);
        int by = y + (int)((int64_t)(h - bh) * pn->scroll / (content - h));
        draw_rrect(S, x + w - SC(5), by, SC(3), bh, SC(1), C_FAINT);
    }
    gfx_unclip(S);
}

int ui_list_content_h(int p)
{
    return A.pane[p].ls.n * A.row_h;
}

static void bottom_bar(int y, int h)
{
    draw_rect(S, 0, y, S->w, h, C_BAR);
    draw_rect(S, 0, y, S->w, 1, C_LINE);
    uint64_t bytes = 0;
    int n = pane_nsel(&bytes);
    char b[128], sz[32];
    const drive_t *dd = pane_drive(PANE_DST);
    int same = dd && pane_drive(PANE_SRC) && !strcmp(A.pane[0].drive, A.pane[1].drive) &&
               !strcmp(A.pane[0].rel, A.pane[1].rel);
    if (n) {
        const pane_t *sp = &A.pane[PANE_SRC];
        int dirs = 0;
        for (int i = 0; i < sp->ls.n; i++)
            dirs += sp->sel[i] && sp->ls.e[i].is_dir;
        int files = n - dirs;
        char fpart[64] = "", dpart[48] = "";
        fmt_size(sz, sizeof sz, bytes);
        if (files)
            snprintf(fpart, sizeof fpart, "%d file%s (%s)", files, files == 1 ? "" : "s", sz);
        if (dirs)
            snprintf(dpart, sizeof dpart, "%d folder%s", dirs, dirs == 1 ? "" : "s");
        snprintf(b, sizeof b, "%s%s%s selected", dpart, dirs && files ? ", " : "", fpart);
    } else {
        snprintf(b, sizeof b, "%s", pane_drive(PANE_SRC) ? "Tick files and folders to copy" : "");
    }
    int bh = h - SC(16), by = y + SC(8);
    const char *copy = "Copy here  \xE2\x96\xB6";
    int cw = button_w(copy) + SC(16);
    if (n && !dd) {
        /* nothing to copy to yet: the button chooses the TO drive */
        copy = "Choose TO drive  \xE2\x96\xB6";
        cw = button_w(copy) + SC(16);
    }
    int cx = S->w - SC(12) - cw;
    if (n && !dd)
        button(cx, by, cw, bh, copy, B_ACCENT, A_CHIP, PANE_DST, 0);
    else
        button(cx, by, cw, bh, copy, n && !same ? B_ACCENT : B_DISABLED, A_COPY, 0, 0);
    int x = cx - SC(10);
    if (n) {
        int w = button_w("Clear");
        x -= w;
        button(x, by, w, bh, "Clear", B_NORMAL, A_CLEAR, 0, 0);
        x -= SC(8);
    }
    if (pane_drive(PANE_SRC) && A.pane[0].ls.n) {
        int w = button_w("Select all");
        x -= w;
        button(x, by, w, bh, "Select all", B_NORMAL, A_SELALL, 0, 0);
        x -= SC(8);
    }
    text_mid(F(n ? 1 : 0, 16), SC(16), y, h, n ? C_TEXT : C_DIM, b, x - SC(24));
    if (same && n)
        text_mid(F(0, 12), SC(16), y + h / 2, h / 2, C_WARN, "Open a different folder on the right", x - SC(24));
    else if (n && !dd)
        text_mid(F(0, 12), SC(16), y + h / 2, h / 2, C_WARN, "Choose where to copy to", x - SC(24));
}

static void no_drives(int y)
{
    int h = S->h - y, cy = y + h / 2 - SC(50);
    icon_usb(S->w / 2, cy - SC(20), SC(90));
    const drive_t *d = NULL;
    for (int i = 0; i < A.ndrives && !d; i++)
        if (A.drives[i].state != DS_READY)
            d = &A.drives[i];
    if (d) {
        char b[160];
        text_center(F(1, 22), 0, cy + SC(40), S->w, SC(32), d->state == DS_WAIT ? C_ACCENT : C_DANGER, d->note);
        if (d->partno)
            snprintf(b, sizeof b, "%s, partition %d (%s)", d->model, d->partno, d->label);
        else
            snprintf(b, sizeof b, "%s (%s)", d->model, d->label);
        text_center(F(0, 16), 0, cy + SC(74), S->w, SC(26), C_DIM, b);
        text_center(F(0, 14), 0, cy + SC(118), S->w, SC(24), C_FAINT,
                    d->state == DS_WAIT ? "A hard disk can take up to a minute to start."
                                        : "Use a FAT32, exFAT, NTFS or ext4 drive. A bus-powered hard disk may need a powered hub.");
        return;
    }
    text_center(F(1, 22), 0, cy + SC(40), S->w, SC(32), C_TEXT, "Plug in the drive to copy FROM");
    text_center(F(0, 16), 0, cy + SC(74), S->w, SC(26), C_DIM,
                "and the drive to copy TO (or one drive for both).");
    text_center(F(0, 14), 0, cy + SC(118), S->w, SC(24), C_FAINT,
                "FAT32, exFAT, NTFS and ext4 drives and USB card readers work.");
}

static void view_home(void)
{
    int y = top_bar(APP_NAME, 0);
    int bh = SC(48);
    int gx = S->w - SC(8) - bh;
    draw_rrect(S, gx, SC(4), bh - SC(8), bh - SC(8), SC(8), C_PANEL2);
    text_center(F(0, 22), gx, SC(4), bh - SC(8), bh - SC(8), C_TEXT, "\xE2\x9A\x99"); /* gear */
    hit(gx - SC(4), 0, bh + SC(4), bh, A_SETTINGS, 0, 0);
    if (drives_ready()) {
        const char *sw = "\xE2\x87\x84  Swap";
        int w = button_w(sw);
        int x = gx - SC(10) - w;
        int can = pane_drive(PANE_SRC) || pane_drive(PANE_DST);
        button(x, SC(6), w, bh - SC(12), sw, can ? B_NORMAL : B_DISABLED, A_SWAP, 0, 0);
    }
    if (!drives_ready()) {
        no_drives(y);
        return;
    }
    int foot = SC(64);
    int ph = S->h - y - foot;
    int w0 = S->w / 2;
    pane_draw(PANE_SRC, 0, y, w0 - 1, ph);
    draw_rect(S, w0 - 1, y, 2, ph, C_LINE);
    pane_draw(PANE_DST, w0 + 1, y, S->w - w0 - 1, ph);
    bottom_bar(S->h - foot, foot);
}

/* ------------------------------------------------------------------ dialogs */

static void shade(void)
{
    draw_rect(S, 0, 0, S->w, S->h, C_SHADE);
    hit(0, 0, S->w, S->h, A_BLOCK, 0, 0);
}

static void dialog_box(int w, int h, int *x, int *y)
{
    w = MIN(w, S->w - SC(16));
    h = MIN(h, S->h - SC(16));
    *x = (S->w - w) / 2;
    *y = (S->h - h) / 2;
    draw_rrect(S, *x, *y, w, h, SC(14), C_PANEL);
    hit(*x, *y, w, h, A_BLOCK, 0, 0);
}

/* a disk heading is shown above the first partition of each physical disk */
static int pick_heading(int i)
{
    const drive_t *d = &A.drives[i];
    return d->disk[0] && (i == 0 || strcmp(A.drives[i - 1].disk, d->disk));
}

static void dlg_pick(void)
{
    shade();
    int n = A.ndrives, nhead = 0;
    for (int i = 0; i < n; i++)
        nhead += pick_heading(i);
    int hh = SC(30), rh = SC(64);
    int fixed = SC(60) + SC(70);
    int room = S->h - SC(16) - fixed - nhead * hh;
    if (n && n * rh > room)
        rh = MAX(SC(44), room / n);
    int w = SC(560), h = fixed + MAX(n, 1) * rh + nhead * hh;
    int x, y;
    dialog_box(w, h, &x, &y);
    w = MIN(w, S->w - SC(16));
    text_mid(F(1, 18), x + SC(20), y + SC(8), SC(48), C_TEXT,
             A.pick_pane == PANE_SRC ? "Choose the drive to copy from" : "Choose the drive to copy to", w - SC(40));
    int ry = y + SC(60);
    char b[128], u[32], t[32];
    gfx_clip(S, x, ry, w, y + h - SC(66) - ry);
    for (int i = 0; i < n; i++) {
        const drive_t *d = &A.drives[i];
        if (pick_heading(i)) {
            fmt_size(t, sizeof t, d->disk_size);
            if (d->nparts > 1)
                snprintf(b, sizeof b, "%s  \xC2\xB7  %s  \xC2\xB7  %d partitions", d->model, t, d->nparts);
            else
                snprintf(b, sizeof b, "%s  \xC2\xB7  %s", d->model, t);
            draw_rect(S, x + SC(16), ry + hh - 1, w - SC(32), 1, C_LINE);
            text_mid(F(1, 13), x + SC(20), ry, hh, C_DIM, b, w - SC(40));
            ry += hh;
        }
        int ready = d->state == DS_READY;
        int cur = ready && !strcmp(d->dir, A.pane[A.pick_pane].drive);
        int in = d->disk[0] && d->nparts > 1 ? SC(14) : 0; /* partitions indented under their disk */
        if (cur)
            draw_rect(S, x, ry, w, rh, C_SEL);
        float cxr = (float)(x + in + SC(30)), cyr = (float)(ry + rh / 2);
        draw_circle(S, cxr, cyr, (float)SC(8), cur ? C_ACCENT : C_FAINT);
        if (!cur)
            draw_circle(S, cxr, cyr, (float)SC(6), C_PANEL);
        int tx = x + in + SC(50);
        if (d->partno && d->nparts > 1)
            snprintf(b, sizeof b, "%s  \xC2\xB7  Partition %d", d->label, d->partno);
        else
            snprintf(b, sizeof b, "%s", d->label);
        text_mid(F(1, 17), tx, ry + SC(4), rh / 2, ready ? C_TEXT : C_DIM, b, w / 2 - SC(40) - in);
        if (ready) {
            fmt_size(u, sizeof u, d->total - d->avail);
            fmt_size(t, sizeof t, d->total);
            snprintf(b, sizeof b, "%s   %s used of %s%s", storage_fs_name(d->fstype), u, t,
                     d->rw && !d->is_static ? "   (writable)" : "");
            text_mid(F(0, 13), tx, ry + rh / 2 - SC(2), rh / 2, C_DIM, b, w - SC(140) - in);
            progress_bar(x + w / 2 + SC(10), ry + SC(16), w / 2 - SC(100), SC(8),
                         d->total ? (double)(d->total - d->avail) / (double)d->total : 0, C_ACCENT);
            hit(x, ry, w - SC(70), rh, A_PICK, A.pick_pane, i);
            int ex = x + w - SC(58);
            draw_rrect(S, ex, ry + SC(10), SC(44), rh - SC(20), SC(8), C_PANEL2);
            icon_eject(ex + SC(12), ry + rh / 2 - SC(10), SC(20), C_TEXT);
            hit(ex - SC(6), ry, SC(64), rh, A_EJECT, A.pick_pane, i);
        } else {
            fmt_size(t, sizeof t, d->total);
            snprintf(b, sizeof b, "%s   %s", d->note, t);
            text_mid(F(0, 13), tx, ry + rh / 2 - SC(2), rh / 2, d->state == DS_WAIT ? C_ACCENT : C_DANGER, b,
                     w - SC(80) - in);
            hit(x, ry, w, rh, A_BLOCK, A.pick_pane, i);
        }
        ry += rh;
    }
    gfx_unclip(S);
    if (!n)
        text_mid(F(0, 15), x + SC(20), ry, rh, C_DIM, "No drive connected.", w);
    button(x + w - SC(20) - button_w("Close"), y + h - SC(60), button_w("Close"), SC(44), "Close", B_NORMAL,
           A_CLOSE, 0, 0);
}

static void dlg_confirm(void)
{
    shade();
    int x, y, w = SC(600), h = SC(400);
    dialog_box(w, h, &x, &y);
    w = MIN(w, S->w - SC(16));
    h = MIN(h, S->h - SC(16));
    const copy_status_t *st = &A.st;
    const drive_t *sd = pane_drive(PANE_SRC), *dd = pane_drive(PANE_DST);
    char b[PATH_MAX + 64], sz[32], fr[32];
    uint64_t selbytes = 0;
    int nsel = pane_nsel(&selbytes);
    int lx = x + SC(24), lw = w - SC(48), ly = y + SC(16);
    int ready = st->state == CS_READY;
    if (ready) {
        fmt_size(sz, sizeof sz, st->bytes_total);
        snprintf(b, sizeof b, "Copy %d item%s (%s, %d file%s)?", nsel, nsel == 1 ? "" : "s", sz, st->files_total,
                 st->files_total == 1 ? "" : "s");
    } else {
        snprintf(b, sizeof b, "Counting files\xE2\x80\xA6 %d so far", st->files_total);
    }
    text_mid(F(1, 19), lx, ly, SC(34), C_TEXT, b, lw);
    ly += SC(44);
    snprintf(b, sizeof b, "%s:/%s", sd ? sd->label : "?", A.pane[0].rel);
    text_mid(F(0, 14), lx, ly, SC(24), C_DIM, "From", 0);
    text_mid(F(0, 15), lx + SC(56), ly, SC(24), C_TEXT, b, lw - SC(56));
    ly += SC(26);
    snprintf(b, sizeof b, "%s:/%s", dd ? dd->label : "?", A.pane[1].rel);
    text_mid(F(0, 14), lx, ly, SC(24), C_DIM, "To", 0);
    text_mid(F(0, 15), lx + SC(56), ly, SC(24), C_TEXT, b, lw - SC(56));
    ly += SC(30);

    /* warnings */
    int blocked = !ready;
    if (ready && dd) {
        if (st->fatal[0]) {
            text_mid(F(1, 14), lx, ly, SC(24), C_DANGER, st->fatal, lw);
            ly += SC(24);
            blocked = 1;
        } else if (st->bytes_total > dd->avail && dd->total) {
            fmt_size(fr, sizeof fr, dd->avail);
            snprintf(b, sizeof b, "\xE2\x9C\x96 Not enough space: needs %s, %s free.", sz, fr);
            text_mid(F(1, 14), lx, ly, SC(24), C_DANGER, b, lw);
            ly += SC(24);
            blocked = 1;
        } else {
            fmt_size(fr, sizeof fr, dd->avail - st->bytes_total);
            snprintf(b, sizeof b, "Free after copying: %s", fr);
            text_mid(F(0, 14), lx, ly, SC(24), C_DIM, b, lw);
            ly += SC(24);
        }
        if (st->too_big) {
            snprintf(b, sizeof b, "\xE2\x9A\xA0 %d file%s larger than 4 GB: FAT32 cannot store %s (skipped).",
                     st->too_big, st->too_big == 1 ? " is" : "s are", st->too_big == 1 ? "it" : "them");
            text_mid(F(0, 14), lx, ly, SC(24), C_WARN, b, lw);
            ly += SC(24);
        }
        if (st->errors) {
            snprintf(b, sizeof b, "\xE2\x9A\xA0 %d item%s could not be read and will be listed as errors.",
                     st->errors, st->errors == 1 ? "" : "s");
            text_mid(F(0, 14), lx, ly, SC(24), C_WARN, b, lw);
            ly += SC(24);
        }
    }
    ly += SC(8);
    text_mid(F(0, 14), lx, ly, SC(24), C_DIM, "If a file already exists:", lw);
    ly += SC(28);
    int bx = lx;
    for (int i = 0; i < CONFLICT_COUNT; i++) {
        int bw = button_w(conflict_names[i]);
        button(bx, ly, bw, SC(40), conflict_names[i], A.job_conflict == i ? B_SELECTED : B_NORMAL, A_CONFLICT, 0,
               i);
        bx += bw + SC(8);
    }
    ly += SC(52);
    checkbox(lx, ly + SC(4), SC(26), A.job_verify);
    text_mid(F(0, 15), lx + SC(38), ly, SC(34), C_TEXT, "Verify copies (read back and compare, slower)",
             lw - SC(38));
    hit(lx, ly, lw, SC(34), A_VERIFY, 0, 0);

    int by = y + h - SC(62);
    const char *go = "Start copy  \xE2\x96\xB6";
    int gw = button_w(go) + SC(10);
    button(x + w - SC(20) - gw, by, gw, SC(46), go, blocked ? B_DISABLED : B_ACCENT, A_START, 0, 0);
    int cw = button_w("Cancel");
    button(x + w - SC(32) - gw - cw, by, cw, SC(46), "Cancel", B_NORMAL, A_CLOSE, 0, 0);
}

static void dlg_simple(const char *title, uint32_t tc, const char *text, const char *b1, int a1, int s1,
                       const char *b2, int a2, int s2)
{
    shade();
    int x, y, w = SC(520), h = SC(220);
    dialog_box(w, h, &x, &y);
    w = MIN(w, S->w - SC(16));
    h = MIN(h, S->h - SC(16));
    text_mid(F(1, 19), x + SC(24), y + SC(14), SC(36), tc, title, w - SC(48));
    /* the text in up to three lines, broken at spaces */
    font_t *f = F(0, 15);
    const char *p = text;
    int ly = y + SC(60);
    for (int line = 0; line < 4 && p && *p; line++) {
        char buf[256];
        int best = 0, i = 0, maxw = w - SC(48);
        while (p[i] && i < (int)sizeof buf - 1) {
            buf[i] = p[i];
            buf[i + 1] = 0;
            if (text_w(f, buf) > maxw)
                break;
            if (p[i] == ' ' || !p[i + 1])
                best = i + 1;
            i++;
        }
        if (!best)
            best = i ? i : 1;
        snprintf(buf, sizeof buf, "%.*s", best, p);
        text_mid(f, x + SC(24), ly, SC(26), C_DIM, buf, maxw);
        ly += SC(26);
        p += best;
        while (*p == ' ')
            p++;
    }
    int by = y + h - SC(62), bx = x + w - SC(20);
    int w1 = button_w(b1) + SC(10);
    bx -= w1;
    button(bx, by, w1, SC(46), b1, s1, a1, 0, 0);
    if (b2) {
        int w2 = button_w(b2);
        bx -= w2 + SC(12);
        button(bx, by, w2, SC(46), b2, s2, a2, 0, 0);
    }
}

static void dlg_done(void)
{
    const copy_status_t *st = &A.st;
    char t[96], l1[128], l2[96], l3[96], d[32], sz[32];
    uint64_t copied_bytes = st->bytes_done;
    fmt_size(sz, sizeof sz, copied_bytes);
    fmt_duration(d, sizeof d, (double)(st->t_end - st->t_start) / 1000.0);
    uint32_t tc = C_ACCENT;
    if (st->fatal[0]) {
        snprintf(t, sizeof t, "\xE2\x9C\x96 Copy stopped");
        tc = C_DANGER;
    } else if (st->cancelled) {
        snprintf(t, sizeof t, "Copy cancelled");
        tc = C_WARN;
    } else if (st->errors) {
        snprintf(t, sizeof t, "Finished with %d error%s", st->errors, st->errors == 1 ? "" : "s");
        tc = C_WARN;
    } else {
        snprintf(t, sizeof t, "\xE2\x9C\x94 Copy finished");
    }
    snprintf(l1, sizeof l1, "%d file%s copied (%s) in %s", st->files_copied, st->files_copied == 1 ? "" : "s", sz, d);
    snprintf(l2, sizeof l2, "%d skipped (already there)", st->files_skipped);
    snprintf(l3, sizeof l3, "%d error%s", st->errors, st->errors == 1 ? "" : "s");

    shade();
    int x, y, w = SC(560), h = SC(270);
    dialog_box(w, h, &x, &y);
    w = MIN(w, S->w - SC(16));
    h = MIN(h, S->h - SC(16));
    int lx = x + SC(24), ly = y + SC(14);
    text_mid(F(1, 20), lx, ly, SC(36), tc, t, w - SC(48));
    ly += SC(46);
    if (st->fatal[0]) {
        text_mid(F(1, 15), lx, ly, SC(24), C_DANGER, st->fatal, w - SC(48));
        ly += SC(26);
    }
    text_mid(F(0, 16), lx, ly, SC(26), C_TEXT, l1, w - SC(48));
    ly += SC(26);
    text_mid(F(0, 15), lx, ly, SC(24), C_DIM, l2, w - SC(48));
    ly += SC(24);
    text_mid(F(0, 15), lx, ly, SC(24), st->errors ? C_DANGER : C_DIM, l3, w - SC(48));

    int by = y + h - SC(62), bx = x + w - SC(20);
    int ok = button_w("OK") + SC(24);
    bx -= ok;
    button(bx, by, ok, SC(46), "OK", B_ACCENT, A_DONE_OK, 0, 0);
    const drive_t *dd = pane_drive(PANE_DST);
    if (dd && !dd->is_static) {
        char e[96];
        snprintf(e, sizeof e, "Eject %s", dd->label);
        int ew = MIN(button_w(e), w / 2 - SC(40));
        bx -= ew + SC(10);
        button(bx, by, ew, SC(46), e, B_NORMAL, A_DONE_EJECT, 0, 0);
    }
    if (st->errors) {
        int dw = button_w("Details");
        bx -= dw + SC(10);
        button(bx, by, dw, SC(46), "Details", B_NORMAL, A_DETAILS, 0, 0);
    }
}

static void dlg_details(void)
{
    shade();
    int x, y, w = S->w - SC(60), h = S->h - SC(60);
    dialog_box(w, h, &x, &y);
    w = MIN(w, S->w - SC(16));
    h = MIN(h, S->h - SC(16));
    const char *const *lines;
    int n = copy_error_lines(&lines);
    char t[64];
    snprintf(t, sizeof t, "Problems (%d)", A.st.errors);
    text_mid(F(1, 18), x + SC(20), y + SC(10), SC(36), C_TEXT, t, w);
    int ly = y + SC(54), lh = SC(26);
    int fit = (h - SC(54) - SC(70)) / lh;
    if (A.details_scroll > MAX(0, n - fit))
        A.details_scroll = MAX(0, n - fit);
    for (int i = A.details_scroll; i < n && i < A.details_scroll + fit; i++, ly += lh)
        text_mid(F(0, 14), x + SC(20), ly, lh, C_DIM, lines[i], w - SC(40));
    int by = y + h - SC(60);
    button(x + w - SC(20) - button_w("Close"), by, button_w("Close"), SC(44), "Close", B_NORMAL, A_CLOSE, 0, 0);
    if (n > fit) {
        button(x + SC(20), by, SC(64), SC(44), "\xE2\x96\xB2", A.details_scroll ? B_NORMAL : B_DISABLED, A_UP, 9,
               fit);
        button(x + SC(94), by, SC(64), SC(44), "\xE2\x96\xBC", A.details_scroll < n - fit ? B_NORMAL : B_DISABLED,
               A_ROW, 9, fit);
    }
}

/* a list of choices (touch orientation, screen size) */
static void dlg_list(const char *title, int n, const char *(*name)(int), int cur_i, int action)
{
    shade();
    int rh = SC(44), x, y, w = SC(380), h = SC(60) + n * rh + SC(10);
    dialog_box(w, h, &x, &y);
    w = MIN(w, S->w - SC(16));
    text_mid(F(1, 18), x + SC(20), y + SC(8), SC(44), C_TEXT, title, w);
    int ry = y + SC(56);
    int fit = MAX(1, (MIN(h, S->h - SC(16)) - SC(60)) / rh);
    for (int i = 0; i < n && i < fit; i++, ry += rh) {
        int cur = cur_i == i;
        if (cur)
            draw_rect(S, x, ry, w, rh, C_SEL);
        text_mid(F(cur, 16), x + SC(24), ry, rh, cur ? C_ACCENT : C_TEXT, name(i), w - SC(48));
        hit(x, ry, w, rh, action, 0, i);
    }
}

static void dlg_orient(void)
{
    dlg_list("Touch orientation", 8, orient_name, A.set.touch_orient, A_ORIENT_PICK);
}

static void dlg_screen(void)
{
    dlg_list("Screen size", screen_count(), screen_name, A.set.screen, A_SCREEN_PICK);
}

/* ------------------------------------------------------------------ settings */

/* ------------------------------------------------------------------ copying */

static void view_copy(void)
{
    top_bar("Copying\xE2\x80\xA6", 0);
    const copy_status_t *st = &A.st;
    char b[PATH_MAX + 32], x1[32], x2[32];
    int W = S->w, cy = SC(48) + (S->h - SC(48)) / 2 - SC(150);
    double frac = st->bytes_total ? (double)st->bytes_done / (double)st->bytes_total
                                  : (st->files_total ? (double)st->files_done / st->files_total : 0);
    snprintf(b, sizeof b, "%d %%", (int)(frac * 100));
    text_center(F(1, 54), 0, cy, W, SC(80), C_TEXT, b);
    cy += SC(90);
    int bx = SC(60), bw = W - SC(120);
    progress_bar(bx, cy, bw, SC(18), frac, C_ACCENT);
    cy += SC(36);
    fmt_size(x1, sizeof x1, st->bytes_done);
    fmt_size(x2, sizeof x2, st->bytes_total);
    snprintf(b, sizeof b, "%s of %s", x1, x2);
    text_mid(F(0, 17), bx, cy, SC(28), C_TEXT, b, bw / 2);
    snprintf(b, sizeof b, "%d of %d files", st->files_done, st->files_total);
    text_mid(F(0, 17), bx + bw / 2, cy, SC(28), C_TEXT, b, bw / 2);
    cy += SC(30);
    if (st->speed > 1) {
        fmt_size(x1, sizeof x1, (uint64_t)st->speed);
        snprintf(b, sizeof b, "%s/s", x1);
        text_mid(F(0, 16), bx, cy, SC(28), C_DIM, b, bw / 2);
        double left = (double)(st->bytes_total - MIN(st->bytes_done, st->bytes_total)) / st->speed;
        fmt_duration(x1, sizeof x1, left);
        snprintf(b, sizeof b, "about %s left", x1);
        text_mid(F(0, 16), bx + bw / 2, cy, SC(28), C_DIM, b, bw / 2);
    }
    cy += SC(44);
    snprintf(b, sizeof b, "%s %s", st->verifying ? "Verifying:" : "Now:", st->current);
    text_mid(F(0, 15), bx, cy, SC(26), C_TEXT, b, bw);
    cy += SC(28);
    const drive_t *sd = pane_drive(PANE_SRC), *dd = pane_drive(PANE_DST);
    snprintf(b, sizeof b, "%s:/%s  \xE2\x86\x92  %s:/%s", sd ? sd->label : "?", A.pane[0].rel, dd ? dd->label : "?",
             A.pane[1].rel);
    text_mid(F(0, 14), bx, cy, SC(26), C_DIM, b, bw);
    if (st->errors) {
        cy += SC(28);
        snprintf(b, sizeof b, "%d problem%s so far", st->errors, st->errors == 1 ? "" : "s");
        text_mid(F(1, 14), bx, cy, SC(26), C_WARN, b, bw);
    }
    const char *c = "\xE2\x9C\x96  Cancel";
    int cw = button_w(c) + SC(10);
    button(W - SC(24) - cw, S->h - SC(70), cw, SC(50), c, st->state == CS_COPYING ? B_NORMAL : B_DISABLED, A_STOP,
           0, 0);
}

/* ------------------------------------------------------------------ settings */

static int setting_row(int y, const char *label)
{
    int rh = SC(54);
    draw_rect(S, SC(16), y + rh - 1, S->w - SC(32), 1, C_LINE);
    text_mid(F(0, 16), SC(24), y, rh, C_TEXT, label, S->w / 3);
    return rh;
}

static void toggle(int x, int y, int on, int action)
{
    int w = SC(56), h = SC(30);
    draw_rrect(S, x, y, w, h, h / 2, on ? C_ACCENT : C_TRACK);
    draw_circle(S, (float)(on ? x + w - h / 2 : x + h / 2), (float)(y + h / 2), (float)(h / 2 - SC(4)),
                on ? C_ON_ACCENT : C_DIM);
    hit(x - SC(10), y - SC(14), w + SC(20), h + SC(28), action, 0, 0);
}

static void view_settings(void)
{
    int y = top_bar("Settings", 1) + SC(6);
    int cx = S->w / 3 + SC(10);
    int rh = setting_row(y, "If a file already exists");
    int bx = cx;
    for (int i = 0; i < CONFLICT_COUNT; i++) {
        int bw = button_w(conflict_names[i]);
        button(bx, y + SC(10), bw, rh - SC(20), conflict_names[i], A.set.conflict == i ? B_SELECTED : B_NORMAL,
               A_SET_CONFLICT, 0, i);
        bx += bw + SC(8);
    }
    y += rh;
    rh = setting_row(y, "Verify copies");
    toggle(cx, y + (rh - SC(30)) / 2, A.set.verify, A_SET_VERIFY);
    text_mid(F(0, 13), cx + SC(72), y, rh, C_DIM, "reads every copy back; about twice as slow", S->w - cx - SC(90));
    y += rh;
    rh = setting_row(y, "Show hidden files");
    toggle(cx, y + (rh - SC(30)) / 2, A.set.show_hidden, A_SET_HIDDEN);
    y += rh;
    rh = setting_row(y, "Touch orientation");
    char b[160];
    snprintf(b, sizeof b, "%s  \xE2\x96\xBE", orient_name(A.set.touch_orient));
    int ow = button_w(b);
    button(cx, y + SC(10), ow, rh - SC(20), b, B_NORMAL, A_SET_ORIENT, 0, 0);
    snprintf(b, sizeof b, "taps seen: %d", A.taps);
    text_mid(F(0, 13), cx + ow + SC(14), y, rh, C_DIM, b, S->w - cx - ow - SC(30));
    y += rh;
    rh = setting_row(y, "Screen size");
    snprintf(b, sizeof b, "%s  \xE2\x96\xBE", screen_name(A.set.screen));
    ow = button_w(b);
    button(cx, y + SC(10), ow, rh - SC(20), b, B_NORMAL, A_SET_SCREEN, 0, 0);
    text_mid(F(0, 13), cx + ow + SC(14), y, rh, C_DIM, "if the edges of the picture are cut off",
             S->w - cx - ow - SC(30));
    y += rh + SC(8);

    font_t *f = F(0, 13);
    text_mid(f, SC(24), y, SC(22), C_DIM, A.screen_info, S->w - SC(48));
    y += SC(22);
    text_mid(f, SC(24), y, SC(22), C_DIM, A.kernel, S->w - SC(48));
    y += SC(22);
    text_mid(f, SC(24), y, SC(22), C_FAINT, A.touch_info, S->w - SC(48));

    int by = S->h - SC(70), bw = SC(190);
    button(S->w / 2 - bw - SC(10), by, bw, SC(50), "Power off", B_DANGER, A_POWEROFF, 0, 0);
    button(S->w / 2 + SC(10), by, bw, SC(50), "Restart", B_NORMAL, A_REBOOT, 0, 0);
}

/* ------------------------------------------------------------------ entry */

void ui_render(void)
{
    S = gfx_surface();
    if (!S)
        return;
    float u = MIN(S->w / 800.0f, S->h / 480.0f);
    su = u <= 1 ? (u < 0.6f ? 0.6f : u) : 1 + (u - 1) * 0.6f;
    A.nhits = 0;
    gfx_unclip(S);
    draw_rect(S, 0, 0, S->w, S->h, C_BG);

    switch (A.view) {
    case V_SETTINGS: view_settings(); break;
    case V_COPY: view_copy(); break;
    default: view_home(); break;
    }
    switch (A.overlay) {
    case O_PICK: dlg_pick(); break;
    case O_CONFIRM: dlg_confirm(); break;
    case O_STOP_ASK:
        dlg_simple("Stop copying?", C_TEXT, "Files copied so far are kept. The file being copied now is removed.",
                   "Stop", A_STOP_YES, B_DANGER, "Keep copying", A_STOP_NO, B_NORMAL);
        break;
    case O_DONE: dlg_done(); break;
    case O_DETAILS: dlg_details(); break;
    case O_MSG: dlg_simple(A.msg_title, C_TEXT, A.msg_text, "OK", A_MSG_OK, B_ACCENT, NULL, 0, 0); break;
    case O_ORIENT: dlg_orient(); break;
    case O_SCREEN: dlg_screen(); break;
    case O_POWER_ASK:
        dlg_simple(A.power_reboot ? "Restart BSCopy?" : "Power off?", C_TEXT,
                   A.power_reboot ? "All drives are ejected first."
                                  : "All drives are ejected first. Unplug the power when the screen is dark.",
                   A.power_reboot ? "Restart" : "Power off", A_POWER_YES, A.power_reboot ? B_ACCENT : B_DANGER,
                   "Cancel", A_MSG_OK, B_NORMAL);
        break;
    }
    gfx_present(0, 0, S->w, S->h);
}
