// c4lc_vaptr.c -- calls through pointers to variadic functions (c4lc-design
// 14.40): the arguments past the named ones go as a direct call's do, so
// the callee finds them where its own ... says. SQLite calls libc's fcntl
// through a pointer cast to int (*)(int, int, ...) (osFcntl). gcc wrote
// the golden (c4lc-vaptr.txt); under c4lc a variadic function reads its
// extra words through the va pointer after its last named parameter, as
// c4lc_vwide_b.c does.
#ifndef __c4_word__
#include <stdio.h>
#include <stdarg.h>
#else
// stdarg.h's, as include/stdarg.h has it (and c4lc_vwide_a.c): a variadic
// call's extra words gathered, the count first
int va_stack[256];
int va_top, *va_from, *va_at, va_n;
int *__c4cc_make_va(int count) {
    va_n = count;
    va_at = &count + count;
    va_from = va_stack + va_top;
    va_stack[va_top++] = count;
    while (va_n--) { va_stack[va_top++] = *va_at; --va_at; }
    return va_from;
}
#endif
// N ints after N
int sum(int n, ...) {
  int i, s;
  s = 0;
#ifndef __c4_word__
  va_list ap;
  va_start(ap, n);
  for (i = 0; i < n; i++) s = s + va_arg(ap, int);
  va_end(ap);
#else
  int *ap;
  ap = *((int **)&n - 1);
  for (i = 0; i < n; i++) s = s + ap[1 + i];
#endif
  return s * 10 + n;
}
// fcntl's shape: two named, then one pointer, written through
int ctl(int fd, int cmd, ...) {
  int *p;
#ifndef __c4_word__
  va_list ap;
  va_start(ap, cmd);
  p = va_arg(ap, int *);
  va_end(ap);
#else
  int *ap;
  ap = *((int **)&cmd - 1);
  p = (int *) ap[1];
#endif
  *p = fd * 100 + cmd;
  return fd + cmd;
}
// a string after the named one
int first(const char *what, ...) {
  char *s;
#ifndef __c4_word__
  va_list ap;
  va_start(ap, what);
  s = va_arg(ap, char *);
  va_end(ap);
#else
  int *ap;
  ap = *((int **)&what - 1);
  s = (char *) ap[1];
#endif
  printf("first %s: %s\n", what, s);
  return s[0];
}
typedef int (*vfn)(int, ...);
int (*gsum)(int, ...) = sum;
struct ops { int (*ctl)(int, int, ...); vfn add; };
// SQLite's way: a table of generic pointers, cast back at the call
typedef void (*anyfn)(void);
anyfn table[3] = { (anyfn) sum, (anyfn) ctl, (anyfn) first };
int main() {
  int (*f)(int, ...);
  vfn h;
  vfn arr[2];
  struct ops o;
  int lock, r;
  f = sum;
  printf("local: %d %d %d\n", f(3, 1, 2, 3), f(0), f(1, 40));
  printf("global: %d\n", gsum(2, 5, 6));
  h = sum;
  arr[0] = sum; arr[1] = h;
  printf("typedef and array: %d %d\n", h(4, 1, 1, 1, 1), arr[1](2, 7, 8));
  o.ctl = ctl; o.add = sum;
  lock = 0;
  r = o.ctl(3, 7, &lock);
  printf("member: %d lock %d, %d\n", r, lock, o.add(1, 9));
  lock = 0;
  r = ((int (*)(int, int, ...)) table[1])(4, 2, &lock);
  printf("cast from a table: %d lock %d, sum %d\n", r, lock, ((int (*)(int, ...)) table[0])(3, 10, 20, 30));
  r = ((int (*)(const char *, ...)) table[2])("name", "sqlite");
  printf("a string: %d\n", r);
  r = ctl(1, 1, &lock);
  printf("direct still: %d %d lock %d\n", sum(2, 3, 4), r, lock);
  return 0;
}
