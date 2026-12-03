/* fold.c - find the regions of a file that can be folded (hidden) */
#include "fold.h"

#include "util.h"

#include <stdlib.h>

/* same values as LANG_* in syntax.h */
#define F_JSON 1
#define F_PYTHON 2

/* JSON: regions are matching { } and [ ] pairs on different lines. */
static void fold_json(const Buffer *b, int *end)
{
    int cap = 64, sp = 0;
    int *stack = xmalloc(cap * sizeof *stack);

    for (int i = 0; i < b->nlines; i++) {
        const char *s = b->lines[i].s;
        int len = b->lines[i].len;
        int in_str = 0;

        for (int j = 0; j < len; j++) {
            char c = s[j];
            if (in_str) {
                if (c == '\\')
                    j++;
                else if (c == '"')
                    in_str = 0;
            } else if (c == '"') {
                in_str = 1;
            } else if (c == '/' && j + 1 < len && s[j + 1] == '/') {
                break;
            } else if (c == '{' || c == '[') {
                if (sp == cap) {
                    cap *= 2;
                    stack = xrealloc(stack, cap * sizeof *stack);
                }
                stack[sp++] = i;
            } else if ((c == '}' || c == ']') && sp > 0) {
                int open = stack[--sp];
                /* keep the outermost region when several start on a line */
                if (i > open && end[open] < i)
                    end[open] = i;
            }
        }
    }
    free(stack);

    /* a region that ends on a line where another starts (e.g. "}, {")
     * stops one line earlier, so that line stays visible */
    for (int i = 0; i < b->nlines; i++) {
        int c = end[i];
        if (c >= 0 && end[c] >= 0) {
            end[i] = c - 1;
            if (end[i] <= i)
                end[i] = -1;
        }
    }
}

/* Python: a region is the block of lines indented deeper than its first line. */
static void fold_python(const Buffer *b, const unsigned char *states, int *end)
{
    int n = b->nlines;
    int *indent = xmalloc(n * sizeof *indent);
    unsigned char *skip = xmalloc(n);
    unsigned char *str = xmalloc(n);

    for (int i = 0; i < n; i++) {
        const char *s = b->lines[i].s;
        int len = b->lines[i].len;
        int col = 0, j = 0;

        for (; j < len && (s[j] == ' ' || s[j] == '\t'); j++)
            col = s[j] == '\t' ? (col / 8 + 1) * 8 : col + 1;
        indent[i] = col;

        str[i] = states && states[i] != 0;
        while (j < len && (s[j] == '\r' || s[j] == '\f' || s[j] == ' ' || s[j] == '\t'))
            j++;
        skip[i] = !str[i] && (j >= len || s[j] == '#');
    }

    for (int i = 0; i < n; i++) {
        int last = -1;
        end[i] = -1;
        if (skip[i] || str[i])
            continue;
        for (int k = i + 1; k < n; k++) {
            if (skip[k])
                continue;
            if (str[k] || indent[k] > indent[i])
                last = k;
            else
                break;
        }
        end[i] = last;
    }
    free(indent);
    free(skip);
    free(str);
}

void fold_compute(int lang, const Buffer *b, const unsigned char *states, int *end)
{
    for (int i = 0; i < b->nlines; i++)
        end[i] = -1;
    if (lang == F_JSON)
        fold_json(b, end);
    else if (lang == F_PYTHON)
        fold_python(b, states, end);
}
