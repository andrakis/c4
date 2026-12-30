// c4lc_declfn.c -- declarators of functions that return function pointers
// (c4lc-design 14.38): `T (*f(A))(B)` is a function f taking A that returns
// a pointer to a function taking B returning T, and `T (*(*p)(A))(B)` is a
// pointer to such a function. SQLite's sqlite3_vfs.xDlSym, unixDlSym and
// sqlite3OsDlSym are written so. gcc wrote the golden (c4lc-declfn.txt).
int calls;
void hello(void) { calls = calls + 1; printf("hello, calls %d\n", calls); }
void bye(void) { calls = calls + 10; printf("bye, calls %d\n", calls); }
int twice(int v) { return v * 2; }
int thrice(int v) { return v * 3; }
// a prototype, then the definition (SQLite's unixDlSym)
static void (*pick(void *p, const char *name))(void);
static void (*pick(void *p, const char *name))(void) {
  if (name[0] == 'h') return hello;
  return bye;
}
// one returning a pointer to a function with a parameter, and a definition
// with no prototype before it
int (*arith(int which))(int) {
  if (which) return thrice;
  return twice;
}
// a pointer to a function returning a function pointer (sqlite3_vfs.xDlSym)
struct vfs {
  int version;
  void (*(*xDlSym)(void *, const char *))(void);
  int (*(*xArith)(int))(int);
};
// one taken as a parameter
void (*through(void (*(*f)(void *, const char *))(void), const char *n))(void) {
  return f(0, n);
}
// its name in parentheses: perl's Configure probes each function so
void *target() { return 0; }
void *(*(probe()))() { return &target; }
int main() {
  struct vfs v;
  void (*fn)(void);
  int (*af)(int);
  void (*(*local)(void *, const char *))(void);
  void (*(*table[2])(void *, const char *))(void);
  v.version = 3;
  v.xDlSym = pick;
  v.xArith = arith;
  fn = pick(0, "hello");
  fn();
  fn = v.xDlSym(0, "bye");
  fn();
  af = v.xArith(1);
  printf("arith 1: %d\n", af(7));
  af = arith(0);
  printf("arith 0: %d\n", af(7));
  local = pick;
  fn = local(0, "h");
  fn();
  // SQLite's cast of dlsym, its type an abstract one
  local = (void (*(*)(void *, const char *))(void)) pick;
  fn = local(0, "b");
  fn();
  table[0] = pick;
  table[1] = 0;
  fn = table[0](0, "hi");
  fn();
  fn = through(pick, "b");
  fn();
  printf("sizes: %d %d\n", (int) (sizeof(v.xDlSym) == sizeof(void *)), (int) (sizeof(local) == sizeof(void *)));
  printf("probe: %d\n", probe() == &target);
  printf("version %d, calls %d\n", v.version, calls);
  return 0;
}
