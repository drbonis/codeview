/* ui.c - ncurses setup, keys, colors, status line and prompts */
#include "ui.h"
#include "util.h"

#include <locale.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

void (*ui_redraw)(void);

static char msg[512];

void ui_init(void)
{
    setlocale(LC_ALL, "");
    set_escdelay(25);
    initscr();
    raw(); /* Ctrl+S, Ctrl+Q, Ctrl+C reach the program */
    noecho();
    nonl();
    keypad(stdscr, TRUE);
    if (has_colors()) {
        start_color();
        use_default_colors();
        init_pair(CP_GUTTER, COLOR_YELLOW, -1);
        init_pair(CP_MATCH, COLOR_BLACK, COLOR_YELLOW);
        init_pair(CP_STATUS, COLOR_BLACK, COLOR_CYAN);
        init_pair(CP_DIR, COLOR_BLUE, -1);
        init_pair(CP_PATH, COLOR_MAGENTA, -1);
        init_pair(CP_DIM, COLOR_CYAN, -1);
        init_pair(CP_TITLE, COLOR_BLACK, COLOR_GREEN);
        init_pair(CP_KEYWORD, COLOR_BLUE, -1);
        init_pair(CP_STRING, COLOR_GREEN, -1);
        init_pair(CP_NUMBER, COLOR_MAGENTA, -1);
        init_pair(CP_COMMENT, COLOR_CYAN, -1);
        init_pair(CP_KEY, COLOR_BLUE, -1);
        init_pair(CP_CONST, COLOR_RED, -1);
        init_pair(CP_DECORATOR, COLOR_YELLOW, -1);
        init_pair(CP_FUNC, COLOR_YELLOW, -1);
    }
}

void ui_end(void)
{
    endwin();
}

/* ncurses returns ESC alone when it does not know a key sequence. The rest
 * of the sequence is already waiting: read it so it is not typed into the
 * file. Returns K_ESC for a real Esc key, a key code, or -1 to ignore. */
static int read_escape(void)
{
    char seq[32];
    int n = 0, c;

    timeout(0);
    c = getch();
    if (c == ERR) {
        timeout(-1);
        return K_ESC;
    }
    if (c == '[' || c == 'O') {
        /* CSI / SS3: parameters, then one final byte in 0x40..0x7E */
        while ((c = getch()) != ERR && n < (int)sizeof(seq) - 1) {
            seq[n++] = (char)c;
            if (c >= 0x40 && c <= 0x7E)
                break;
        }
    }
    timeout(-1);
    seq[n] = '\0';
    if (!strcmp(seq, "1;2R"))
        return FK(KEY_F(15)); /* Shift+F3 when terminfo does not list it */
    return -1;                /* Alt+key or unknown sequence */
}

int ui_getkey(void)
{
    wint_t ch;
    int r = get_wch(&ch);
    if (r == ERR)
        return -1;
    if (r == KEY_CODE_YES)
        return FK((int)ch);
    if (ch == K_ESC)
        return read_escape();
    return (int)ch;
}

int ui_is_backspace(int k)
{
    return k == 127 || k == CTRL('h') || k == FK(KEY_BACKSPACE);
}

int ui_is_enter(int k)
{
    return k == '\r' || k == '\n' || k == FK(KEY_ENTER);
}

void ui_msg(const char *fmt, ...)
{
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(msg, sizeof(msg), fmt, ap);
    va_end(ap);
}

const char *ui_get_msg(void)
{
    return msg;
}

void ui_clear_msg(void)
{
    msg[0] = '\0';
}

void ui_draw_text(int y, int x, int width, const char *s, int len, int coloff,
                  const char *hl, int icase, attr_t base, attr_t hl_attr)
{
    ui_draw_text_range(y, x, width, s, len, 0, len, coloff, hl, icase, base, NULL, hl_attr);
}

void ui_draw_text_range(int y, int x, int width, const char *s, int len, int from,
                        int to, int coloff, const char *hl, int icase, attr_t base,
                        const attr_t *attrs, attr_t hl_attr)
{
    unsigned char *mark = NULL;
    int qlen = hl ? (int)strlen(hl) : 0;

    if (qlen > 0) {
        mark = calloc((size_t)len + 1, 1);
        int pos = 0, p;
        while (mark && (p = find_str(s, len, pos, hl, qlen, icase)) >= 0) {
            memset(mark + p, 1, (size_t)qlen);
            pos = p + qlen;
        }
    }

    int i = from, v = 0, nb, cp;
    while (i < to) {
        int w = char_width(s, len, i, v, &nb);
        if (v + w <= coloff) {
            v += w;
            i += nb;
            continue;
        }
        if (v - coloff >= width)
            break;
        attrset(mark && mark[i] ? hl_attr : attrs ? attrs[i] : base);
        utf8_decode(s, len, i, &cp);
        int sx = x + v - coloff;
        if (cp == '\t' || v < coloff || v + w - coloff > width) {
            /* tab, or a wide char cut at the left or right edge */
            int start = v < coloff ? coloff : v;
            for (int c = start; c < v + w && c - coloff < width; c++)
                mvaddch(y, x + c - coloff, ' ');
        } else if (cp_printable(cp)) {
            mvaddnstr(y, sx, s + i, nb);
        } else {
            mvaddch(y, sx, '?');
        }
        v += w;
        i += nb;
    }
    attrset(A_NORMAL);
    free(mark);
}

int ui_edit_field(char *buf, size_t size, int k, int *replace)
{
    size_t len = strlen(buf);

    if (ui_is_backspace(k)) {
        if (replace && *replace) {
            buf[0] = '\0';
            *replace = 0;
            return 1;
        }
        if (len == 0)
            return 0;
        buf[utf8_prev(buf, (int)len)] = '\0';
        return 1;
    }
    if (k == CTRL('u')) {
        buf[0] = '\0';
        return 1;
    }
    if (k >= 32 && k != 127 && k < 0x110000) {
        char enc[4];
        int n = utf8_encode(k, enc);
        if (replace && *replace) {
            buf[0] = '\0';
            len = 0;
            *replace = 0;
        }
        if (len + (size_t)n + 1 > size)
            return 0;
        memcpy(buf + len, enc, (size_t)n);
        buf[len + (size_t)n] = '\0';
        return 1;
    }
    return 0;
}

static void draw_prompt(const char *label, const char *buf, int replace)
{
    int y = LINES - 1;
    move(y, 0);
    clrtoeol();
    attrset(A_BOLD);
    mvaddstr(y, 0, label);
    attrset(replace ? A_REVERSE : A_NORMAL);
    int x = (int)strlen(label);
    ui_draw_text(y, x, COLS - x - 1, buf, (int)strlen(buf), 0, NULL, 0,
                 replace ? A_REVERSE : A_NORMAL, A_NORMAL);
    attrset(A_NORMAL);
    move(y, x + byte_to_vcol(buf, (int)strlen(buf), (int)strlen(buf)));
    curs_set(1);
}

int ui_prompt(const char *label, char *buf, size_t size, int replace,
              prompt_cb on_change, void *ctx)
{
    for (;;) {
        if (ui_redraw)
            ui_redraw();
        draw_prompt(label, buf, replace);
        refresh();
        int k = ui_getkey();
        if (ui_is_enter(k))
            return 1;
        if (k == K_ESC || k == CTRL('w') || k == CTRL('q') || k == CTRL('c'))
            return 0;
        if (ui_edit_field(buf, size, k, &replace) && on_change)
            on_change(buf, ctx);
    }
}

int ui_yesno(const char *question)
{
    for (;;) {
        if (ui_redraw)
            ui_redraw();
        int y = LINES - 1;
        move(y, 0);
        clrtoeol();
        attrset(A_BOLD);
        mvaddnstr(y, 0, question, COLS - 1);
        attrset(A_NORMAL);
        curs_set(1);
        refresh();
        int k = ui_getkey();
        if (k == 'y' || k == 'Y')
            return 1;
        if (k == 'n' || k == 'N' || k == K_ESC || k == CTRL('c'))
            return 0;
    }
}
