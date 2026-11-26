/* buffer.h - text of one file, stored as an array of lines */
#ifndef BUFFER_H
#define BUFFER_H

#include <limits.h>
#include <stddef.h>

typedef struct {
    char *s; /* always NUL-terminated, without the line ending */
    int len;
    int cap;
} Line;

typedef struct {
    Line *lines;
    int nlines;
    int cap;
    char path[PATH_MAX];
    int modified;
    int crlf;     /* file uses \r\n line endings */
    int final_nl; /* file ends with a line ending */
} Buffer;

void buf_init_empty(Buffer *b, const char *path);
/* Returns 0 on success; on error fills err and leaves b unchanged. */
int buf_load(Buffer *b, const char *path, char *err, size_t errlen);
int buf_save(Buffer *b, char *err, size_t errlen);
void buf_free(Buffer *b);

void buf_insert(Buffer *b, int row, int col, const char *s, int n);
void buf_delete(Buffer *b, int row, int col, int n);
void buf_split_line(Buffer *b, int row, int col);
void buf_join_next(Buffer *b, int row);

#endif
