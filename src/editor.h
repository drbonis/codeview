/* editor.h - the editor pane: cursor, scrolling, drawing, editing, find */
#ifndef EDITOR_H
#define EDITOR_H

#include "buffer.h"

#include <stddef.h>

typedef struct {
    Buffer buf;
    int open;          /* a file is loaded */
    int cy, cx;        /* cursor: line index and byte offset */
    int want_vcol;     /* column kept when moving up and down; with wrap,
                          the column inside the screen row */
    int rowoff, coloff;
    int wrap;          /* wrap long lines */
    int segoff;        /* with wrap: first screen row of line rowoff shown */
    int textw;         /* text width from last draw */
    int center;        /* center the cursor line on next draw */
    int view_h;        /* text rows from last draw */
    int scr_y, scr_x;  /* cursor screen position from last draw */
    char search[256];  /* highlighted search text */

    int lang;          /* LANG_* from syntax.h */
    /* Per-line data, recomputed when the text changes (dirty). Size meta_cap. */
    unsigned char *synstate; /* syntax state at the start of each line */
    int *fold_end;           /* fold regions, see fold_compute() */
    unsigned char *folded;   /* line starts a region that is folded now */
    int *hidden_by;          /* -1, or the folded line that hides this line */
    int meta_cap;
    int dirty;
} Editor;

/* Open path and go to line (1-based, 0 = keep top). Creates an empty
 * buffer if the file does not exist. Returns 0 or -1 (err filled). */
int ed_open(Editor *e, const char *path, int line, char *err, size_t errlen);
void ed_goto(Editor *e, int line, int col);
void ed_draw(Editor *e, int top, int left, int h, int w);
void ed_key(Editor *e, int k);
void ed_set_wrap(Editor *e, int on);

/* Fold or unfold the region at the cursor (the region that starts on the
 * cursor line, or else the smallest region that contains it). Returns 0
 * if there is no region there. */
int ed_fold_toggle(Editor *e);
/* Fold all regions (fold = 1) or unfold all (fold = 0). In JSON, the
 * outer regions stay open, so the top-level keys are shown. Returns the
 * number of regions changed. */
int ed_fold_all(Editor *e, int fold);

/* Find e->search. dir is 1 (forward) or -1 (backward). If skip_current
 * is set, a match at the cursor is not counted. Wraps at the file end.
 * Returns 1 if found (cursor moved), 0 otherwise. */
int ed_find(Editor *e, int dir, int skip_current);
/* Copy the identifier under the cursor into out. Returns its length.
 * If start is not NULL, it receives the byte offset where the word starts. */
int ed_word_at_cursor(Editor *e, char *out, size_t size, int *start);

#endif
