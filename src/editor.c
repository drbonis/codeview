/* editor.c - the editor pane: cursor, scrolling, drawing, editing, find */
#include "editor.h"
#include "ui.h"
#include "util.h"

#include <ctype.h>
#include <errno.h>
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>

int ed_open(Editor *e, const char *path, int line, char *err, size_t errlen)
{
    struct stat st;
    if (stat(path, &st) != 0 && errno == ENOENT) {
        buf_free(&e->buf);
        buf_init_empty(&e->buf, path);
    } else if (buf_load(&e->buf, path, err, errlen) != 0) {
        return -1;
    }
    e->open = 1;
    e->cy = e->cx = e->want_vcol = 0;
    e->rowoff = e->coloff = 0;
    if (line > 0)
        ed_goto(e, line, 0);
    return 0;
}

void ed_goto(Editor *e, int line, int col)
{
    if (!e->open)
        return;
    e->cy = line - 1;
    if (e->cy >= e->buf.nlines)
        e->cy = e->buf.nlines - 1;
    if (e->cy < 0)
        e->cy = 0;
    Line *l = &e->buf.lines[e->cy];
    e->cx = col > l->len ? l->len : col;
    e->want_vcol = byte_to_vcol(l->s, l->len, e->cx);
    e->center = 1;
}

static int digits(int n)
{
    int d = 1;
    while (n >= 10) {
        n /= 10;
        d++;
    }
    return d;
}

static void scroll_to_cursor(Editor *e, int h, int textw)
{
    if (e->center) {
        e->rowoff = e->cy - h / 2;
        e->center = 0;
    }
    if (e->cy < e->rowoff)
        e->rowoff = e->cy;
    if (e->cy >= e->rowoff + h)
        e->rowoff = e->cy - h + 1;
    if (e->rowoff > e->buf.nlines - 1)
        e->rowoff = e->buf.nlines - 1;
    if (e->rowoff < 0)
        e->rowoff = 0;

    Line *l = &e->buf.lines[e->cy];
    int v = byte_to_vcol(l->s, l->len, e->cx);
    if (v < e->coloff)
        e->coloff = v;
    if (v >= e->coloff + textw)
        e->coloff = v - textw + 1;
}

static void draw_welcome(int top, int left, int h, int w)
{
    static const char *lines[] = {
        "codeview - minimal code navigator",
        "",
        "Ctrl+P  find file by name",
        "Ctrl+G  search text in all files",
        "Ctrl+F  find in this file (F3 / Shift+F3 next / previous)",
        "Ctrl+L  go to line",
        "Ctrl+S  save        Ctrl+Q  quit",
        "Ctrl+B  show / hide file tree",
        "Ctrl+T  switch focus file tree / editor",
        "F5      reload file tree",
    };
    int n = (int)(sizeof(lines) / sizeof(lines[0]));
    int y = top + (h - n) / 2;
    for (int i = 0; i < n; i++) {
        int x = left + (w - 58) / 2;
        if (x < left)
            x = left;
        attrset(i == 0 ? A_BOLD : A_NORMAL);
        mvaddnstr(y + i, x, lines[i], w - (x - left));
    }
    attrset(A_NORMAL);
}

void ed_draw(Editor *e, int top, int left, int h, int w)
{
    e->view_h = h;
    if (!e->open) {
        draw_welcome(top, left, h, w);
        return;
    }

    int gw = digits(e->buf.nlines) + 1;
    if (gw < 4)
        gw = 4;
    int textw = w - gw - 1;
    if (textw < 1)
        textw = 1;
    scroll_to_cursor(e, h, textw);

    int icase = !has_upper(e->search);
    for (int r = 0; r < h; r++) {
        int row = e->rowoff + r;
        if (row >= e->buf.nlines) {
            attrset(COLOR_PAIR(CP_DIM));
            mvaddch(top + r, left, '~');
            continue;
        }
        attrset(COLOR_PAIR(CP_GUTTER) | (row == e->cy ? A_BOLD : 0));
        mvprintw(top + r, left, "%*d ", gw - 1, row + 1);
        Line *l = &e->buf.lines[row];
        ui_draw_text(top + r, left + gw, textw, l->s, l->len, e->coloff,
                     e->search, icase, A_NORMAL, COLOR_PAIR(CP_MATCH));
    }
    attrset(A_NORMAL);

    Line *l = &e->buf.lines[e->cy];
    e->scr_y = top + e->cy - e->rowoff;
    e->scr_x = left + gw + byte_to_vcol(l->s, l->len, e->cx) - e->coloff;
}

static int first_nonblank(Line *l)
{
    int i = 0;
    while (i < l->len && (l->s[i] == ' ' || l->s[i] == '\t'))
        i++;
    return i;
}

static void clamp_page(Editor *e, int delta)
{
    e->cy += delta;
    e->rowoff += delta;
    if (e->cy < 0)
        e->cy = 0;
    if (e->cy >= e->buf.nlines)
        e->cy = e->buf.nlines - 1;
}

void ed_key(Editor *e, int k)
{
    if (!e->open)
        return;
    Buffer *b = &e->buf;
    Line *l = &b->lines[e->cy];
    int vertical = 0;

    if (k == FK(KEY_LEFT)) {
        if (e->cx > 0)
            e->cx = utf8_prev(l->s, e->cx);
        else if (e->cy > 0)
            e->cx = b->lines[--e->cy].len;
    } else if (k == FK(KEY_RIGHT)) {
        if (e->cx < l->len)
            e->cx = utf8_next(l->s, l->len, e->cx);
        else if (e->cy < b->nlines - 1) {
            e->cy++;
            e->cx = 0;
        }
    } else if (k == FK(KEY_UP) || k == FK(KEY_DOWN) ||
               k == FK(KEY_PPAGE) || k == FK(KEY_NPAGE)) {
        int page = e->view_h > 1 ? e->view_h - 1 : 1;
        if (k == FK(KEY_UP) && e->cy > 0)
            e->cy--;
        else if (k == FK(KEY_DOWN) && e->cy < b->nlines - 1)
            e->cy++;
        else if (k == FK(KEY_PPAGE))
            clamp_page(e, -page);
        else if (k == FK(KEY_NPAGE))
            clamp_page(e, page);
        l = &b->lines[e->cy];
        e->cx = vcol_to_byte(l->s, l->len, e->want_vcol);
        vertical = 1;
    } else if (k == FK(KEY_HOME)) {
        int fnb = first_nonblank(l);
        e->cx = e->cx == fnb ? 0 : fnb;
    } else if (k == FK(KEY_END)) {
        e->cx = l->len;
    } else if (ui_is_enter(k)) {
        buf_split_line(b, e->cy, e->cx);
        e->cy++;
        e->cx = 0;
    } else if (ui_is_backspace(k)) {
        if (e->cx > 0) {
            int p = utf8_prev(l->s, e->cx);
            buf_delete(b, e->cy, p, e->cx - p);
            e->cx = p;
        } else if (e->cy > 0) {
            e->cx = b->lines[e->cy - 1].len;
            buf_join_next(b, --e->cy);
        }
    } else if (k == FK(KEY_DC)) {
        if (e->cx < l->len)
            buf_delete(b, e->cy, e->cx, utf8_next(l->s, l->len, e->cx) - e->cx);
        else
            buf_join_next(b, e->cy);
    } else if (k == '\t' || (k >= 32 && k != 127 && k < 0x110000)) {
        char enc[4];
        int n = utf8_encode(k, enc);
        buf_insert(b, e->cy, e->cx, enc, n);
        e->cx += n;
    } else {
        return;
    }

    if (!vertical) {
        l = &b->lines[e->cy];
        e->want_vcol = byte_to_vcol(l->s, l->len, e->cx);
    }
}

int ed_find(Editor *e, int dir, int skip_current)
{
    if (!e->open || !e->search[0])
        return 0;
    const char *q = e->search;
    int qlen = (int)strlen(q), icase = !has_upper(q), n = e->buf.nlines;

    for (int k = 0; k <= n; k++) {
        int row = ((e->cy + dir * k) % n + n) % n;
        Line *l = &e->buf.lines[row];
        int p;
        if (dir > 0) {
            int from = k == 0 ? e->cx + (skip_current ? 1 : 0) : 0;
            p = find_str(l->s, l->len, from, q, qlen, icase);
            if (k == n && p >= e->cx + (skip_current ? 1 : 0))
                p = -1; /* already checked in the first pass */
        } else {
            int before = k == 0 ? e->cx + (skip_current ? 0 : 1) : l->len + 1;
            p = rfind_str(l->s, l->len, before, q, qlen, icase);
        }
        if (p >= 0) {
            if ((dir > 0 && (row < e->cy || (row == e->cy && p < e->cx))) ||
                (dir < 0 && (row > e->cy || (row == e->cy && p > e->cx))))
                ui_msg("Search wrapped");
            int old_rowoff = e->rowoff, h = e->view_h;
            e->cy = row;
            e->cx = p;
            e->want_vcol = byte_to_vcol(l->s, l->len, p);
            if (row < old_rowoff || row >= old_rowoff + h)
                e->center = 1;
            return 1;
        }
    }
    return 0;
}

static int is_word(char c)
{
    return isalnum((unsigned char)c) || c == '_' || (unsigned char)c >= 0x80;
}

int ed_word_at_cursor(Editor *e, char *out, size_t size, int *start)
{
    out[0] = '\0';
    if (!e->open)
        return 0;
    Line *l = &e->buf.lines[e->cy];
    int c = e->cx;
    if (c >= l->len || !is_word(l->s[c])) {
        if (c > 0 && c <= l->len && is_word(l->s[c - 1]))
            c--;
        else
            return 0;
    }
    int s = c, t = c;
    while (s > 0 && is_word(l->s[s - 1]))
        s--;
    while (t < l->len && is_word(l->s[t]))
        t++;
    int n = t - s;
    if ((size_t)n >= size)
        n = (int)size - 1;
    memcpy(out, l->s + s, (size_t)n);
    out[n] = '\0';
    if (start)
        *start = s;
    return n;
}
