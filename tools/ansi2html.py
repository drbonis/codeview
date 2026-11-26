#!/usr/bin/env python3
"""Convert terminal text with ANSI color codes (from `tmux capture-pane -e`)
to a standalone HTML page that looks like a dark terminal.

Usage: ansi2html.py INPUT.ans OUTPUT.html
"""
import html
import re
import sys

FG = "#d4d4d4"  # default text color
BG = "#1e1e1e"  # default background
PALETTE = [
    "#1e1e1e", "#cd3131", "#0dbc79", "#e5e510",
    "#2472c8", "#bc3fbc", "#11a8cd", "#e5e5e5",
    "#666666", "#f14c4c", "#23d18b", "#f5f543",
    "#3b8eea", "#d670d6", "#29b8db", "#ffffff",
]
SGR = re.compile(r"\x1b\[([0-9;]*)m")


def color256(n):
    if n < 16:
        return PALETTE[n]
    if n < 232:
        n -= 16
        steps = [0, 95, 135, 175, 215, 255]
        return "#%02x%02x%02x" % (steps[n // 36], steps[n // 6 % 6], steps[n % 6])
    v = 8 + (n - 232) * 10
    return "#%02x%02x%02x" % (v, v, v)


class State:
    def __init__(self):
        self.reset()

    def reset(self):
        self.fg = self.bg = None
        self.bold = self.underline = self.reverse = False

    def apply(self, params):
        codes = [int(p) if p else 0 for p in params.split(";")] if params else [0]
        i = 0
        while i < len(codes):
            c = codes[i]
            if c == 0:
                self.reset()
            elif c == 1:
                self.bold = True
            elif c == 22:
                self.bold = False
            elif c == 4:
                self.underline = True
            elif c == 24:
                self.underline = False
            elif c == 7:
                self.reverse = True
            elif c == 27:
                self.reverse = False
            elif 30 <= c <= 37:
                self.fg = PALETTE[c - 30]
            elif 90 <= c <= 97:
                self.fg = PALETTE[c - 90 + 8]
            elif c == 39:
                self.fg = None
            elif 40 <= c <= 47:
                self.bg = PALETTE[c - 40]
            elif 100 <= c <= 107:
                self.bg = PALETTE[c - 100 + 8]
            elif c == 49:
                self.bg = None
            elif c in (38, 48) and i + 2 < len(codes) and codes[i + 1] == 5:
                if c == 38:
                    self.fg = color256(codes[i + 2])
                else:
                    self.bg = color256(codes[i + 2])
                i += 2
            i += 1

    def style(self):
        fg, bg = self.fg or FG, self.bg or BG
        if self.reverse:
            fg, bg = bg, fg
        css = []
        if fg != FG:
            css.append("color:" + fg)
        if bg != BG:
            css.append("background:" + bg)
        if self.bold:
            css.append("font-weight:bold")
        if self.underline:
            css.append("text-decoration:underline")
        return ";".join(css)


def convert(text):
    state = State()
    out = []
    for line in text.rstrip("\n").split("\n"):
        pos = 0
        for m in list(SGR.finditer(line)) + [None]:
            end = m.start() if m else len(line)
            chunk = line[pos:end]
            if chunk:
                style = state.style()
                chunk = html.escape(chunk)
                out.append('<span style="%s">%s</span>' % (style, chunk) if style else chunk)
            if m:
                state.apply(m.group(1))
                pos = m.end()
        out.append("\n")
    return "".join(out)


def main():
    if len(sys.argv) != 3:
        sys.exit(__doc__)
    with open(sys.argv[1], encoding="utf-8", errors="replace") as f:
        body = convert(f.read())
    page = f"""<!doctype html>
<html><head><meta charset="utf-8"><title>codeview</title><style>
html, body {{ margin: 0; background: {BG}; }}
pre {{ margin: 0; padding: 12px; color: {FG}; background: {BG};
      font: 14px/18px "DejaVu Sans Mono", "Noto Sans Mono", monospace; }}
</style></head><body><pre>{body}</pre></body></html>
"""
    with open(sys.argv[2], "w", encoding="utf-8") as f:
        f.write(page)


if __name__ == "__main__":
    main()
