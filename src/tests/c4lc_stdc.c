// c4lc_stdc.c -- __STDC__ and __STDC_VERSION__ (c4lc-design 14.32): a
// C99 compiler's answers, as gcc -std=c99 gives them, from every compiler
// of the tree. A program asks by #if, as zlib's zconf.h does: without
// __STDC__ it took c4lc for a pre-ANSI compiler and #defined const away.
#if defined(__STDC__) && __STDC__ == 1
#define STDC_SAYS "__STDC__ is 1"
#else
#define STDC_SAYS "no __STDC__"
#endif
#if !defined(__STDC_VERSION__)
#define VER_SAYS "no __STDC_VERSION__"
#elif __STDC_VERSION__ >= 201112L
#define VER_SAYS "C11 or later"
#elif __STDC_VERSION__ >= 199901L
#define VER_SAYS "C99"
#else
#define VER_SAYS "before C99"
#endif
// zconf.h's own test, and what it does without STDC
#if !defined(STDC) && (defined(__STDC__) || defined(__cplusplus))
#  define STDC
#endif
#ifndef STDC
#  define const
#endif
#ifdef const
#define CONST_SAYS "const defined away"
#else
#define CONST_SAYS "const is const"
#endif

int main() {
    printf("%s\n", STDC_SAYS);
    printf("%s\n", VER_SAYS);
    printf("%d\n", (int)(__STDC_VERSION__ - 199900L));
    printf("%s\n", CONST_SAYS);
    return 0;
}
