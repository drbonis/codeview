/* util.h - memory helpers, UTF-8 helpers and plain string search */
#ifndef UTIL_H
#define UTIL_H

#include <stddef.h>

#define TAB_WIDTH 4

void *xmalloc(size_t n);
void *xrealloc(void *p, size_t n);
char *xstrdup(const char *s);
char *xstrndup(const char *s, size_t n);

/* Decode one UTF-8 character at s[i]. Returns the number of bytes used
 * (always >= 1). *cp is the code point, or -1 for an invalid sequence. */
int utf8_decode(const char *s, int len, int i, int *cp);
int utf8_encode(int cp, char out[4]);
int utf8_next(const char *s, int len, int i);
int utf8_prev(const char *s, int i);

/* 1 if the code point can be printed as-is (not a control char). */
int cp_printable(int cp);
/* Display width of the character at s[i] when it starts at screen column
 * vcol. *nbytes receives its length in bytes. */
int char_width(const char *s, int len, int i, int vcol, int *nbytes);
int byte_to_vcol(const char *s, int len, int col);
int vcol_to_byte(const char *s, int len, int vcol);

/* Smart case: search ignores case when the query has no upper-case letter. */
int has_upper(const char *q);
int find_str(const char *hay, int hlen, int from, const char *q, int qlen, int icase);
/* Last match that starts before position 'before'. */
int rfind_str(const char *hay, int hlen, int before, const char *q, int qlen, int icase);

#endif
