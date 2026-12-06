// C4 Test: a function defined twice in one unit is an error, static or
// not, in c4lc ("redefinition of function f") and c4fc alike (test-c4lc,
// test-c4sc-back, test-c4fc). c4cc took the later one without a word
// (multifun.c).

static int f (int a) { return a + 1; }
static int f (int a) { return a - 1; }

int main () { return f(4); }
