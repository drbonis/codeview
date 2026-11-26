#!/usr/bin/env bash
# Make docs/screenshot.png: run codeview on a clean copy of its own source
# code (only files tracked by git, no build files) in tmux,
# capture the screen with colors, convert it to HTML and take a picture of
# it with headless Chrome.
#
# Needs: tmux, python3, google-chrome (or chromium). Run from any folder:
#   tools/screenshot.sh
set -euo pipefail

ROOT=$(cd "$(dirname "$0")/.." && pwd)
COLS=110
ROWS=30
SESSION=codeview-shot
WORK=$(mktemp -d)
trap 'tmux kill-session -t "$SESSION" 2>/dev/null || true; rm -rf "$WORK"' EXIT

CHROME=$(command -v google-chrome || command -v chromium || command -v chromium-browser || true)
[ -n "$CHROME" ] || { echo "google-chrome or chromium is required" >&2; exit 1; }

make -C "$ROOT" -s codeview
mkdir "$WORK/codeview"
git -C "$ROOT" ls-files -z -- . ":!:docs" | (cd "$ROOT" && xargs -0 tar -cf -) | tar -xf - -C "$WORK/codeview"

# Start codeview in a detached terminal of a fixed size.
tmux kill-session -t "$SESSION" 2>/dev/null || true
tmux new-session -d -s "$SESSION" -x "$COLS" -y "$ROWS" -c "$WORK/codeview" "$ROOT/codeview ."
sleep 0.5

# Demo: open the src folder, open src/editor.c, find "wrap_line".
send() { tmux send-keys -t "$SESSION" "$@"; sleep 0.3; }
send Enter                     # expand src/ (first folder; docs/ is not copied)
send C-p; send editor.c Enter  # find file by name and open it
send C-l; send 140 Enter       # go to line 140
send C-f; send wrap_line Enter # find and highlight "wrap_line"

tmux capture-pane -eNpt "$SESSION" > "$WORK/screen.ans"
python3 -I "$ROOT/tools/ansi2html.py" "$WORK/screen.ans" "$WORK/screen.html"

# 14px DejaVu Sans Mono is about 8.43 px wide and 18 px high, plus padding.
WIDTH=$(( COLS * 843 / 100 + 26 ))
HEIGHT=$(( ROWS * 18 + 24 ))
mkdir -p "$ROOT/docs"
"$CHROME" --headless=new --disable-gpu --no-sandbox --hide-scrollbars \
    --window-size="$WIDTH,$HEIGHT" --screenshot="$ROOT/docs/screenshot.png" \
    "file://$WORK/screen.html" >/dev/null 2>&1
echo "Saved $ROOT/docs/screenshot.png"
