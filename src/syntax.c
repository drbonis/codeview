/* syntax.c - language detection and syntax highlighting of one line */
#include "syntax.h"

#include <string.h>

static int is_ident(int c)
{
    return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') ||
           (c >= '0' && c <= '9') || c == '_' || c >= 0x80;
}

static int is_digit(int c)
{
    return c >= '0' && c <= '9';
}

static int lower(int c)
{
    return (c >= 'A' && c <= 'Z') ? c + 32 : c;
}

static void fill(unsigned char *hl, int from, int to, int cls)
{
    for (int i = from; i < to; i++)
        hl[i] = (unsigned char)cls;
}

/* 1 if word w[0..n) equals the NUL-terminated string lit */
static int word_is(const char *w, int n, const char *lit)
{
    return (int)strlen(lit) == n && memcmp(w, lit, (size_t)n) == 0;
}

/* ---- language detection ---- */

static int ext_is(const char *ext, const char *lit)
{
    for (; *lit; ext++, lit++)
        if (lower((unsigned char)*ext) != *lit)
            return 0;
    return *ext == '\0';
}

int syn_detect(const char *path, const char *first_line, int first_len)
{
    const char *base = path ? strrchr(path, '/') : NULL;
    base = base ? base + 1 : path;
    const char *dot = base ? strrchr(base, '.') : NULL;
    if (dot) {
        const char *e = dot + 1;
        if (ext_is(e, "json") || ext_is(e, "geojson") || ext_is(e, "ipynb"))
            return LANG_JSON;
        if (ext_is(e, "py") || ext_is(e, "pyw") || ext_is(e, "pyi"))
            return LANG_PYTHON;
    }
    if (first_line && first_len >= 2 && first_line[0] == '#' &&
        first_line[1] == '!') {
        for (int i = 2; i + 6 <= first_len; i++)
            if (memcmp(first_line + i, "python", 6) == 0)
                return LANG_PYTHON;
    }
    return LANG_NONE;
}

/* ---- JSON ---- */

/* Scan a string whose opening quote is at s[i]. Returns the index after
 * the closing quote (or len when unterminated). */
static int scan_quoted(const char *s, int len, int i)
{
    char q = s[i++];
    while (i < len) {
        if (s[i] == '\\') {
            i += 2;
            continue;
        }
        if (s[i] == q)
            return i + 1;
        i++;
    }
    return len;
}

static void json_line(const char *s, int len, unsigned char *hl)
{
    int i = 0;
    while (i < len) {
        char c = s[i];
        if (c == '"') {
            int e = scan_quoted(s, len, i);
            int j = e;
            while (j < len && (s[j] == ' ' || s[j] == '\t'))
                j++;
            fill(hl, i, e, (j < len && s[j] == ':') ? HL_KEY : HL_STRING);
            i = e;
        } else if (c == '/' && i + 1 < len && s[i + 1] == '/') {
            fill(hl, i, len, HL_COMMENT);
            i = len;
        } else if (is_digit(c) || (c == '-' && i + 1 < len && is_digit(s[i + 1]))) {
            int j = i + 1;
            while (j < len && is_digit(s[j]))
                j++;
            if (j + 1 < len && s[j] == '.' && is_digit(s[j + 1])) {
                j++;
                while (j < len && is_digit(s[j]))
                    j++;
            }
            if (j < len && (s[j] == 'e' || s[j] == 'E')) {
                int k = j + 1;
                if (k < len && (s[k] == '+' || s[k] == '-'))
                    k++;
                if (k < len && is_digit(s[k])) {
                    while (k < len && is_digit(s[k]))
                        k++;
                    j = k;
                }
            }
            if (j < len && is_ident(s[j])) {
                /* glued to letters: not a number */
                while (j < len && is_ident(s[j]))
                    j++;
                fill(hl, i, j, HL_NORMAL);
            } else {
                fill(hl, i, j, HL_NUMBER);
            }
            i = j;
        } else if (is_ident(c)) {
            int j = i;
            while (j < len && is_ident(s[j]))
                j++;
            int n = j - i;
            int cls = HL_NORMAL;
            if (word_is(s + i, n, "true") || word_is(s + i, n, "false") ||
                word_is(s + i, n, "null"))
                cls = HL_CONST;
            fill(hl, i, j, cls);
            i = j;
        } else {
            hl[i++] = HL_NORMAL;
        }
    }
}

/* ---- Python ---- */

static const char *const py_keywords[] = {
    "and", "as", "assert", "async", "await", "break", "class", "continue",
    "def", "del", "elif", "else", "except", "finally", "for", "from",
    "global", "if", "import", "in", "is", "lambda", "nonlocal", "not", "or",
    "pass", "raise", "return", "try", "while", "with", "yield", NULL
};

static int is_keyword(const char *w, int n)
{
    for (int k = 0; py_keywords[k]; k++)
        if (word_is(w, n, py_keywords[k]))
            return 1;
    return 0;
}

static int is_prefix_char(int c)
{
    c = lower(c);
    return c == 'r' || c == 'b' || c == 'f' || c == 'u';
}

/* Scan the inside of a triple-quoted string from s[i] (q is ' or ").
 * Returns the index after the closing triple quote, or -1 if the string
 * does not end on this line. */
static int scan_triple(const char *s, int len, int i, char q)
{
    while (i < len) {
        if (s[i] == '\\') {
            i += 2;
            continue;
        }
        if (s[i] == q && i + 2 < len && s[i + 1] == q && s[i + 2] == q)
            return i + 3;
        i++;
    }
    return -1;
}

/* Scan a number starting at s[i] (a digit, or '.' followed by a digit).
 * Returns the index after it. */
static int scan_number(const char *s, int len, int i)
{
    int j = i;
    if (s[j] == '0' && j + 1 < len &&
        (lower(s[j + 1]) == 'x' || lower(s[j + 1]) == 'o' || lower(s[j + 1]) == 'b')) {
        j += 2;
        while (j < len && (is_digit(s[j]) || s[j] == '_' ||
                           (lower(s[j]) >= 'a' && lower(s[j]) <= 'f')))
            j++;
        return j;
    }
    while (j < len && (is_digit(s[j]) || s[j] == '_'))
        j++;
    if (j < len && s[j] == '.') {
        j++;
        while (j < len && (is_digit(s[j]) || s[j] == '_'))
            j++;
    }
    if (j < len && lower(s[j]) == 'e') {
        int k = j + 1;
        if (k < len && (s[k] == '+' || s[k] == '-'))
            k++;
        if (k < len && is_digit(s[k])) {
            while (k < len && (is_digit(s[k]) || s[k] == '_'))
                k++;
            j = k;
        }
    }
    if (j < len && lower(s[j]) == 'j')
        j++;
    return j;
}

static int python_line(int state, const char *s, int len, unsigned char *hl)
{
    int i = 0;
    int expect_name = 0; /* previous word was def or class */
    int line_start = (state == 0);

    if (state) {
        char q = state == 1 ? '\'' : '"';
        int e = scan_triple(s, len, 0, q);
        if (e < 0) {
            fill(hl, 0, len, HL_STRING);
            return state;
        }
        fill(hl, 0, e, HL_STRING);
        i = e;
        state = 0;
    }

    while (i < len) {
        char c = s[i];
        if (c == ' ' || c == '\t') {
            hl[i++] = HL_NORMAL;
            continue;
        }
        if (line_start && c == '@') {
            int j = i + 1;
            while (j < len && (is_digit(s[j]) || is_ident(s[j]) || s[j] == '.'))
                j++;
            fill(hl, i, j, HL_DECORATOR);
            i = j;
            line_start = 0;
            continue;
        }
        line_start = 0;
        if (c == '#') {
            fill(hl, i, len, HL_COMMENT);
            return 0;
        }
        if (c == '"' || c == '\'') {
            int e;
            if (i + 2 < len && s[i + 1] == c && s[i + 2] == c) {
                e = scan_triple(s, len, i + 3, c);
                if (e < 0) {
                    fill(hl, i, len, HL_STRING);
                    return c == '\'' ? 1 : 2;
                }
            } else {
                e = scan_quoted(s, len, i);
            }
            fill(hl, i, e, HL_STRING);
            i = e;
            expect_name = 0;
            continue;
        }
        if (is_digit(c) || (c == '.' && i + 1 < len && is_digit(s[i + 1]))) {
            int e = scan_number(s, len, i);
            fill(hl, i, e, HL_NUMBER);
            i = e;
            expect_name = 0;
            continue;
        }
        if (is_ident(c)) {
            int j = i;
            while (j < len && is_ident(s[j]))
                j++;
            int n = j - i;
            /* string prefix like rb'...' or f"..." */
            if (n <= 2 && j < len && (s[j] == '"' || s[j] == '\'')) {
                int ok = 1;
                for (int k = i; k < j; k++)
                    if (!is_prefix_char((unsigned char)s[k]))
                        ok = 0;
                if (ok) {
                    char q = s[j];
                    int e;
                    if (j + 2 < len && s[j + 1] == q && s[j + 2] == q) {
                        e = scan_triple(s, len, j + 3, q);
                        if (e < 0) {
                            fill(hl, i, len, HL_STRING);
                            return q == '\'' ? 1 : 2;
                        }
                    } else {
                        e = scan_quoted(s, len, j);
                    }
                    fill(hl, i, e, HL_STRING);
                    i = e;
                    expect_name = 0;
                    continue;
                }
            }
            int cls = HL_NORMAL;
            int was_expect = expect_name;
            expect_name = 0;
            if (was_expect) {
                cls = HL_FUNC;
            } else if (word_is(s + i, n, "True") || word_is(s + i, n, "False") ||
                       word_is(s + i, n, "None")) {
                cls = HL_CONST;
            } else if (is_keyword(s + i, n)) {
                cls = HL_KEYWORD;
                if (word_is(s + i, n, "def") || word_is(s + i, n, "class"))
                    expect_name = 1;
            }
            fill(hl, i, j, cls);
            i = j;
            continue;
        }
        hl[i++] = HL_NORMAL;
        expect_name = 0;
    }
    return 0;
}

int syn_line(int lang, int state, const char *s, int len, unsigned char *hl)
{
    if (lang == LANG_JSON) {
        json_line(s, len, hl);
        return 0;
    }
    if (lang == LANG_PYTHON)
        return python_line(state, s, len, hl);
    fill(hl, 0, len, HL_NORMAL);
    return 0;
}
