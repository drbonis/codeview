/* ui.h - ncurses setup, keys, colors, status line and prompts */
#ifndef UI_H
#define UI_H

#include <curses.h>

/* Function keys from ncurses are moved above the Unicode range so they
 * never collide with typed characters. */
#define FK(k) (0x200000 + (k))
#define CTRL(c) ((c) & 0x1f)
#define K_ESC 27

enum {
    CP_GUTTER = 1,
    CP_MATCH,
    CP_STATUS,
    CP_DIR,
    CP_PATH,
    CP_DIM,
    CP_TITLE,
    CP_KEYWORD,
    CP_STRING,
    CP_NUMBER,
    CP_COMMENT,
    CP_KEY,
    CP_CONST,
    CP_DECORATOR,
    CP_FUNC,
};

void ui_init(void);
void ui_end(void);
int ui_getkey(void);
int ui_is_backspace(int k);
int ui_is_enter(int k);

/* Main screen redraw, set by main.c. Prompts call it before drawing. */
extern void (*ui_redraw)(void);

void ui_msg(const char *fmt, ...);
const char *ui_get_msg(void);
void ui_clear_msg(void);

/* Draw one line of text with tabs expanded, starting at display column
 * coloff, clipped to width. Every match of hl is drawn with hl_attr. */
void ui_draw_text(int y, int x, int width, const char *s, int len, int coloff,
                  const char *hl, int icase, attr_t base, attr_t hl_attr);
/* Same, but draw only the bytes from..to of s. Matches are still found in
 * the whole line, so a match cut by a wrapped row stays highlighted.
 * If attrs is not NULL, attrs[i] is used instead of base for byte i. */
void ui_draw_text_range(int y, int x, int width, const char *s, int len, int from,
                        int to, int coloff, const char *hl, int icase, attr_t base,
                        const attr_t *attrs, attr_t hl_attr);

/* Edit a one-line text field. Returns 1 if the key changed the text.
 * If *replace is set, the first typed character replaces the old text. */
int ui_edit_field(char *buf, size_t size, int k, int *replace);

typedef void (*prompt_cb)(const char *text, void *ctx);
/* Prompt on the status line. Returns 1 on Enter, 0 on Esc. */
int ui_prompt(const char *label, char *buf, size_t size, int replace,
              prompt_cb on_change, void *ctx);
int ui_yesno(const char *question);

#endif
