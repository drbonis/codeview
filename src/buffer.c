/* buffer.c - text of one file, stored as an array of lines */
#include "buffer.h"
#include "util.h"

#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static void line_reserve(Line *l, int need)
{
    if (need + 1 <= l->cap)
        return;
    int c = l->cap ? l->cap : 16;
    while (c < need + 1)
        c *= 2;
    l->s = xrealloc(l->s, (size_t)c);
    l->cap = c;
}

static void insert_line(Buffer *b, int at, const char *s, int len)
{
    if (b->nlines == b->cap) {
        b->cap = b->cap ? b->cap * 2 : 64;
        b->lines = xrealloc(b->lines, sizeof(Line) * (size_t)b->cap);
    }
    memmove(&b->lines[at + 1], &b->lines[at], sizeof(Line) * (size_t)(b->nlines - at));
    Line *l = &b->lines[at];
    l->s = NULL;
    l->len = 0;
    l->cap = 0;
    line_reserve(l, len);
    memcpy(l->s, s, (size_t)len);
    l->s[len] = '\0';
    l->len = len;
    b->nlines++;
}

void buf_init_empty(Buffer *b, const char *path)
{
    memset(b, 0, sizeof(*b));
    snprintf(b->path, sizeof(b->path), "%s", path);
    b->final_nl = 1;
    insert_line(b, 0, "", 0);
}

int buf_load(Buffer *b, const char *path, char *err, size_t errlen)
{
    FILE *f = fopen(path, "rb");
    if (!f) {
        snprintf(err, errlen, "Cannot open %s: %s", path, strerror(errno));
        return -1;
    }

    size_t len = 0, cap = 65536, n;
    char *data = xmalloc(cap);
    while ((n = fread(data + len, 1, cap - len, f)) > 0) {
        len += n;
        if (len == cap) {
            cap *= 2;
            data = xrealloc(data, cap);
        }
    }
    int read_err = ferror(f);
    fclose(f);
    if (read_err) {
        snprintf(err, errlen, "Cannot read %s", path);
        free(data);
        return -1;
    }
    if (memchr(data, '\0', len)) {
        snprintf(err, errlen, "%s is a binary file", path);
        free(data);
        return -1;
    }

    Buffer nb;
    memset(&nb, 0, sizeof(nb));
    snprintf(nb.path, sizeof(nb.path), "%s", path);
    char *first_nl = memchr(data, '\n', len);
    nb.crlf = first_nl && first_nl > data && first_nl[-1] == '\r';
    nb.final_nl = len > 0 && data[len - 1] == '\n';

    size_t start = 0;
    for (size_t i = 0; i < len; i++) {
        if (data[i] != '\n')
            continue;
        size_t end = i;
        if (nb.crlf && end > start && data[end - 1] == '\r')
            end--;
        insert_line(&nb, nb.nlines, data + start, (int)(end - start));
        start = i + 1;
    }
    if (!nb.final_nl)
        insert_line(&nb, nb.nlines, data + start, (int)(len - start));
    free(data);

    buf_free(b);
    *b = nb;
    return 0;
}

int buf_save(Buffer *b, char *err, size_t errlen)
{
    FILE *f = fopen(b->path, "wb");
    if (!f) {
        snprintf(err, errlen, "Cannot write %s: %s", b->path, strerror(errno));
        return -1;
    }
    const char *eol = b->crlf ? "\r\n" : "\n";
    for (int i = 0; i < b->nlines; i++) {
        fwrite(b->lines[i].s, 1, (size_t)b->lines[i].len, f);
        if (i < b->nlines - 1 || b->final_nl)
            fputs(eol, f);
    }
    int bad = ferror(f);
    if (fclose(f) != 0 || bad) {
        snprintf(err, errlen, "Error while writing %s", b->path);
        return -1;
    }
    b->modified = 0;
    return 0;
}

void buf_free(Buffer *b)
{
    for (int i = 0; i < b->nlines; i++)
        free(b->lines[i].s);
    free(b->lines);
    b->lines = NULL;
    b->nlines = b->cap = 0;
}

void buf_insert(Buffer *b, int row, int col, const char *s, int n)
{
    Line *l = &b->lines[row];
    line_reserve(l, l->len + n);
    memmove(l->s + col + n, l->s + col, (size_t)(l->len - col));
    memcpy(l->s + col, s, (size_t)n);
    l->len += n;
    l->s[l->len] = '\0';
    b->modified = 1;
}

void buf_delete(Buffer *b, int row, int col, int n)
{
    Line *l = &b->lines[row];
    memmove(l->s + col, l->s + col + n, (size_t)(l->len - col - n));
    l->len -= n;
    l->s[l->len] = '\0';
    b->modified = 1;
}

void buf_split_line(Buffer *b, int row, int col)
{
    /* insert_line() may move the array, so copy the tail first */
    char *tail = xstrndup(b->lines[row].s + col, (size_t)(b->lines[row].len - col));
    int tail_len = b->lines[row].len - col;
    insert_line(b, row + 1, tail, tail_len);
    free(tail);
    b->lines[row].len = col;
    b->lines[row].s[col] = '\0';
    b->modified = 1;
}

void buf_join_next(Buffer *b, int row)
{
    if (row + 1 >= b->nlines)
        return;
    Line *next = &b->lines[row + 1];
    buf_insert(b, row, b->lines[row].len, next->s, next->len);
    free(b->lines[row + 1].s);
    memmove(&b->lines[row + 1], &b->lines[row + 2], sizeof(Line) * (size_t)(b->nlines - row - 2));
    b->nlines--;
    b->modified = 1;
}
