/* diskrec.c -- every write c4pc-host makes to one of its disks, kept in
 * order (test-pkg-kernel.sh: the power gone after any of them). Loaded
 * before libc:
 *
 *   gcc -shared -fPIC -O2 -o diskrec.so diskrec.c -ldl
 *   DISKREC=DISK.img DISKREC_OUT=FILE LD_PRELOAD=./diskrec.so c4pc-host ...
 *
 * host.c writes a disk with fseeko and fwrite, and flushes it with fflush.
 * A record in FILE is the offset (8 bytes), the length (4) and the bytes; a
 * length of 0 is a flush, the drive's cache written out. */
#define _GNU_SOURCE
#include <dlfcn.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static FILE *disk, *out;

static void rec(uint64_t at, uint32_t n, const void *b) {
  static size_t (*w)(const void *, size_t, size_t, FILE *);
  if (!w) w = dlsym(RTLD_NEXT, "fwrite");
  w(&at, 8, 1, out); w(&n, 4, 1, out);
  if (n) w(b, 1, n, out);
}

static FILE *opened(const char *path, const char *mode, FILE *f) {
  const char *d = getenv("DISKREC"), *o = getenv("DISKREC_OUT");
  if (f && d && o && !disk && strchr(mode, '+') && !strcmp(path, d)) {
    FILE *(*op)(const char *, const char *) = dlsym(RTLD_NEXT, "fopen");
    disk = f;
    out = op(o, "wb");
    if (!out) { perror(o); exit(1); }
  }
  return f;
}
FILE *fopen(const char *path, const char *mode) {
  FILE *(*op)(const char *, const char *) = dlsym(RTLD_NEXT, "fopen");
  return opened(path, mode, op(path, mode));
}
FILE *fopen64(const char *path, const char *mode) {
  FILE *(*op)(const char *, const char *) = dlsym(RTLD_NEXT, "fopen64");
  return opened(path, mode, op(path, mode));
}
size_t fwrite(const void *b, size_t s, size_t n, FILE *f) {
  static size_t (*w)(const void *, size_t, size_t, FILE *);
  if (!w) w = dlsym(RTLD_NEXT, "fwrite");
  if (disk && f == disk) rec((uint64_t)ftello(f), (uint32_t)(s * n), b);
  return w(b, s, n, f);
}
int fflush(FILE *f) {
  static int (*fl)(FILE *);
  if (!fl) fl = dlsym(RTLD_NEXT, "fflush");
  if (disk && f == disk) { rec(0, 0, 0); fl(out); }
  return fl(f);
}
