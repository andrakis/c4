// c4lc_inclnext_miss.c -- an #include_next nothing after its file's
// directory answers (src/tests/inclnext/a/miss.h): the compile stops,
// "cannot find include_next: miss.h" (c4lc-design 14.33)
#include <miss.h>
int main() { return 0; }
