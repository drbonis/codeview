/* search.h - "find file by name" and "search in all files" popups */
#ifndef SEARCH_H
#define SEARCH_H

#include <stddef.h>

/* Full-screen file name filter. Returns 1 and fills out if a file was
 * chosen, 0 if cancelled. */
int popup_find_file(char *out, size_t size);

/* Full-screen project search. prefill (may be empty) replaces the old
 * query. Returns 1 and fills path, line and the used query if a result
 * was chosen, 0 if cancelled. Results stay for the next call. */
int popup_grep(const char *prefill, char *path, size_t psize, int *line,
               char *query, size_t qsize);

#endif
