/* syntax.h - language detection and syntax highlighting of one line */
#ifndef SYNTAX_H
#define SYNTAX_H

enum { LANG_NONE, LANG_JSON, LANG_PYTHON };

/* Highlight class of each byte */
enum {
    HL_NORMAL = 0,
    HL_KEYWORD,   /* Python keywords */
    HL_STRING,
    HL_NUMBER,
    HL_COMMENT,
    HL_KEY,       /* JSON object key */
    HL_CONST,     /* true false null / True False None */
    HL_DECORATOR, /* Python @decorator */
    HL_FUNC,      /* name after def / class */
    HL_COUNT
};

/* Language from the file name; first_line (may be NULL) is used for a
 * "#!...python" shebang when the extension is not known. */
int syn_detect(const char *path, const char *first_line, int first_len);

/* Fill hl[0..len) with HL_* classes for one line. state is the state at
 * the start of the line (0 at the file start); returns the state at the
 * start of the next line. For Python: 0 normal, 1 inside a '''-string,
 * 2 inside a """-string. JSON and LANG_NONE always return 0 (and
 * LANG_NONE fills hl with HL_NORMAL). */
int syn_line(int lang, int state, const char *s, int len, unsigned char *hl);

#endif
