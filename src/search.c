/* search.c - "find file by name" and "search in all files" popups
 *
 * Both searches use ripgrep (rg) when it is installed: it is fast and skips
 * files listed in .gitignore. Without rg, a simple built-in folder walk and
 * text search is used instead.
 */
#include "search.h"
#include "ui.h"
#include "util.h"

#include <dirent.h>
#include <fcntl.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <unistd.h>

#define MAX_HITS 10000
#define MAX_OUTPUT (64 * 1024 * 1024)
#define MAX_TEXT 300

typedef struct {
    char **v;
    int n, cap;
} StrList;

typedef struct {
    char *path;
    int line;
    char *text;
} Hit;

static void list_add(StrList *l, char *s)
{
    if (l->n == l->cap) {
        l->cap = l->cap ? l->cap * 2 : 1024;
        l->v = xrealloc(l->v, sizeof(char *) * (size_t)l->cap);
    }
    l->v[l->n++] = s;
}

static void list_free(StrList *l)
{
    for (int i = 0; i < l->n; i++)
        free(l->v[i]);
    free(l->v);
    l->v = NULL;
    l->n = l->cap = 0;
}

static int have_rg(void)
{
    static int cached = -1;
    if (cached >= 0)
        return cached;
    cached = 0;
    const char *env = getenv("PATH");
    if (!env)
        return 0;
    char *paths = xstrdup(env), *save = NULL;
    char full[4096];
    for (char *dir = strtok_r(paths, ":", &save); dir; dir = strtok_r(NULL, ":", &save)) {
        snprintf(full, sizeof(full), "%s/rg", dir);
        if (access(full, X_OK) == 0) {
            cached = 1;
            break;
        }
    }
    free(paths);
    return cached;
}

/* Run a program and read its standard output (at most MAX_OUTPUT bytes).
 * Returns the output (NUL-terminated) and its length, or NULL. */
static char *run_capture(char *const argv[], size_t *out_len)
{
    int fd[2];
    if (pipe(fd) != 0)
        return NULL;
    pid_t pid = fork();
    if (pid < 0) {
        close(fd[0]);
        close(fd[1]);
        return NULL;
    }
    if (pid == 0) {
        int devnull = open("/dev/null", O_RDWR);
        dup2(devnull, 0);
        dup2(fd[1], 1);
        dup2(devnull, 2);
        close(fd[0]);
        close(fd[1]);
        execvp(argv[0], argv);
        _exit(127);
    }
    close(fd[1]);

    size_t len = 0, cap = 65536;
    char *buf = xmalloc(cap + 1);
    ssize_t n;
    while ((n = read(fd[0], buf + len, cap - len)) > 0) {
        len += (size_t)n;
        if (len == cap) {
            if (cap >= MAX_OUTPUT) {
                kill(pid, SIGTERM);
                break;
            }
            cap *= 2;
            buf = xrealloc(buf, cap + 1);
        }
    }
    close(fd[0]);
    waitpid(pid, NULL, 0);
    buf[len] = '\0';
    *out_len = len;
    return buf;
}

static void walk(const char *dir, StrList *out)
{
    DIR *d = opendir(dir);
    struct dirent *de;
    struct stat st;
    char path[4096];

    if (!d)
        return;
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
        if (S_ISDIR(st.st_mode))
            walk(path, out);
        else if (S_ISREG(st.st_mode))
            list_add(out, xstrdup(path));
    }
    closedir(d);
}

static int cmp_str(const void *a, const void *b)
{
    return strcmp(*(char *const *)a, *(char *const *)b);
}

static const char *strip_dot(const char *p)
{
    return strncmp(p, "./", 2) == 0 ? p + 2 : p;
}

static void collect_files(StrList *out)
{
    if (have_rg()) {
        char *argv[] = {"rg", "--files", "--hidden", "--glob", "!.git", ".", NULL};
        size_t len;
        char *data = run_capture(argv, &len);
        if (data) {
            char *save = NULL;
            for (char *s = strtok_r(data, "\n", &save); s; s = strtok_r(NULL, "\n", &save))
                list_add(out, xstrdup(strip_dot(s)));
            free(data);
        }
    } else {
        walk(".", out);
    }
    qsort(out->v, (size_t)out->n, sizeof(char *), cmp_str);
}

/* ---------- shared popup drawing ---------- */

static void draw_header(const char *title, const char *label, const char *query,
                        int replace, const char *info)
{
    erase();
    attrset(COLOR_PAIR(CP_TITLE) | A_BOLD);
    mvhline(0, 0, ' ', COLS);
    mvaddnstr(0, 1, title, COLS - 2);
    if (info[0] && (int)strlen(info) + 2 < COLS)
        mvaddstr(0, COLS - (int)strlen(info) - 1, info);
    attrset(A_BOLD);
    mvaddstr(1, 0, label);
    int x = (int)strlen(label);
    attr_t qa = replace ? A_REVERSE : A_NORMAL;
    ui_draw_text(1, x, COLS - x - 1, query, (int)strlen(query), 0, NULL, 0, qa, qa);
    attrset(COLOR_PAIR(CP_DIM));
    mvhline(2, 0, ACS_HLINE, COLS);
    attrset(A_NORMAL);
}

static void place_cursor(const char *label, const char *query)
{
    int ql = (int)strlen(query);
    move(1, (int)strlen(label) + byte_to_vcol(query, ql, ql));
    curs_set(1);
}

/* Up/Down/PgUp/PgDn/Home/End in a result list. Returns 1 if handled. */
static int list_nav(int k, int *sel, int *top, int n, int h)
{
    int page = h > 1 ? h - 1 : 1;
    if (k == FK(KEY_UP))
        (*sel)--;
    else if (k == FK(KEY_DOWN))
        (*sel)++;
    else if (k == FK(KEY_PPAGE))
        *sel -= page;
    else if (k == FK(KEY_NPAGE))
        *sel += page;
    else
        return 0;
    if (*sel >= n)
        *sel = n - 1;
    if (*sel < 0)
        *sel = 0;
    if (*sel < *top)
        *top = *sel;
    if (*sel >= *top + h)
        *top = *sel - h + 1;
    return 1;
}

/* ---------- find file ---------- */

static int filter_files(StrList *files, const char *q, int *idx)
{
    int n = 0, qlen = (int)strlen(q), icase = !has_upper(q);
    if (qlen == 0) {
        for (int i = 0; i < files->n; i++)
            idx[n++] = i;
        return n;
    }
    /* matches in the file name first, then matches only in the folder part */
    for (int pass = 0; pass < 2; pass++) {
        for (int i = 0; i < files->n; i++) {
            const char *p = files->v[i];
            const char *base = strrchr(p, '/');
            base = base ? base + 1 : p;
            int in_name = find_str(base, (int)strlen(base), 0, q, qlen, icase) >= 0;
            int in_path = in_name || find_str(p, (int)strlen(p), 0, q, qlen, icase) >= 0;
            if ((pass == 0 && in_name) || (pass == 1 && in_path && !in_name))
                idx[n++] = i;
        }
    }
    return n;
}

int popup_find_file(char *out, size_t size)
{
    static char query[256];
    StrList files = {0};
    const char *label = "File name: ";

    erase();
    mvaddstr(0, 0, "Reading file list...");
    refresh();
    collect_files(&files);

    int *idx = xmalloc(sizeof(int) * (size_t)(files.n + 1));
    int n = filter_files(&files, query, idx), sel = 0, top = 0;
    int replace = query[0] != '\0', result = 0;

    for (;;) {
        int h = LINES - 3;
        char info[64];
        snprintf(info, sizeof(info), "%d / %d", n, files.n);
        draw_header("Find file  (Enter open, Esc cancel)", label, query, replace, info);
        if (h < 1)
            h = 1;
        if (sel >= top + h)
            top = sel - h + 1;
        int icase = !has_upper(query);
        for (int r = 0; r < h && top + r < n; r++) {
            const char *p = files.v[idx[top + r]];
            attr_t a = top + r == sel ? A_REVERSE : A_NORMAL;
            attrset(a);
            mvhline(3 + r, 0, ' ', COLS);
            ui_draw_text(3 + r, 1, COLS - 2, p, (int)strlen(p), 0, query, icase,
                         a, a | COLOR_PAIR(CP_MATCH));
        }
        attrset(A_NORMAL);
        place_cursor(label, query);
        refresh();

        int k = ui_getkey();
        if (k == K_ESC || k == CTRL('w') || k == CTRL('q') || k == CTRL('c') || k == CTRL('p'))
            break;
        if (ui_is_enter(k)) {
            if (n > 0) {
                snprintf(out, size, "%s", files.v[idx[sel]]);
                result = 1;
                break;
            }
            continue;
        }
        if (list_nav(k, &sel, &top, n, h))
            continue;
        if (ui_edit_field(query, sizeof(query), k, &replace)) {
            n = filter_files(&files, query, idx);
            sel = top = 0;
        }
    }
    free(idx);
    list_free(&files);
    return result;
}

/* ---------- search in all files ---------- */

static Hit *hits;
static int nhits;
static char last_query[256];

static void hits_clear(void)
{
    for (int i = 0; i < nhits; i++) {
        free(hits[i].path);
        free(hits[i].text);
    }
    free(hits);
    hits = NULL;
    nhits = 0;
}

static void hit_add(const char *path, int line, const char *text, int tlen)
{
    while (tlen > 0 && (*text == ' ' || *text == '\t')) {
        text++;
        tlen--;
    }
    while (tlen > 0 && text[tlen - 1] == '\r')
        tlen--;
    if (tlen > MAX_TEXT)
        tlen = MAX_TEXT;
    if (nhits % 1024 == 0)
        hits = xrealloc(hits, sizeof(Hit) * (size_t)(nhits + 1024));
    hits[nhits].path = xstrdup(path);
    hits[nhits].line = line;
    hits[nhits].text = xstrndup(text, (size_t)tlen);
    nhits++;
}

static void grep_rg(const char *q)
{
    char *argv[] = {"rg", "--null", "--line-number", "--no-heading",
                    "--color=never", "--fixed-strings", "--smart-case",
                    "--hidden", "--glob", "!.git", "--max-columns=500",
                    "--max-columns-preview", "-e", (char *)q, ".", NULL};
    size_t len;
    char *data = run_capture(argv, &len);
    if (!data)
        return;
    /* each result: path \0 line : text \n */
    char *p = data, *end = data + len;
    while (p < end && nhits < MAX_HITS) {
        char *nul = memchr(p, '\0', (size_t)(end - p));
        if (!nul)
            break;
        char *eol = memchr(nul + 1, '\n', (size_t)(end - nul - 1));
        if (!eol)
            eol = end;
        char *colon = memchr(nul + 1, ':', (size_t)(eol - nul - 1));
        if (colon) {
            int line = atoi(nul + 1);
            hit_add(strip_dot(p), line, colon + 1, (int)(eol - colon - 1));
        }
        p = eol + 1;
    }
    free(data);
}

static void grep_builtin(const char *q)
{
    StrList files = {0};
    int qlen = (int)strlen(q), icase = !has_upper(q);
    walk(".", &files);
    qsort(files.v, (size_t)files.n, sizeof(char *), cmp_str);

    for (int f = 0; f < files.n && nhits < MAX_HITS; f++) {
        FILE *fp = fopen(files.v[f], "rb");
        struct stat st;
        if (!fp)
            continue;
        if (fstat(fileno(fp), &st) != 0 || st.st_size > 20 * 1024 * 1024) {
            fclose(fp);
            continue;
        }
        size_t len = (size_t)st.st_size;
        char *data = xmalloc(len + 1);
        len = fread(data, 1, len, fp);
        fclose(fp);
        /* skip binary files */
        if (!memchr(data, '\0', len < 8000 ? len : 8000)) {
            size_t start = 0;
            int line = 1;
            for (size_t i = 0; i <= len && nhits < MAX_HITS; i++) {
                if (i < len && data[i] != '\n')
                    continue;
                int llen = (int)(i - start);
                if (find_str(data + start, llen, 0, q, qlen, icase) >= 0)
                    hit_add(files.v[f], line, data + start, llen);
                start = i + 1;
                line++;
            }
        }
        free(data);
    }
    list_free(&files);
}

static void run_grep(const char *q)
{
    hits_clear();
    snprintf(last_query, sizeof(last_query), "%s", q);
    if (!q[0])
        return;
    erase();
    mvprintw(0, 0, "Searching for \"%s\" ...", q);
    refresh();
    if (have_rg())
        grep_rg(q);
    else
        grep_builtin(q);
}

int popup_grep(const char *prefill, char *path, size_t psize, int *line,
               char *query, size_t qsize)
{
    static int sel, top;
    char q[256];
    const char *label = "Search: ";
    int replace = 0, result = 0;

    if (prefill && prefill[0] && strcmp(prefill, last_query) != 0) {
        snprintf(q, sizeof(q), "%s", prefill);
        replace = 1;
    } else {
        snprintf(q, sizeof(q), "%s", last_query);
        replace = q[0] != '\0';
    }

    for (;;) {
        int h = LINES - 3, changed = strcmp(q, last_query) != 0;
        if (h < 1)
            h = 1;
        char info[96];
        if (changed)
            snprintf(info, sizeof(info), "press Enter to search");
        else
            snprintf(info, sizeof(info), "%d result%s%s", nhits, nhits == 1 ? "" : "s",
                     nhits >= MAX_HITS ? " (limit)" : "");
        draw_header(have_rg() ? "Search in all files - ripgrep  (Enter search/open, Esc close)"
                              : "Search in all files - built-in  (Enter search/open, Esc close)",
                    label, q, replace, info);
        if (sel >= nhits)
            sel = nhits ? nhits - 1 : 0;
        if (sel >= top + h)
            top = sel - h + 1;
        if (top > sel)
            top = sel;

        int icase = !has_upper(last_query);
        for (int r = 0; r < h && top + r < nhits; r++) {
            Hit *hit = &hits[top + r];
            int y = 3 + r, sel_row = top + r == sel;
            attr_t a = sel_row ? A_REVERSE : A_NORMAL;
            char loc[600];
            snprintf(loc, sizeof(loc), "%s:%d: ", hit->path, hit->line);
            int ll = (int)strlen(loc);
            attrset(a);
            mvhline(y, 0, ' ', COLS);
            ui_draw_text(y, 1, COLS - 2, loc, ll, 0, NULL, 0, a | COLOR_PAIR(CP_PATH), 0);
            int lw = byte_to_vcol(loc, ll, ll);
            if (lw < COLS - 2)
                ui_draw_text(y, 1 + lw, COLS - 2 - lw, hit->text, (int)strlen(hit->text), 0,
                             last_query, icase, a, a | COLOR_PAIR(CP_MATCH));
        }
        attrset(A_NORMAL);
        place_cursor(label, q);
        refresh();

        int k = ui_getkey();
        if (k == K_ESC || k == CTRL('w') || k == CTRL('q') || k == CTRL('c') || k == CTRL('g'))
            break;
        if (ui_is_enter(k)) {
            if (changed || nhits == 0) {
                run_grep(q);
                sel = top = 0;
                replace = 0;
            } else {
                snprintf(path, psize, "%s", hits[sel].path);
                *line = hits[sel].line;
                snprintf(query, qsize, "%s", last_query);
                result = 1;
                break;
            }
            continue;
        }
        if (list_nav(k, &sel, &top, nhits, h))
            continue;
        ui_edit_field(q, sizeof(q), k, &replace);
    }
    return result;
}
