/* tree.h - the file tree pane on the left */
#ifndef TREE_H
#define TREE_H

typedef struct {
    char *path; /* relative to the root folder */
    char *name;
    int depth;
    int is_dir;
    int expanded;
} TreeEntry;

typedef struct {
    TreeEntry *e; /* visible entries, in display order */
    int n, cap;
    int sel, top;
    int view_h;
} Tree;

void tree_load(Tree *t);
void tree_free(Tree *t);
/* Re-read the folders from disk, keeping open folders and the selection. */
void tree_refresh(Tree *t);
void tree_draw(Tree *t, int top, int left, int h, int w, int focused,
               const char *open_path);
/* Handle a key. Returns the path of a file to open, or NULL. */
const char *tree_key(Tree *t, int k);
/* The path of the selected entry if it is a file, or NULL. */
const char *tree_selected_file(const Tree *t);

#endif
