/* main.c - codeview: a minimal terminal code navigator and editor
 *
 * Usage: codeview [folder | file]
 */
#include "editor.h"
#include "search.h"
#include "tree.h"
#include "ui.h"
#include "util.h"

#include <errno.h>
#include <limits.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

enum { FOCUS_TREE, FOCUS_EDITOR };

static Editor ed;
static Tree tree;
static int show_tree = 1;
static int focus = FOCUS_TREE;

static void draw_status(void)
{
    int y = LINES - 1;
    char left[PATH_MAX + 16], right[64];
    const char *msg = ui_get_msg();

    if (ed.open) {
        snprintf(left, sizeof(left), " %s%s", ed.buf.path, ed.buf.modified ? " [+]" : "");
        Line *l = &ed.buf.lines[ed.cy];
        snprintf(right, sizeof(right), "Ln %d/%d, Col %d ", ed.cy + 1, ed.buf.nlines,
                 byte_to_vcol(l->s, l->len, ed.cx) + 1);
    } else {
        snprintf(left, sizeof(left), " codeview");
        right[0] = '\0';
    }
    if (!msg[0])
        msg = "^P file  ^G grep  ^F find  ^S save  ^Q quit";

    attrset(COLOR_PAIR(CP_STATUS));
    mvhline(y, 0, ' ', COLS);
    attrset(COLOR_PAIR(CP_STATUS) | A_BOLD);
    mvaddnstr(y, 0, left, COLS);
    attrset(COLOR_PAIR(CP_STATUS));
    int rl = (int)strlen(right);
    int mx = (int)strlen(left) + 3;
    int room = COLS - mx - rl - 2;
    if (room > 0)
        mvaddnstr(y, mx, msg, room);
    if (rl < COLS)
        mvaddstr(y, COLS - rl, right);
    attrset(A_NORMAL);
}

static void draw_all(void)
{
    int h = LINES - 1, ex = 0;
    erase();
    if (show_tree) {
        int tw = COLS / 4;
        if (tw > 35)
            tw = 35;
        if (tw < 12)
            tw = 12;
        tree_draw(&tree, 0, 0, h, tw, focus == FOCUS_TREE, ed.open ? ed.buf.path : NULL);
        attrset(COLOR_PAIR(CP_DIM));
        mvvline(0, tw, ACS_VLINE, h);
        attrset(A_NORMAL);
        ex = tw + 1;
    }
    ed_draw(&ed, 0, ex, h, COLS - ex);
    draw_status();
    if (focus == FOCUS_EDITOR && ed.open) {
        move(ed.scr_y, ed.scr_x);
        curs_set(1);
    } else {
        curs_set(0);
    }
}

static void redraw(void)
{
    draw_all();
}

/* Ask before losing unsaved changes. Returns 1 if it is OK to continue. */
static int confirm_discard(void)
{
    if (!ed.open || !ed.buf.modified)
        return 1;
    char q[PATH_MAX + 64];
    snprintf(q, sizeof(q), "%s has unsaved changes. Discard them? (y/n)", ed.buf.path);
    return ui_yesno(q);
}

static int open_file(const char *path, int line)
{
    char err[PATH_MAX + 128];
    if (ed.open && !strcmp(path, ed.buf.path)) {
        if (line > 0)
            ed_goto(&ed, line, 0);
        focus = FOCUS_EDITOR;
        return 1;
    }
    if (!confirm_discard())
        return 0;
    if (ed_open(&ed, path, line, err, sizeof(err)) != 0) {
        ui_msg("%s", err);
        return 0;
    }
    focus = FOCUS_EDITOR;
    return 1;
}

/* ---------- find in the open file ---------- */

typedef struct {
    int cy, cx;
} FindCtx;

static void find_changed(const char *text, void *ctx)
{
    FindCtx *fc = ctx;
    snprintf(ed.search, sizeof(ed.search), "%s", text);
    ed.cy = fc->cy;
    ed.cx = fc->cx;
    if (text[0] && !ed_find(&ed, 1, 0))
        ui_msg("Not found: %s", text);
    else
        ui_clear_msg();
}

static void find_in_file(void)
{
    if (!ed.open) {
        ui_msg("No file open");
        return;
    }
    char text[256], word[256], old_search[256];
    FindCtx fc = {ed.cy, ed.cx};
    snprintf(old_search, sizeof(old_search), "%s", ed.search);
    int wstart;
    if (ed_word_at_cursor(&ed, word, sizeof(word), &wstart) > 0) {
        snprintf(text, sizeof(text), "%s", word);
        fc.cx = wstart; /* the first match is the word itself */
    }
    else
        snprintf(text, sizeof(text), "%s", ed.search);

    focus = FOCUS_EDITOR;
    find_changed(text, &fc);
    if (!ui_prompt("Find: ", text, sizeof(text), text[0] != '\0', find_changed, &fc)) {
        snprintf(ed.search, sizeof(ed.search), "%s", old_search);
        ed.cy = fc.cy;
        ed.cx = fc.cx;
        ed.center = 1;
        ui_clear_msg();
    } else if (text[0]) {
        ui_msg("F3 / Ctrl+N next, Shift+F3 / Ctrl+R previous, Esc clear");
    }
}

static void find_next(int dir)
{
    if (!ed.search[0]) {
        ui_msg("Nothing to find. Use Ctrl+F first");
        return;
    }
    if (!ed_find(&ed, dir, 1))
        ui_msg("Not found: %s", ed.search);
    focus = FOCUS_EDITOR;
}

static void goto_line(void)
{
    if (!ed.open)
        return;
    char text[32] = "";
    if (ui_prompt("Go to line: ", text, sizeof(text), 0, NULL, NULL)) {
        int n = atoi(text);
        if (n > 0)
            ed_goto(&ed, n, 0);
    }
}

static void search_all(void)
{
    char word[256] = "", path[PATH_MAX], query[256];
    int line;
    if (focus == FOCUS_EDITOR)
        ed_word_at_cursor(&ed, word, sizeof(word), NULL);
    if (!popup_grep(word, path, sizeof(path), &line, query, sizeof(query)))
        return;
    if (!open_file(path, line))
        return;
    snprintf(ed.search, sizeof(ed.search), "%s", query);
    Line *l = &ed.buf.lines[ed.cy];
    int p = find_str(l->s, l->len, 0, query, (int)strlen(query), !has_upper(query));
    ed_goto(&ed, ed.cy + 1, p > 0 ? p : 0);
}

static void save_file(void)
{
    char err[PATH_MAX + 128];
    if (!ed.open)
        return;
    if (buf_save(&ed.buf, err, sizeof(err)) != 0)
        ui_msg("%s", err);
    else
        ui_msg("Saved %s (%d lines)", ed.buf.path, ed.buf.nlines);
}

static int setup_root(int argc, char **argv, char *file, size_t fsize)
{
    struct stat st;
    file[0] = '\0';
    if (argc < 2)
        return 0;
    if (stat(argv[1], &st) == 0 && S_ISDIR(st.st_mode)) {
        if (chdir(argv[1]) != 0) {
            fprintf(stderr, "codeview: cannot enter %s: %s\n", argv[1], strerror(errno));
            return -1;
        }
        return 0;
    }
    snprintf(file, fsize, "%s", argv[1]);
    return 0;
}

int main(int argc, char **argv)
{
    char file[PATH_MAX];

    if (argc > 2 || (argc == 2 && (!strcmp(argv[1], "-h") || !strcmp(argv[1], "--help")))) {
        printf("Usage: codeview [folder | file]\n");
        return argc > 2;
    }
    if (setup_root(argc, argv, file, sizeof(file)) != 0)
        return 1;

    ui_init();
    ui_redraw = redraw;
    ed_set_wrap(&ed, 1);
    tree_load(&tree);
    if (file[0])
        open_file(file, 0);

    for (;;) {
        draw_all();
        refresh();
        int k = ui_getkey();
        if (k < 0)
            continue;
        ui_clear_msg();

        if (k == CTRL('q')) {
            if (confirm_discard())
                break;
        } else if (k == CTRL('s')) {
            save_file();
        } else if (k == CTRL('p')) {
            char path[PATH_MAX];
            if (popup_find_file(path, sizeof(path)))
                open_file(path, 0);
        } else if (k == CTRL('g')) {
            search_all();
        } else if (k == CTRL('f')) {
            find_in_file();
        } else if (k == FK(KEY_F(3)) || k == CTRL('n')) {
            find_next(1);
        } else if (k == FK(KEY_F(15)) || k == CTRL('r')) {
            find_next(-1);
        } else if (k == CTRL('l')) {
            goto_line();
        } else if (k == CTRL('b')) {
            show_tree = !show_tree;
            focus = show_tree ? focus : FOCUS_EDITOR;
        } else if (k == CTRL('w')) {
            ed_set_wrap(&ed, !ed.wrap);
            ui_msg("Line wrap %s", ed.wrap ? "on" : "off");
        } else if (k == CTRL('t')) {
            if (focus == FOCUS_EDITOR) {
                show_tree = 1;
                focus = FOCUS_TREE;
            } else {
                focus = FOCUS_EDITOR;
            }
        } else if (k == FK(KEY_F(5))) {
            tree_load(&tree);
            ui_msg("File tree reloaded");
        } else if (k == K_ESC) {
            ed.search[0] = '\0';
        } else if (k == FK(KEY_RESIZE)) {
            /* the next draw uses the new size */
        } else if (focus == FOCUS_TREE) {
            if (k == '\t') {
                focus = FOCUS_EDITOR;
            } else {
                const char *path = tree_key(&tree, k);
                if (path) {
                    char copy[PATH_MAX];
                    snprintf(copy, sizeof(copy), "%s", path);
                    open_file(copy, 0);
                }
            }
        } else {
            ed_key(&ed, k);
        }
    }

    ui_end();
    return 0;
}
