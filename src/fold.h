/* fold.h - find the regions of a file that can be folded (hidden) */
#ifndef FOLD_H
#define FOLD_H

#include "buffer.h"

/* Fill end[0..b->nlines) with fold regions. end[i] is the last line that
 * is hidden when line i is folded (so lines i+1..end[i] are hidden), or -1
 * if no region starts at line i. When set, end[i] > i.
 * lang is a LANG_* value from syntax.h. states[i] is the syntax state at
 * the start of line i (non-zero: inside a multi-line string); it is used
 * for Python and may be NULL (then all states count as 0). */
void fold_compute(int lang, const Buffer *b, const unsigned char *states, int *end);

#endif
