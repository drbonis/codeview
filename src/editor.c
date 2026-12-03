/* editor.c - the editor pane: cursor, scrolling, drawing, editing, find */
#include "editor.h"
#include "fold.h"
#include "syntax.h"
#include "ui.h"
#include "util.h"

#include <ctype.h>
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>

/* ---------- per-line data: syntax states and folds ---------- */

static unsigned char *hlbuf; /* highlight classes of one line */
static attr_t *attrbuf;      /* drawing attributes of one line */
static int hlcap;

static void ensure_meta(Editor *e, int n)
{
    if (n <= e->meta_cap)
        return;
    int cap = e->meta_cap ? e->meta_cap : 256;
    while (cap < n)
        cap *= 2;
    e->synstate = xrealloc(e->synstate, (size_t)cap);
    e->fold_end = xrealloc(e->fold_end, sizeof(int) * (size_t)cap);
    e->folded = xrealloc(e->folded, (size_t)cap);
    e->hidden_by = xrealloc(e->hidden_by, sizeof(int) * (size_t)cap);
    memset(e->folded + e->meta_cap, 0, (size_t)(cap - e->meta_cap));
    e->meta_cap = cap;
}

/* Find which lines are hidden. A nested folded region inside a folded
 * one is hidden by the outer one. */
static void update_hidden(Editor *e)
{
    int cur = -1, until = -1;
    for (int i = 0; i < e->buf.nlines; i++) {
        if (i <= until) {
            e->hidden_by[i] = cur;
        } else {
            e->hidden_by[i] = -1;
            if (e->folded[i] && e->fold_end[i] > i) {
                cur = i;
                until = e->fold_end[i];
            }
        }
    }
}

/* Recompute syntax states and fold regions after the text changed. */
static void refresh_meta(Editor *e)
{
    if (!e->dirty)
        return;
    Buffer *b = &e->buf;
    ensure_meta(e, b->nlines + 1);
    int st = 0;
    for (int i = 0; i < b->nlines; i++) {
        e->synstate[i] = (unsigned char)st;
        if (e->lang == LANG_PYTHON) {
            Line *l = &b->lines[i];
            if (l->len + 1 > hlcap) {
                hlcap = l->len + 1;
                hlbuf = xrealloc(hlbuf, (size_t)hlcap);
                attrbuf = xrealloc(attrbuf, sizeof(attr_t) * (size_t)hlcap);
            }
            st = syn_line(e->lang, st, l->s, l->len, hlbuf);
        }
    }
    fold_compute(e->lang, b, e->synstate, e->fold_end);
    for (int i = 0; i < b->nlines; i++)
        if (e->fold_end[i] < 0)
            e->folded[i] = 0;
    update_hidden(e);
    e->dirty = 0;
}

/* A line was inserted after row (split) or line row + 1 was removed (join):
 * move the folded flags of the lines below. */
static void shift_folded(Editor *e, int row, int inserted)
{
    int n = e->buf.nlines; /* already the new count */
    ensure_meta(e, n + 1);
    if (inserted) {
        memmove(e->folded + row + 2, e->folded + row + 1, (size_t)(n - row - 2));
        e->folded[row + 1] = 0;
    } else {
        memmove(e->folded + row + 1, e->folded + row + 2, (size_t)(n - row - 1));
        e->folded[n] = 0;
    }
    e->dirty = 1;
}

static int is_folded(Editor *e, int row)
{
    return e->folded[row] && e->fold_end[row] > row;
}

/* Next / previous visible line after / before the visible line row, or -1. */
static int next_vis(Editor *e, int row)
{
    int n = is_folded(e, row) ? e->fold_end[row] + 1 : row + 1;
    return n < e->buf.nlines ? n : -1;
}

static int prev_vis(Editor *e, int row)
{
    int p = row - 1;
    if (p < 0)
        return -1;
    return e->hidden_by[p] >= 0 ? e->hidden_by[p] : p;
}

/* Unfold the regions that hide row. Returns 1 if something changed. */
static int reveal(Editor *e, int row)
{
    int changed = 0;
    while (e->hidden_by[row] >= 0) {
        e->folded[e->hidden_by[row]] = 0;
        update_hidden(e);
        changed = 1;
    }
    return changed;
}

/* Number of visible lines from a to b (a visible, a <= b), at most cap. */
static int vis_between(Editor *e, int a, int b, int cap)
{
    int n = 0;
    while (a >= 0 && a < b && n < cap) {
        a = next_vis(e, a);
        n++;
    }
    return n;
}

/* ---------- line wrapping ---------- */

static int *segs; /* start offsets of the screen rows of one line */
static int segcap;

static int text_width(Editor *e)
{
    return e->textw > 0 ? e->textw : 80;
}

/* Split line l into screen rows of width textw, breaking after a space or
 * tab when possible. Returns the number of rows; segs[k] is the byte offset
 * where row k starts. segs stays valid until the next call. */
static int wrap_line(const Line *l, int textw)
{
    int n = 0, s = 0;
    for (;;) {
        if (n == segcap) {
            segcap = segcap ? segcap * 2 : 64;
            segs = xrealloc(segs, sizeof(int) * (size_t)segcap);
        }
        segs[n++] = s;
        int i = s, v = 0, brk = -1, nb;
        while (i < l->len) {
            int w = char_width(l->s, l->len, i, v, &nb);
            if (v + w > textw)
                break;
            if (l->s[i] == ' ' || l->s[i] == '\t')
                brk = i + nb;
            v += w;
            i += nb;
        }
        if (i >= l->len)
            return n;
        int end = brk > s ? brk : i;
        if (end == s) /* one character wider than the row */
            end = utf8_next(l->s, l->len, s);
        s = end;
    }
}

static int seg_of(int n, int cx)
{
    int k = n - 1;
    while (k > 0 && segs[k] > cx)
        k--;
    return k;
}

static int seg_end(int n, int k, const Line *l)
{
    return k + 1 < n ? segs[k + 1] : l->len;
}

static int nrows(Editor *e, int row)
{
    return wrap_line(&e->buf.lines[row], text_width(e));
}

/* Display column of the cursor; with wrap, inside its screen row. */
static int cursor_vcol(Editor *e)
{
    Line *l = &e->buf.lines[e->cy];
    if (!e->wrap)
        return byte_to_vcol(l->s, l->len, e->cx);
    /* separate statement: wrap_line() may allocate or move segs */
    int n = wrap_line(l, text_width(e));
    int st = segs[seg_of(n, e->cx)];
    return byte_to_vcol(l->s + st, l->len - st, e->cx - st);
}

static void update_want(Editor *e)
{
    e->want_vcol = cursor_vcol(e);
}

/* Move the top of the view one screen row up (dir -1) or down (dir 1). */
static int step_top(Editor *e, int dir)
{
    if (dir < 0) {
        int p;
        if (e->segoff > 0)
            e->segoff--;
        else if ((p = prev_vis(e, e->rowoff)) >= 0) {
            e->rowoff = p;
            e->segoff = nrows(e, p) - 1;
        } else
            return 0;
    } else {
        int n;
        if (e->segoff + 1 < nrows(e, e->rowoff))
            e->segoff++;
        else if ((n = next_vis(e, e->rowoff)) >= 0) {
            e->rowoff = n;
            e->segoff = 0;
        } else
            return 0;
    }
    return 1;
}

/* Number of screen rows from the top of the view to the cursor row. */
static int rows_to_cursor(Editor *e, int cseg)
{
    if (e->rowoff == e->cy)
        return cseg - e->segoff;
    int rows = nrows(e, e->rowoff) - e->segoff;
    for (int r = next_vis(e, e->rowoff); r >= 0 && r < e->cy; r = next_vis(e, r))
        rows += nrows(e, r);
    return rows + cseg;
}

static void scroll_wrapped(Editor *e, int h)
{
    if (e->rowoff > e->buf.nlines - 1)
        e->rowoff = e->buf.nlines - 1;
    if (e->rowoff < 0)
        e->rowoff = 0;
    if (e->hidden_by[e->rowoff] >= 0) {
        e->rowoff = e->hidden_by[e->rowoff];
        e->segoff = 0;
    }
    int top_rows = nrows(e, e->rowoff);
    if (e->segoff >= top_rows)
        e->segoff = top_rows - 1;
    if (e->segoff < 0)
        e->segoff = 0;

    int cseg = seg_of(nrows(e, e->cy), e->cx);
    int back = -1;
    if (e->center) {
        back = h / 2;
        e->center = 0;
    } else if (e->cy < e->rowoff || (e->cy == e->rowoff && cseg < e->segoff)) {
        back = 0;
    } else if (vis_between(e, e->rowoff, e->cy, h) >= h) {
        back = h - 1; /* far below: do not count every line in between */
    }
    if (back >= 0) {
        e->rowoff = e->cy;
        e->segoff = cseg;
        for (int i = 0; i < back && step_top(e, -1); i++)
            ;
        return;
    }
    while (rows_to_cursor(e, cseg) >= h && step_top(e, 1))
        ;
}

/* Move the cursor one screen row up or down. Returns 0 at the file edge. */
static int move_row(Editor *e, int dir)
{
    int tw = text_width(e);
    int n = wrap_line(&e->buf.lines[e->cy], tw);
    int k = seg_of(n, e->cx), row = e->cy, seg;
    /* row stays e->cy when moving inside the line */

    if (dir < 0) {
        if (k > 0)
            seg = k - 1;
        else if ((row = prev_vis(e, e->cy)) >= 0) {
            seg = -1; /* last row of that line */
        } else
            return 0;
    } else {
        if (k < n - 1)
            seg = k + 1;
        else if ((row = next_vis(e, e->cy)) >= 0) {
            seg = 0;
        } else
            return 0;
    }

    Line *l = &e->buf.lines[row];
    n = wrap_line(l, tw);
    if (seg < 0)
        seg = n - 1;
    int st = segs[seg], en = seg_end(n, seg, l);
    int x = st + vcol_to_byte(l->s + st, en - st, e->want_vcol);
    if (seg + 1 < n && x >= en) /* stay on this row, not the next one */
        x = utf8_prev(l->s, en);
    e->cy = row;
    e->cx = x;
    return 1;
}

void ed_set_wrap(Editor *e, int on)
{
    e->wrap = on;
    e->segoff = 0;
    e->coloff = 0;
    if (e->open) {
        update_want(e);
        e->center = 1;
    }
}

/* ---------- open, draw, keys ---------- */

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
    e->rowoff = e->coloff = e->segoff = 0;
    Line *first = &e->buf.lines[0];
    e->lang = syn_detect(path, first->s, first->len);
    ensure_meta(e, e->buf.nlines + 1);
    memset(e->folded, 0, (size_t)e->meta_cap);
    e->dirty = 1;
    refresh_meta(e);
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
    update_want(e);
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
    if (e->rowoff > e->buf.nlines - 1)
        e->rowoff = e->buf.nlines - 1;
    if (e->rowoff < 0)
        e->rowoff = 0;
    if (e->hidden_by[e->rowoff] >= 0)
        e->rowoff = e->hidden_by[e->rowoff];
    int back = -1;
    if (e->center) {
        back = h / 2;
        e->center = 0;
    } else if (e->cy < e->rowoff) {
        back = 0;
    } else if (vis_between(e, e->rowoff, e->cy, h) >= h) {
        back = h - 1;
    }
    if (back >= 0) {
        e->rowoff = e->cy;
        for (int i = 0, p; i < back && (p = prev_vis(e, e->rowoff)) >= 0; i++)
            e->rowoff = p;
    }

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
        "F1      help: list of all keys (also Ctrl+K)",
        "Ctrl+P  find file by name",
        "Ctrl+G  search text in all files",
        "Ctrl+F  find in this file (F3 / Shift+F3 next / previous)",
        "Ctrl+L  go to line",
        "Ctrl+S  save        Ctrl+W  quit",
        "Ctrl+E  line wrap on / off",
        "F6 / F7 / F8  fold here / fold all / unfold all",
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

/* Drawing attributes of each byte of line row, or NULL for plain text. */
static const attr_t *line_attrs(Editor *e, int row)
{
    static const attr_t map[HL_COUNT] = {
        [HL_NORMAL] = A_NORMAL,
        [HL_KEYWORD] = COLOR_PAIR(CP_KEYWORD) | A_BOLD,
        [HL_STRING] = COLOR_PAIR(CP_STRING),
        [HL_NUMBER] = COLOR_PAIR(CP_NUMBER),
        [HL_COMMENT] = COLOR_PAIR(CP_COMMENT),
        [HL_KEY] = COLOR_PAIR(CP_KEY),
        [HL_CONST] = COLOR_PAIR(CP_CONST),
        [HL_DECORATOR] = COLOR_PAIR(CP_DECORATOR),
        [HL_FUNC] = COLOR_PAIR(CP_FUNC) | A_BOLD,
    };
    if (e->lang == LANG_NONE)
        return NULL;
    Line *l = &e->buf.lines[row];
    if (l->len + 1 > hlcap) {
        hlcap = l->len + 1;
        hlbuf = xrealloc(hlbuf, (size_t)hlcap);
        attrbuf = xrealloc(attrbuf, sizeof(attr_t) * (size_t)hlcap);
    }
    syn_line(e->lang, e->synstate[row], l->s, l->len, hlbuf);
    for (int i = 0; i < l->len; i++)
        attrbuf[i] = map[hlbuf[i] < HL_COUNT ? hlbuf[i] : HL_NORMAL];
    return attrbuf;
}

/* Line number, and a fold marker in the last gutter column. */
static void draw_gutter(Editor *e, int y, int left, int gw, int row)
{
    attrset(COLOR_PAIR(CP_GUTTER) | (row == e->cy ? A_BOLD : 0));
    mvprintw(y, left, "%*d ", gw - 1, row + 1);
    if (e->fold_end[row] > row) {
        attrset(COLOR_PAIR(CP_DIM));
        mvaddstr(y, left + gw - 1, is_folded(e, row) ? "\u25b8" : "\u25be");
    }
}

/* After the text of a folded line: " ... ]," and the number of hidden lines.
 * x is where the text ended, room the free columns after it. */
static void draw_fold_tail(Editor *e, int y, int x, int room, int row)
{
    char tail[128];
    const char *close = "";
    int clen = 0, end = e->fold_end[row];
    if (e->lang == LANG_JSON) {
        Line *c = &e->buf.lines[end];
        int i = 0;
        while (i < c->len && (c->s[i] == ' ' || c->s[i] == '\t'))
            i++;
        if (i < c->len && (c->s[i] == '}' || c->s[i] == ']')) {
            close = c->s + i;
            clen = c->len - i;
            while (clen > 0 && (close[clen - 1] == ' ' || close[clen - 1] == '\t'))
                clen--;
            if (clen > 40)
                clen = 40;
        }
    }
    snprintf(tail, sizeof(tail), " \u2026 %.*s%s(%d line%s)", clen, close, clen ? "  " : "",
             end - row, end - row == 1 ? "" : "s");
    if (room <= 0)
        return;
    ui_draw_text(y, x, room, tail, (int)strlen(tail), 0, NULL, 0,
                 COLOR_PAIR(CP_DIM) | A_BOLD, 0);
}

static void draw_wrapped(Editor *e, int top, int left, int h, int gw, int icase)
{
    int textw = e->textw, r = 0, row, seg;
    scroll_wrapped(e, h);
    e->scr_y = top;
    e->scr_x = left + gw;

    for (row = e->rowoff, seg = e->segoff; r < h && row >= 0; row = next_vis(e, row), seg = 0) {
        Line *l = &e->buf.lines[row];
        const attr_t *attrs = line_attrs(e, row);
        int n = wrap_line(l, textw);
        int cseg = row == e->cy ? seg_of(n, e->cx) : -1;
        for (int k = seg; k < n && r < h; k++, r++) {
            if (k == 0)
                draw_gutter(e, top + r, left, gw, row);
            ui_draw_text_range(top + r, left + gw, textw, l->s, l->len, segs[k],
                               seg_end(n, k, l), 0, e->search, icase, A_NORMAL, attrs,
                               COLOR_PAIR(CP_MATCH));
            if (k == n - 1 && is_folded(e, row)) {
                int v = byte_to_vcol(l->s + segs[k], l->len - segs[k], l->len - segs[k]);
                draw_fold_tail(e, top + r, left + gw + v, textw - v, row);
            }
            if (k == cseg) {
                e->scr_y = top + r;
                e->scr_x = left + gw + byte_to_vcol(l->s + segs[k], l->len - segs[k],
                                                    e->cx - segs[k]);
            }
        }
    }
    attrset(COLOR_PAIR(CP_DIM));
    for (; r < h; r++)
        mvaddch(top + r, left, '~');
    attrset(A_NORMAL);
}

void ed_draw(Editor *e, int top, int left, int h, int w)
{
    e->view_h = h;
    if (!e->open) {
        draw_welcome(top, left, h, w);
        return;
    }

    refresh_meta(e);
    reveal(e, e->cy); /* the cursor may have moved into a folded region */

    int gw = digits(e->buf.nlines) + 1;
    if (gw < 4)
        gw = 4;
    int textw = w - gw - 1; /* one free column for the cursor at line end */
    if (textw < 1)
        textw = 1;
    e->textw = textw;
    int icase = !has_upper(e->search);

    if (e->wrap) {
        draw_wrapped(e, top, left, h, gw, icase);
        return;
    }
    scroll_to_cursor(e, h, textw);

    int cur_r = 0;
    for (int r = 0, row = e->rowoff; r < h; r++) {
        if (row < 0) {
            attrset(COLOR_PAIR(CP_DIM));
            mvaddch(top + r, left, '~');
            continue;
        }
        if (row == e->cy)
            cur_r = r;
        draw_gutter(e, top + r, left, gw, row);
        Line *l = &e->buf.lines[row];
        ui_draw_text_range(top + r, left + gw, textw, l->s, l->len, 0, l->len, e->coloff,
                           e->search, icase, A_NORMAL, line_attrs(e, row),
                           COLOR_PAIR(CP_MATCH));
        if (is_folded(e, row)) {
            int v = byte_to_vcol(l->s, l->len, l->len) - e->coloff;
            if (v < 0)
                v = 0;
            draw_fold_tail(e, top + r, left + gw + v, textw - v, row);
        }
        row = next_vis(e, row);
    }
    attrset(A_NORMAL);

    Line *l = &e->buf.lines[e->cy];
    e->scr_y = top + cur_r;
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
    for (int i = 0; i < abs(delta); i++) {
        int c = delta < 0 ? prev_vis(e, e->cy) : next_vis(e, e->cy);
        if (c < 0)
            break;
        e->cy = c;
        int t = delta < 0 ? prev_vis(e, e->rowoff) : next_vis(e, e->rowoff);
        if (t >= 0)
            e->rowoff = t;
    }
}

void ed_key(Editor *e, int k)
{
    if (!e->open)
        return;
    Buffer *b = &e->buf;
    refresh_meta(e);
    reveal(e, e->cy);
    Line *l = &b->lines[e->cy];
    int vertical = 0, old_n = b->nlines, edit_row = e->cy, p;

    int is_edit = ui_is_enter(k) || ui_is_backspace(k) || k == FK(KEY_DC) ||
                  k == '\t' || (k >= 32 && k != 127 && k < 0x110000);
    if (is_edit) {
        /* never change hidden text: open the folds the edit touches */
        e->folded[e->cy] = 0;
        if (e->cy > 0 && e->cx == 0 && ui_is_backspace(k))
            reveal(e, e->cy - 1);
        update_hidden(e);
    }

    if (k == FK(KEY_LEFT)) {
        if (e->cx > 0)
            e->cx = utf8_prev(l->s, e->cx);
        else if ((p = prev_vis(e, e->cy)) >= 0) {
            e->cy = p;
            e->cx = b->lines[p].len;
        }
    } else if (k == FK(KEY_RIGHT)) {
        if (e->cx < l->len)
            e->cx = utf8_next(l->s, l->len, e->cx);
        else if ((p = next_vis(e, e->cy)) >= 0) {
            e->cy = p;
            e->cx = 0;
        }
    } else if (k == FK(KEY_UP) || k == FK(KEY_DOWN) ||
               k == FK(KEY_PPAGE) || k == FK(KEY_NPAGE)) {
        int page = e->view_h > 1 ? e->view_h - 1 : 1;
        if (e->wrap) {
            int up = k == FK(KEY_UP) || k == FK(KEY_PPAGE);
            int steps = k == FK(KEY_UP) || k == FK(KEY_DOWN) ? 1 : page;
            for (int i = 0; i < steps && move_row(e, up ? -1 : 1); i++)
                ;
        } else {
            if (k == FK(KEY_UP) && (p = prev_vis(e, e->cy)) >= 0)
                e->cy = p;
            else if (k == FK(KEY_DOWN) && (p = next_vis(e, e->cy)) >= 0)
                e->cy = p;
            else if (k == FK(KEY_PPAGE))
                clamp_page(e, -page);
            else if (k == FK(KEY_NPAGE))
                clamp_page(e, page);
            l = &b->lines[e->cy];
            e->cx = vcol_to_byte(l->s, l->len, e->want_vcol);
        }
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
            edit_row = --e->cy;
            buf_join_next(b, e->cy);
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

    if (is_edit) {
        if (b->nlines != old_n)
            shift_folded(e, edit_row, b->nlines > old_n);
        e->dirty = 1;
    }
    if (!vertical)
        update_want(e);
}

/* ---------- folding ---------- */

int ed_fold_toggle(Editor *e)
{
    if (!e->open)
        return 0;
    refresh_meta(e);
    int row = e->cy;
    if (e->fold_end[row] <= row) {
        /* the smallest region that contains the cursor line */
        row = -1;
        for (int i = e->cy - 1; i >= 0; i--) {
            if (e->fold_end[i] >= e->cy) {
                row = i;
                break;
            }
        }
        if (row < 0)
            return 0;
    }
    e->folded[row] = !e->folded[row];
    update_hidden(e);
    if (row != e->cy) {
        e->cy = row;
        e->cx = 0;
        update_want(e);
    }
    return 1;
}

int ed_fold_all(Editor *e, int fold)
{
    if (!e->open)
        return 0;
    refresh_meta(e);
    int n = 0, top_until = -1;
    for (int i = 0; i < e->buf.nlines; i++) {
        if (e->fold_end[i] <= i)
            continue;
        int want = fold;
        if (i > top_until) {
            /* an outer region: in JSON keep it open */
            top_until = e->fold_end[i];
            if (e->lang == LANG_JSON)
                want = 0;
        }
        if (e->folded[i] != want) {
            e->folded[i] = (unsigned char)want;
            n++;
        }
    }
    update_hidden(e);
    if (e->hidden_by[e->cy] >= 0) {
        e->cy = e->hidden_by[e->cy];
        e->cx = 0;
        update_want(e);
    }
    return n;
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
            update_want(e);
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
