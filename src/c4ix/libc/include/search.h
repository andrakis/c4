// search.h -- binary search trees: musl 1.2.5's tsearch, tfind, tdelete,
// twalk and tdestroy (AVL trees; MIT, ../musl/COPYRIGHT), as libc's unit
// search.c builds them (../musl/README). ncurses keeps its tparm cache in
// one.
//
// A tree is a void * the caller keeps, 0 when empty, and passes by
// address. A node found or made is returned as a pointer to its key,
// which the caller owns: tdelete frees the node, never the key. COMPAR
// is int (*)(const void *, const void *), strcmp's sense; ACTION, twalk's,
// void (*)(const void *node, VISIT, int depth); FREEKEY, tdestroy's, void
// (*)(void *key).

#ifndef __C4IX_SEARCH_H
#define __C4IX_SEARCH_H 1
#if defined(__cplusplus) && defined(__c4_gcc__)
extern "C" {
#endif
#include "libc.h"

typedef enum { preorder, postorder, endorder, leaf } VISIT;

void *tsearch(const void *key, void **rootp, int (*compar)(const void *, const void *));
void *tfind(const void *key, void *const *rootp, int (*compar)(const void *, const void *));
void *tdelete(const void *key, void **rootp, int (*compar)(const void *, const void *));
void twalk(const void *root, void (*action)(const void *, VISIT, int));
void tdestroy(void *root, void (*freekey)(void *));

#if defined(__cplusplus) && defined(__c4_gcc__)
}
#endif
#endif
