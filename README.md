# codeview

A minimal terminal code navigator and editor, written in C with ncurses.

- File tree on the left
- Find a file by part of its name (`Ctrl+P`)
- Find text in the open file, with all matches highlighted (`Ctrl+F`)
- Search text in all files of the folder (`Ctrl+G`), using ripgrep when it
  is installed, or a built-in search when it is not
- Long lines wrap at word boundaries (`Ctrl+E` turns wrapping off)
- Basic editing and saving (UTF-8 support)

## Build and install

```bash
sudo apt install build-essential libncurses-dev   # build dependencies
sudo apt install ripgrep                          # optional, faster search
make
make install            # installs to ~/.local/bin/codeview
```

To install to another place: `make install PREFIX=/usr/local` (with sudo).

## Usage

```bash
codeview                 # current folder
codeview path/to/folder  # another folder
codeview path/to/file.c  # current folder, open this file
```

The root folder is the start folder. All searches use the root folder.

## Keys

| Key | Action |
|---|---|
| `F1` / `Ctrl+K` | Help: show the list of all keys |
| `Ctrl+P` | Find file by name (part of the name, or of the path) |
| `Ctrl+G` | Search text in all files. Enter runs the search; Enter again opens the selected result |
| `Ctrl+F` | Find in the open file. Starts with the word under the cursor |
| `F3` / `Ctrl+N` | Next match |
| `Shift+F3` / `Ctrl+R` | Previous match |
| `Esc` | Remove the search highlight |
| `Ctrl+L` | Go to line |
| `Ctrl+S` | Save |
| `Ctrl+W` | Quit (asks if there are unsaved changes) |
| `Ctrl+E` | Line wrap on / off (on at start) |
| `Ctrl+B` | Show / hide the file tree |
| `Ctrl+T` | Move focus between the file tree and the editor (`Tab` also leaves the tree) |
| `F5` | Reload the file tree |

In the file tree: arrows move, `Enter` opens a file or opens/closes a folder,
`Right` opens a folder, `Left` closes a folder or moves to its parent.

In popups and text fields, `Esc` (or `Ctrl+W`) closes them.
`Backspace` deletes, `Ctrl+U` clears the field. When the
text is shown selected (reverse colors), the first key you type replaces it.

### Search rules

- **Smart case:** a search ignores upper/lower case, unless the text contains
  an upper-case letter.
- Text is searched as plain text (no regular expressions).
- `.git` folders are skipped. With ripgrep, files in `.gitignore` are also skipped.
- Project search shows at most 10,000 results.

## Limits (version 1)

- No undo, no text selection, no copy/paste inside the app (use the terminal's paste).
- No syntax colors.
- Tabs are shown 4 columns wide and are saved as tab characters. In a
  wrapped line, tab stops count from the start of each screen row.
- Binary files are not opened.

## Source files

| File | Content |
|---|---|
| `src/main.c` | Start, screen layout, main key loop, status bar |
| `src/editor.c` | Editor pane: cursor, scrolling, drawing, editing, find |
| `src/buffer.c` | File text as lines; load and save |
| `src/tree.c` | File tree pane |
| `src/search.c` | "Find file" and "search in all files" popups |
| `src/ui.c` | ncurses setup, keys, colors, prompts, text drawing |
| `src/util.c` | UTF-8 and string helpers |
