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
        msg = "F1/^K help  ^P file  ^G grep  ^F find  ^S save  ^W quit";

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
    tree_refresh(&tree);
    focus = FOCUS_EDITOR;
    return 1;
}

/* Show the file selected in the tree without leaving the tree. Skipped
 * when the open file has unsaved changes, so moving never asks to discard. */
static void preview_selected(void)
{
    const char *path = tree_selected_file(&tree);
    char err[PATH_MAX + 128];
    if (!path || (ed.open && !strcmp(path, ed.buf.path)))
        return;
    if (ed.open && ed.buf.modified) {
        ui_msg("Unsaved changes: press Enter to open %s", path);
        return;
    }
    if (ed_open(&ed, path, 0, err, sizeof(err)) != 0)
        ui_msg("%s", err);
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

/* ---------- help screen ---------- */

static const struct {
    const char *key; /* NULL: section title */
    const char *text;
} help[] = {
    {NULL, "Files and search"},
    {"Ctrl+P", "Find file by name"},
    {"Ctrl+G", "Search text in all files (Enter: search, Enter again: open)"},
    {"Ctrl+F", "Find in this file (starts with the word under the cursor)"},
    {"F3 / Ctrl+N", "Next match"},
    {"Shift+F3 / Ctrl+R", "Previous match"},
    {"Esc", "Remove the search highlight"},
    {NULL, "Editor"},
    {"Arrows, Home, End", "Move the cursor (Home: first non-blank, then column 1)"},
    {"PgUp / PgDn", "Move one page"},
    {"Ctrl+L", "Go to line"},
    {"Ctrl+S", "Save"},
    {"Ctrl+E", "Line wrap on / off"},
    {NULL, "Folding (JSON and Python)"},
    {"F6 / Ctrl+O", "Fold / unfold the block at the cursor"},
    {"F7 / Ctrl+Y", "Fold all (JSON: the top-level keys stay visible)"},
    {"F8 / Ctrl+A", "Unfold all"},
    {"Ctrl+W", "Quit (asks if there are unsaved changes)"},
    {NULL, "Panels"},
    {"Ctrl+T", "Switch focus: file list / editor"},
    {"Ctrl+B", "Show / hide the file list"},
    {"F5", "Reload the file list"},
    {NULL, "File list"},
    {"Up / Down, PgUp / PgDn", "Move (the selected file is shown on the right)"},
    {"Enter", "Edit file, or open / close folder"},
    {"Right / Left", "Open folder / close folder or go to parent"},
    {"Tab", "Go to the editor"},
    {NULL, "Popups and prompts"},
    {"Esc / Ctrl+W", "Close"},
    {"Up / Down, PgUp / PgDn", "Move in the result list"},
    {"Ctrl+U", "Clear the text field"},
    {NULL, "Help"},
    {"F1 / Ctrl+K", "Show this help"},
};

static void show_help(void)
{
    int n = (int)(sizeof(help) / sizeof(help[0])), top = 0;
    curs_set(0);
    for (;;) {
        int h = LINES - 1, maxtop = n - h > 0 ? n - h : 0;
        if (top > maxtop)
            top = maxtop;
        if (top < 0)
            top = 0;

        erase();
        attrset(COLOR_PAIR(CP_TITLE) | A_BOLD);
        mvhline(0, 0, ' ', COLS);
        mvaddnstr(0, 1, maxtop > 0 ? "Keys  (Up / Down scroll, any other key closes)"
                                   : "Keys  (press any key to close)", COLS - 2);
        for (int r = 0; r < h && top + r < n; r++) {
            int i = top + r;
            char line[256];
            if (!help[i].key) {
                attrset(COLOR_PAIR(CP_DIR) | A_BOLD);
                snprintf(line, sizeof(line), " %s", help[i].text);
            } else {
                attrset(A_NORMAL);
                snprintf(line, sizeof(line), "   %-24s %s", help[i].key, help[i].text);
            }
            mvaddnstr(1 + r, 0, line, COLS);
        }
        attrset(A_NORMAL);
        refresh();

        int k = ui_getkey();
        if (k == FK(KEY_UP) && top > 0)
            top--;
        else if (k == FK(KEY_DOWN) && top < maxtop)
            top++;
        else if (k == FK(KEY_PPAGE))
            top -= h - 1;
        else if (k == FK(KEY_NPAGE))
            top += h - 1;
        else if (k == FK(KEY_UP) || k == FK(KEY_DOWN) || k == FK(KEY_RESIZE) || k < 0)
            continue;
        else
            break;
    }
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
    tree_refresh(&tree); /* the file may be new */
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

        if (k == CTRL('w')) {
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
        } else if (k == FK(KEY_F(1)) || k == CTRL('k')) {
            show_help();
        } else if (k == CTRL('l')) {
            goto_line();
        } else if (k == CTRL('b')) {
            show_tree = !show_tree;
            focus = show_tree ? focus : FOCUS_EDITOR;
        } else if (k == CTRL('e')) {
            ed_set_wrap(&ed, !ed.wrap);
            ui_msg("Line wrap %s", ed.wrap ? "on" : "off");
        } else if (k == FK(KEY_F(6)) || k == CTRL('o')) {
            if (!ed_fold_toggle(&ed))
                ui_msg("Nothing to fold here");
        } else if (k == FK(KEY_F(7)) || k == CTRL('y')) {
            if (ed.open)
                ui_msg(ed_fold_all(&ed, 1) ? "Folded all" : "Nothing to fold");
        } else if (k == FK(KEY_F(8)) || k == CTRL('a')) {
            if (ed.open)
                ui_msg(ed_fold_all(&ed, 0) ? "Unfolded all" : "Nothing to unfold");
        } else if (k == CTRL('t')) {
            if (focus == FOCUS_EDITOR) {
                show_tree = 1;
                focus = FOCUS_TREE;
            } else {
                focus = FOCUS_EDITOR;
            }
        } else if (k == FK(KEY_F(5))) {
            tree_refresh(&tree);
            ui_msg("File tree reloaded");
        } else if (k == K_ESC) {
            ed.search[0] = '\0';
        } else if (k == FK(KEY_RESIZE)) {
            /* the next draw uses the new size */
        } else if (focus == FOCUS_TREE) {
            if (k == '\t') {
                focus = FOCUS_EDITOR;
            } else {
                int old_sel = tree.sel;
                const char *path = tree_key(&tree, k);
                if (path) {
                    char copy[PATH_MAX];
                    snprintf(copy, sizeof(copy), "%s", path);
                    open_file(copy, 0);
                } else {
                    /* show files added or removed on disk since the last key */
                    tree_refresh(&tree);
                    if (tree.sel != old_sel)
                        preview_selected();
                }
            }
        } else {
            ed_key(&ed, k);
        }
    }

    ui_end();
    return 0;
}
