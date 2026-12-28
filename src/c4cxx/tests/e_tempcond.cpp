// expect: a temporary of a class with a destructor in a branch of ?:, && or || is not supported
struct S { int v; S (int x) : v (x) {} ~S () {} int get () const { return v; } };
int f (int c) { return c ? S (1).get () : 0; }
