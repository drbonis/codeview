/* util.c - memory helpers, UTF-8 helpers and plain string search */
#include "util.h"

#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <wchar.h>

void *xmalloc(size_t n)
{
    void *p = malloc(n ? n : 1);
    if (!p) {
        perror("malloc");
        exit(1);
    }
    return p;
}

void *xrealloc(void *p, size_t n)
{
    p = realloc(p, n ? n : 1);
    if (!p) {
        perror("realloc");
        exit(1);
    }
    return p;
}

char *xstrdup(const char *s)
{
    return xstrndup(s, strlen(s));
}

char *xstrndup(const char *s, size_t n)
{
    char *p = xmalloc(n + 1);
    memcpy(p, s, n);
    p[n] = '\0';
    return p;
}

int utf8_decode(const char *s, int len, int i, int *cp)
{
    unsigned char c = (unsigned char)s[i];
    int n, v;

    if (c < 0x80) {
        *cp = c;
        return 1;
    }
    if ((c & 0xE0) == 0xC0) {
        n = 2;
        v = c & 0x1F;
    } else if ((c & 0xF0) == 0xE0) {
        n = 3;
        v = c & 0x0F;
    } else if ((c & 0xF8) == 0xF0) {
        n = 4;
        v = c & 0x07;
    } else {
        *cp = -1;
        return 1;
    }
    if (i + n > len) {
        *cp = -1;
        return 1;
    }
    for (int k = 1; k < n; k++) {
        unsigned char cc = (unsigned char)s[i + k];
        if ((cc & 0xC0) != 0x80) {
            *cp = -1;
            return 1;
        }
        v = (v << 6) | (cc & 0x3F);
    }
    *cp = v;
    return n;
}

int utf8_encode(int cp, char out[4])
{
    if (cp < 0x80) {
        out[0] = (char)cp;
        return 1;
    }
    if (cp < 0x800) {
        out[0] = (char)(0xC0 | (cp >> 6));
        out[1] = (char)(0x80 | (cp & 0x3F));
        return 2;
    }
    if (cp < 0x10000) {
        out[0] = (char)(0xE0 | (cp >> 12));
        out[1] = (char)(0x80 | ((cp >> 6) & 0x3F));
        out[2] = (char)(0x80 | (cp & 0x3F));
        return 3;
    }
    out[0] = (char)(0xF0 | (cp >> 18));
    out[1] = (char)(0x80 | ((cp >> 12) & 0x3F));
    out[2] = (char)(0x80 | ((cp >> 6) & 0x3F));
    out[3] = (char)(0x80 | (cp & 0x3F));
    return 4;
}

int utf8_next(const char *s, int len, int i)
{
    int cp;
    if (i >= len)
        return len;
    return i + utf8_decode(s, len, i, &cp);
}

int utf8_prev(const char *s, int i)
{
    int j, cp;
    if (i <= 0)
        return 0;
    j = i - 1;
    while (j > 0 && i - j < 4 && ((unsigned char)s[j] & 0xC0) == 0x80)
        j--;
    if (utf8_decode(s, i, j, &cp) == i - j)
        return j;
    return i - 1;
}

int cp_printable(int cp)
{
    if (cp < 0x20 || cp == 0x7F)
        return 0;
    if (cp < 0x80)
        return 1;
    return wcwidth((wchar_t)cp) >= 1;
}

int char_width(const char *s, int len, int i, int vcol, int *nbytes)
{
    int cp;
    *nbytes = utf8_decode(s, len, i, &cp);
    if (cp == '\t')
        return TAB_WIDTH - vcol % TAB_WIDTH;
    if (cp < 0x80 || !cp_printable(cp))
        return 1; /* ASCII, or shown as '?' */
    return wcwidth((wchar_t)cp);
}

int byte_to_vcol(const char *s, int len, int col)
{
    int i = 0, v = 0, nb;
    while (i < col && i < len) {
        v += char_width(s, len, i, v, &nb);
        i += nb;
    }
    return v;
}

int vcol_to_byte(const char *s, int len, int vcol)
{
    int i = 0, v = 0, nb, w;
    while (i < len) {
        w = char_width(s, len, i, v, &nb);
        if (v + w > vcol)
            break;
        v += w;
        i += nb;
    }
    return i;
}

int has_upper(const char *q)
{
    for (; *q; q++)
        if (isupper((unsigned char)*q))
            return 1;
    return 0;
}

static int match_at(const char *hay, int pos, const char *q, int qlen, int icase)
{
    if (!icase)
        return memcmp(hay + pos, q, (size_t)qlen) == 0;
    for (int k = 0; k < qlen; k++)
        if (tolower((unsigned char)hay[pos + k]) != tolower((unsigned char)q[k]))
            return 0;
    return 1;
}

int find_str(const char *hay, int hlen, int from, const char *q, int qlen, int icase)
{
    if (qlen <= 0)
        return -1;
    for (int p = from < 0 ? 0 : from; p + qlen <= hlen; p++)
        if (match_at(hay, p, q, qlen, icase))
            return p;
    return -1;
}

int rfind_str(const char *hay, int hlen, int before, const char *q, int qlen, int icase)
{
    if (qlen <= 0)
        return -1;
    int p = hlen - qlen;
    if (p > before - 1)
        p = before - 1;
    for (; p >= 0; p--)
        if (match_at(hay, p, q, qlen, icase))
            return p;
    return -1;
}
