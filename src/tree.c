/* tree.c - the file tree pane on the left */
#include "tree.h"
#include "ui.h"
#include "util.h"

#include <dirent.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>

static int cmp_entry(const void *a, const void *b)
{
    const TreeEntry *x = a, *y = b;
    if (x->is_dir != y->is_dir)
        return y->is_dir - x->is_dir; /* folders first */
    return strcasecmp(x->name, y->name);
}

/* Read the folder 'dir' into a new sorted array. Returns the count. */
static int read_dir(const char *dir, int depth, TreeEntry **out)
{
    DIR *d = opendir(dir);
    int n = 0, cap = 0;
    TreeEntry *list = NULL;
    struct dirent *de;
    struct stat st;
    char path[4096];

    *out = NULL;
    if (!d)
        return 0;
    while ((de = readdir(d))) {
        if (!strcmp(de->d_name, ".") || !strcmp(de->d_name, "..") ||
            !strcmp(de->d_name, ".git"))
            continue;
        if (!strcmp(dir, "."))
            snprintf(path, sizeof(path), "%s", de->d_name);
        else
            snprintf(path, sizeof(path), "%s/%s", dir, de->d_name);
        if (lstat(path, &st) != 0)
            continue;
        if (n == cap) {
            cap = cap ? cap * 2 : 32;
            list = xrealloc(list, sizeof(TreeEntry) * (size_t)cap);
        }
        list[n].path = xstrdup(path);
        list[n].name = xstrdup(de->d_name);
        list[n].depth = depth;
        list[n].is_dir = S_ISDIR(st.st_mode);
        list[n].expanded = 0;
        n++;
    }
    closedir(d);
    qsort(list, (size_t)n, sizeof(TreeEntry), cmp_entry);
    *out = list;
    return n;
}

static void insert_entries(Tree *t, int at, TreeEntry *list, int n)
{
    if (t->n + n > t->cap) {
        while (t->n + n > t->cap)
            t->cap = t->cap ? t->cap * 2 : 64;
        t->e = xrealloc(t->e, sizeof(TreeEntry) * (size_t)t->cap);
    }
    memmove(&t->e[at + n], &t->e[at], sizeof(TreeEntry) * (size_t)(t->n - at));
    memcpy(&t->e[at], list, sizeof(TreeEntry) * (size_t)n);
    t->n += n;
}

void tree_load(Tree *t)
{
    TreeEntry *list;
    int n = read_dir(".", 0, &list);
    tree_free(t);
    insert_entries(t, 0, list, n);
    free(list);
}

void tree_free(Tree *t)
{
    for (int i = 0; i < t->n; i++) {
        free(t->e[i].path);
        free(t->e[i].name);
    }
    free(t->e);
    t->e = NULL;
    t->n = t->cap = t->sel = t->top = 0;
}

static void expand(Tree *t, int i)
{
    TreeEntry *list;
    int n = read_dir(t->e[i].path, t->e[i].depth + 1, &list);
    t->e[i].expanded = 1;
    insert_entries(t, i + 1, list, n);
    free(list);
}

static void collapse(Tree *t, int i)
{
    int j = i + 1;
    while (j < t->n && t->e[j].depth > t->e[i].depth) {
        free(t->e[j].path);
        free(t->e[j].name);
        j++;
    }
    memmove(&t->e[i + 1], &t->e[j], sizeof(TreeEntry) * (size_t)(t->n - j));
    t->n -= j - i - 1;
    t->e[i].expanded = 0;
}

void tree_draw(Tree *t, int top, int left, int h, int w, int focused,
               const char *open_path)
{
    t->view_h = h;
    if (t->sel < t->top)
        t->top = t->sel;
    if (t->sel >= t->top + h)
        t->top = t->sel - h + 1;

    for (int r = 0; r < h && t->top + r < t->n; r++) {
        int i = t->top + r;
        TreeEntry *e = &t->e[i];
        attr_t a = e->is_dir ? (COLOR_PAIR(CP_DIR) | A_BOLD) : A_NORMAL;
        if (open_path && !strcmp(open_path, e->path))
            a |= A_UNDERLINE;
        if (i == t->sel)
            a = focused ? A_REVERSE : (a | A_BOLD | A_REVERSE);

        char label[512];
        snprintf(label, sizeof(label), "%*s%s%s", e->depth * 2, "",
                 e->is_dir ? (e->expanded ? "- " : "+ ") : "  ", e->name);
        attrset(a);
        mvhline(top + r, left, ' ', w);
        ui_draw_text(top + r, left, w, label, (int)strlen(label), 0, NULL, 0, a, a);
    }
    attrset(A_NORMAL);
}

const char *tree_key(Tree *t, int k)
{
    if (t->n == 0)
        return NULL;
    int page = t->view_h > 1 ? t->view_h - 1 : 1;
    TreeEntry *e = &t->e[t->sel];

    if (k == FK(KEY_UP))
        t->sel--;
    else if (k == FK(KEY_DOWN))
        t->sel++;
    else if (k == FK(KEY_PPAGE))
        t->sel -= page;
    else if (k == FK(KEY_NPAGE))
        t->sel += page;
    else if (k == FK(KEY_HOME))
        t->sel = 0;
    else if (k == FK(KEY_END))
        t->sel = t->n - 1;
    else if (k == FK(KEY_RIGHT) || ui_is_enter(k)) {
        if (!e->is_dir)
            return ui_is_enter(k) ? e->path : NULL;
        if (!e->expanded)
            expand(t, t->sel);
        else if (ui_is_enter(k))
            collapse(t, t->sel);
    } else if (k == FK(KEY_LEFT)) {
        if (e->is_dir && e->expanded) {
            collapse(t, t->sel);
        } else {
            /* go to the parent folder */
            int i = t->sel;
            while (i > 0 && t->e[i].depth >= e->depth)
                i--;
            if (t->e[i].depth < e->depth)
                t->sel = i;
        }
    }
    if (t->sel < 0)
        t->sel = 0;
    if (t->sel >= t->n)
        t->sel = t->n - 1;
    return NULL;
}

const char *tree_selected_file(const Tree *t)
{
    if (t->sel < 0 || t->sel >= t->n || t->e[t->sel].is_dir)
        return NULL;
    return t->e[t->sel].path;
}

void tree_refresh(Tree *t)
{
    /* remember the open folders and the selected entry */
    int nopen = 0;
    char **open = xrealloc(NULL, sizeof(char *) * (size_t)(t->n ? t->n : 1));
    for (int i = 0; i < t->n; i++)
        if (t->e[i].expanded)
            open[nopen++] = xstrdup(t->e[i].path);
    char *sel_path = t->n ? xstrdup(t->e[t->sel].path) : NULL;
    int old_sel = t->sel, old_top = t->top;

    tree_load(t);
    /* entries inserted by expand() come right after i, so nested open
     * folders are reached later in the same loop */
    for (int i = 0; i < t->n; i++) {
        if (!t->e[i].is_dir)
            continue;
        for (int j = 0; j < nopen; j++) {
            if (!strcmp(open[j], t->e[i].path)) {
                expand(t, i);
                break;
            }
        }
    }

    t->sel = old_sel < t->n ? old_sel : t->n - 1;
    if (sel_path) {
        for (int i = 0; i < t->n; i++) {
            if (!strcmp(t->e[i].path, sel_path)) {
                t->sel = i;
                break;
            }
        }
    }
    if (t->sel < 0)
        t->sel = 0;
    t->top = old_top < t->n ? old_top : 0;

    for (int j = 0; j < nopen; j++)
        free(open[j]);
    free(open);
    free(sel_path);
}
