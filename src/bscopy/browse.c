/* browse.c - folder listings */
#include "browse.h"
#include "util.h"

#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>
#include <unistd.h>

int browse_is_hidden(const char *name)
{
    return name[0] == '.' || !strcasecmp(name, "System Volume Information") || !strcasecmp(name, "$RECYCLE.BIN") ||
           !strcasecmp(name, "$Recycle.Bin") || !strcmp(name, "lost+found");
}

static int count_items(int dfd, const char *name)
{
    int fd = openat(dfd, name, O_RDONLY | O_DIRECTORY | O_CLOEXEC);
    if (fd < 0)
        return -1;
    DIR *d = fdopendir(fd);
    if (!d) {
        close(fd);
        return -1;
    }
    int n = 0;
    struct dirent *de;
    while ((de = readdir(d)) && n < 1000)
        if (!browse_is_hidden(de->d_name))
            n++;
    closedir(d);
    return n;
}

static int cmp_entry(const void *a, const void *b)
{
    const entry_t *x = a, *y = b;
    if (x->is_dir != y->is_dir)
        return y->is_dir - x->is_dir;
    return natcmp(x->name, y->name);
}

int browse_list(const char *dir, int show_hidden, listing_t *out)
{
    out->e = NULL;
    out->n = 0;
    DIR *d = opendir(dir);
    if (!d)
        return -errno;
    int dfd = dirfd(d), cap = 0;
    /* item counts need one more folder read each: on a slow or busy hard
     * disk stop counting after a moment, the listing itself matters more */
    int64_t t0 = now_ms();
    struct dirent *de;
    while ((de = readdir(d))) {
        const char *nm = de->d_name;
        if (!strcmp(nm, ".") || !strcmp(nm, ".."))
            continue;
        if (!strncmp(nm, PART_PREFIX, strlen(PART_PREFIX)))
            continue;
        if (!show_hidden && browse_is_hidden(nm))
            continue;
        struct stat st;
        if (fstatat(dfd, nm, &st, 0) < 0)
            continue;
        if (!S_ISDIR(st.st_mode) && !S_ISREG(st.st_mode))
            continue;
        if (out->n == cap) {
            cap = cap ? cap * 2 : 64;
            out->e = xrealloc(out->e, (size_t)cap * sizeof *out->e);
        }
        entry_t *e = &out->e[out->n++];
        e->name = xstrdup(nm);
        e->is_dir = S_ISDIR(st.st_mode);
        e->size = e->is_dir ? 0 : (uint64_t)st.st_size;
        e->nitems = !e->is_dir ? 0 : now_ms() - t0 < 400 ? count_items(dfd, nm) : -1;
    }
    closedir(d);
    if (out->n)
        qsort(out->e, (size_t)out->n, sizeof *out->e, cmp_entry);
    return 0;
}

void browse_free(listing_t *l)
{
    for (int i = 0; i < l->n; i++)
        free(l->e[i].name);
    free(l->e);
    l->e = NULL;
    l->n = 0;
}
