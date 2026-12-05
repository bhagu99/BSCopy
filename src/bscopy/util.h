/* util.h - small helpers shared by all BSCopy modules */
#ifndef BSC_UTIL_H
#define BSC_UTIL_H

#include <stddef.h>
#include <stdint.h>

#define ARRAY_LEN(a) (sizeof(a) / sizeof((a)[0]))
#define CLAMP(v, lo, hi) ((v) < (lo) ? (lo) : ((v) > (hi) ? (hi) : (v)))
#ifndef MIN
#define MIN(a, b) ((a) < (b) ? (a) : (b))
#endif
#ifndef MAX
#define MAX(a, b) ((a) > (b) ? (a) : (b))
#endif

void bsc_log(const char *fmt, ...) __attribute__((format(printf, 1, 2)));
#define LOG(...) bsc_log(__VA_ARGS__)

int64_t now_ms(void);

void *xmalloc(size_t n);
void *xcalloc(size_t n, size_t sz);
void *xrealloc(void *p, size_t n);
char *xstrdup(const char *s);
char *xasprintf(const char *fmt, ...) __attribute__((format(printf, 1, 2)));

/* Copies at most dstsz-1 bytes and never splits a UTF-8 sequence. */
void str_copy(char *dst, size_t dstsz, const char *src);
int str_ends_with_ci(const char *s, const char *suffix);
int str_starts_with(const char *s, const char *prefix);
/* Case-insensitive "natural" compare: "2 file" < "10 file". */
int natcmp(const char *a, const char *b);

const char *path_basename(const char *p);
char *path_dirname_dup(const char *p);
int path_is_under(const char *path, const char *dir);

/* Decodes one UTF-8 code point and advances *s. Returns 0 at end of string. */
uint32_t utf8_next(const char **s);

int write_file_atomic(const char *path, const void *data, size_t len);
int mkdir_p(const char *path);
int read_small_file(const char *path, char *buf, size_t n);

#endif
