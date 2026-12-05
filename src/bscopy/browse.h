/* browse.h - folder listings for the two panes */
#ifndef BSC_BROWSE_H
#define BSC_BROWSE_H

#include <stdint.h>

typedef struct {
    char *name;
    int is_dir;
    uint64_t size;  /* files */
    int nitems;     /* folders: entries inside (-1 unknown), capped at 1000 */
} entry_t;

typedef struct {
    entry_t *e;
    int n;
} listing_t;

/* Folders first, then files, each in natural order. Hidden entries (dot
 * files, Windows system folders, BSCopy's own partial files) are left out
 * unless show_hidden. Returns 0, or -errno. */
int browse_list(const char *dir, int show_hidden, listing_t *out);
void browse_free(listing_t *l);
/* names that are never shown or copied implicitly */
int browse_is_hidden(const char *name);
/* BSCopy's in-progress file name prefix */
#define PART_PREFIX ".bscopy-"

#endif
