/* host.c -- c4pc-host: the c4pc engine as a Linux program, with
 * libjs/cli.js's flags, so that one can stand in for the other in a test:
 *
 *   c4pc-host [-m MB] [-c cycles] [-s] [-d dir] [-w dir] [-i] [-hz MHz]
 *             [--fpu|--no-fpu] [--mmu|--no-mmu] [--net udp:LPORT:[HOST:]PPORT
 *             [--net-id N]] [--net lan:IFACE[=A.B.C.D/N[,GW[,DNS]]]
 *             [--net-id N] [--net-name NAME]] [--clock wall|cycles]
 *             program.c4r [args...]
 *
 * The machine's clock (TIME, and from it C4IX's date, uptime, naps and
 * timeouts): --clock wall is the host's real clock, its naps waited out
 * on it; --clock cycles is the cycle count at -hz MHz plus what was
 * napped, the same every run (cli.js's). With no --clock: cycles if -hz
 * or --events is given (a scripted run, the same every time), else
 * $C4PC_CLOCK's choice if it names one (the Makefile's is cycles, so the
 * tests' runs do not change), else wall. --net is always wall. Until
 * 2027-01 it was always cycles at 20 MHz: an engine going 160-400 M
 * instructions a second made the guest's clock run 8-20 times fast
 * (files dated days ahead, timeouts fired early).
 *
 * Piped stdin without -i is fed to the keyboard as it comes, with end of
 * input at its end (piped_in); what is there at the start goes in before
 * the boot, as cli.js feeds it all. -m is the machine's memory exactly
 * (engine.c machine_new). The PC's own front end is pc/pc.c.
 */
#define _GNU_SOURCE
#include "c4pc.h"
#include "version.h"
#include "font.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <dirent.h>
#include <sys/stat.h>
#include <sys/types.h>
#include <time.h>
#include <unistd.h>
#include <poll.h>
#include <termios.h>
#include <errno.h>
#include <pthread.h>
#include <limits.h>
#include <linux/futex.h>
#include <sys/syscall.h>
#include <signal.h>
#include <sys/socket.h>
#include <netinet/in.h>
#include <netdb.h>
#include <net/if.h>
#include <net/if_arp.h>
#include <sys/ioctl.h>
#include <linux/if_packet.h>
#include <linux/if_ether.h>
#include <linux/filter.h>
#include "snd.h"

/* ---- the parallel engine's CPUs (par.c): a thread each, and a futex ---- */
int plat_cpus(void) { long n = sysconf(_SC_NPROCESSORS_ONLN); return n > 0 ? (int)n : 1; }
struct thr { int k; void (*fn)(int); };
static void *thr_main(void *a) { struct thr t = *(struct thr *)a; free(a); t.fn(t.k); return 0; }
int plat_cpu_start(int k, void (*fn)(int)) {
  struct thr *t = malloc(sizeof *t);
  t->k = k; t->fn = fn;
  pthread_t th;
  if (pthread_create(&th, 0, thr_main, t)) { free(t); return 0; }
  pthread_detach(th);
  return 1;
}
void plat_wait(int k, volatile int *kick, int seen, int ms) {
  (void)k;
  struct timespec ts = { ms / 1000, (long)(ms % 1000) * 1000000 };
  syscall(SYS_futex, kick, FUTEX_WAIT_PRIVATE, seen, ms < 0 ? 0 : &ts, 0, 0);
}
void plat_kick(int k, volatile int *kick) {
  (void)k;
  __atomic_add_fetch(kick, 1, __ATOMIC_SEQ_CST);
  syscall(SYS_futex, kick, FUTEX_WAKE_PRIVATE, INT_MAX, 0, 0, 0);
}

i64 plat_now_ms(void) {
  struct timespec ts;
  clock_gettime(CLOCK_MONOTONIC, &ts);
  return (i64)ts.tv_sec * 1000 + ts.tv_nsec / 1000000;
}
double plat_now_us(void) {
  struct timespec ts;
  clock_gettime(CLOCK_MONOTONIC, &ts);
  return (double)ts.tv_sec * 1e6 + ts.tv_nsec / 1000.0;
}
/* C4PC_FRAMES=FILE: each frame the guest shows (gui.c's frame hook, a
 * present or a flip), the host's time in microseconds, a line each: the
 * games' frame times as the display has them */
static FILE *frames_log;
static void log_frame(gui *g) { (void)g; fprintf(frames_log, "%.0f\n", plat_now_us()); }
void plat_fatal(const char *msg) { fflush(stdout); fprintf(stderr, "%s\n", msg); exit(70); }

/* --vt FILE: the console's output also drawn on the PC's text screen
 * (pc/vterm.h), and that screen written to FILE at the end, as test-vt
 * reads it (src/tests/vt/README): its 25 rows, line drawing as Unicode's
 * box drawing in UTF-8, then the cursor, the modes and what it said back */
#include "pc/vterm.h"
static vterm *hvt;
static const char *vt_path;
/* --vt-live FILE: the same screen, written again (to FILE.new, then renamed
 * over FILE) whenever it has changed, at most every 50 ms of the host's time,
 * for a test to read while the machine runs (test-neatvi) */
static int vt_live, vt_dirty;
static i64 vt_last;
static char vt_said[256]; static int vt_saidn;
static void hvt_reply(void *ctx, const char *s, int n) {
  for (int k = 0; k < n; k++) {
    kbd_push((machine *)ctx, (u8)s[k]);
    if (vt_saidn < (int)sizeof vt_said - 1) vt_said[vt_saidn++] = s[k];
  }
}
/* the rest of CP437 as Unicode (UTF-8 drawn as CP437, B6 of plan-btop.md) */
static void vt_cp437_put(u8 ch, FILE *f) {
  static const char *lo = " ☺☻♥♦♣♠•◘○◙♂♀♪♫☼►◄↕‼¶§▬↨↑↓→←∟↔▲▼";
  static const char *hi = "ÇüéâäàåçêëèïîìÄÅÉæÆôöòûùÿÖÜ¢£¥₧ƒáíóúñÑªº¿⌐¬½¼¡«»░▒▓│┤╡╢╖╕╣║╗╝╜╛┐└┴┬├─┼╞╟╚╔╩╦╠═╬╧╨╤╥╙╘╒╓╫╪┘┌█▄▌▐▀αßΓπΣσµτΦΘΩδ∞φε∩≡±≥≤⌠⌡÷≈°∙·√ⁿ²■\u00a0";
  const char *s = ch < 32 ? lo : ch >= 128 ? hi : 0;
  int n = ch < 32 ? ch : ch - 128;
  if (!s) { fputc('?', f); return; }
  while (n > 0 && *s) { s++; while ((*s & 0xc0) == 0x80) s++; n--; }   /* the nth character */
  if (!*s) { fputc('?', f); return; }
  do fputc(*s++, f); while ((*s & 0xc0) == 0x80);
}

static void vt_dump(const char *path);
static void vt_dump_live(void) {
  char tmp[512];
  if (!vt_live || !vt_dirty || plat_now_ms() - vt_last < 50) return;
  snprintf(tmp, sizeof tmp, "%s.new", vt_path);
  vt_dump(tmp);
  rename(tmp, vt_path);
  vt_dirty = 0;
  vt_last = plat_now_ms();
}
static void vt_dump(const char *path) {
  /* CP437's glyphs vterm.h draws DEC's line drawing with */
  static const struct { u8 c; const char *u; } g[] = {
    { 0x04, "◆" }, { 0xb1, "▒" }, { 0xf8, "°" }, { 0xf1, "±" }, { 0xb0, "░" },
    { 0x0f, "☼" }, { 0xd9, "┘" }, { 0xbf, "┐" }, { 0xda, "┌" }, { 0xc0, "└" },
    { 0xc5, "┼" }, { 0xc4, "─" }, { 0xc3, "├" }, { 0xb4, "┤" }, { 0xc1, "┴" },
    { 0xc2, "┬" }, { 0xb3, "│" }, { 0xf3, "≤" }, { 0xf2, "≥" }, { 0xe3, "π" },
    { 0x9c, "£" }, { 0xfa, "·" } };
  FILE *f = fopen(path, "w");
  if (!f) { fprintf(stderr, "c4pc-host: cannot write %s\n", path); return; }
  for (int r = 0; r < VT_ROWS; r++) {
    int end = VT_COLS;
#define VT_BLANK(x) (((x) & 0xff) == ' ' || ((x) & 0xff) == VT_UL)
    while (end > 0 && VT_BLANK(hvt->cells[r * VT_COLS + end - 1])) end--;
    for (int c = 0; c < end; c++) {
      u8 ch = (u8)hvt->cells[r * VT_COLS + c];
      if (ch == VT_UL) ch = ' ';
      const char *u = 0;
      for (size_t k = 0; k < sizeof g / sizeof g[0]; k++) if (g[k].c == ch) u = g[k].u;
      if (u) fputs(u, f); else if (ch >= 32 && ch < 127) fputc(ch, f); else vt_cp437_put(ch, f);
    }
    fputc('\n', f);
  }
  fprintf(f, "-- cursor %d,%d\n", hvt->y + 1, hvt->x + 1);
  fprintf(f, "-- modes appcur=%d hidden=%d alt=%d autowrap=%d\n", hvt->appcur, hvt->hide, hvt->alt, !hvt->nowrap);
  /* blanks underlined: the row, the first and last column, the colour (SGR's 30s) */
  static const char ansi[9] = "04261537";
  for (int i = 0; i < VT_CELLS; i++) if ((hvt->cells[i] & 0xff) == VT_UL) {
    int j = i;
    while ((j + 1) % VT_COLS && hvt->cells[j + 1] == hvt->cells[i]) j++;
    fprintf(f, "-- underlined %d,%d-%d 3%c\n", i / VT_COLS + 1, i % VT_COLS + 1, j % VT_COLS + 1, ansi[(hvt->cells[i] >> 8) & 7]);
    i = j;
  }
  fputs("-- said ", f);
  for (int k = 0; k < vt_saidn; k++) if (vt_said[k] == 27) fputs("\\e", f); else fputc(vt_said[k], f);
  fputc('\n', f);
  fclose(f);
}

static u8 outbuf[4096]; static u32 outn;
static void flush_out(void) { if (outn) { fwrite(outbuf, 1, outn, stdout); fflush(stdout); outn = 0; } }
static void on_byte(machine *m, int b) {
  (void)m;
  if (hvt) { vt_put(hvt, b); vt_dirty = 1; }
  outbuf[outn++] = (u8)b;
  if (outn == sizeof outbuf || b == 10) flush_out();
}

static u8 *read_file(const char *path, u32 *len) {
  FILE *f = fopen(path, "rb");
  if (!f) return 0;
  fseek(f, 0, SEEK_END);
  long n = ftell(f);
  fseek(f, 0, SEEK_SET);
  u8 *b = malloc((size_t)n + 1);
  if (n && fread(b, 1, (size_t)n, f) != (size_t)n) { fclose(f); free(b); return 0; }
  fclose(f);
  *len = (u32)n;
  return b;
}

/* every file under dir, by its '/'-joined relative path (cli.js loadDisk) */
static void load_dir(drive *d, const char *dir, const char *rel) {
  char base[4096];
  snprintf(base, sizeof base, "%s%s%s", dir, rel[0] ? "/" : "", rel);
  DIR *dp = opendir(base);
  if (!dp) return;
  struct dirent *e;
  while ((e = readdir(dp))) {
    if (!strcmp(e->d_name, ".") || !strcmp(e->d_name, "..")) continue;
    char p[4096], key[4096];
    /* a path too long for the system (PATH_MAX) is left out, as stat would */
    if (snprintf(p, sizeof p, "%s/%s", base, e->d_name) >= (int)sizeof p) continue;
    snprintf(key, sizeof key, "%s%s%s", rel, rel[0] ? "/" : "", e->d_name);
    struct stat st;
    if (stat(p, &st)) continue;
    if (S_ISDIR(st.st_mode)) load_dir(d, dir, key);
    else {
      u32 n; u8 *b = read_file(p, &n);
      if (b) drive_put(d, key, blob_static(b, n));
    }
  }
  closedir(dp);
}

static void mkdirs(const char *path) {
  char t[4096];
  snprintf(t, sizeof t, "%s", path);
  for (char *s = t + 1; *s; s++) if (*s == '/') { *s = 0; mkdir(t, 0777); *s = '/'; }
}
static void dir_sink(drive *d, const char *name, blob *b) {
  char p[4096];
  snprintf(p, sizeof p, "%s/%s", (char *)d->ctx, name);
  mkdirs(p);
  FILE *f = fopen(p, "wb");
  if (f) { fwrite(b->bytes, 1, b->len, f); fclose(f); }
}
static void dir_remove(drive *d, const char *name) {
  char p[4096];
  snprintf(p, sizeof p, "%s/%s", (char *)d->ctx, name);
  unlink(p);
}


i32 plat_clock_secs(void) {
  time_t t = time(0);
  struct tm tm;
  localtime_r(&t, &tm);
  return tm.tm_hour * 3600 + tm.tm_min * 60 + tm.tm_sec;
}
/* the date, and random numbers: the host's own (WORLD_BASE, dev.c) */
static long long date_given = -1;   /* --date S: 0 none, else S at the start (test-tls) */
static time_t date_start;
u32 plat_wall(u32 *ms) {
  struct timespec ts;
  if (date_given == 0 || clock_gettime(CLOCK_REALTIME, &ts) || ts.tv_sec <= 0) { *ms = 0; return 0; }
  if (date_given > 0) ts.tv_sec = (time_t)date_given + (ts.tv_sec - date_start);
  *ms = (u32)(ts.tv_nsec / 1000000);
  return (u32)ts.tv_sec;
}
static int weak_random;   /* --weak-random: as if there were no getrandom */
static int no_random;     /* --no-random: no source at all (WCAPS says none) */
/* Long mode (C4I_LM) as the machine's word says, not the host's
 * processor: c4pc-host prints the "info" word libjs does, and
 * c4pc-host64w the one c4pcw64.elf does on a PC, which has long mode
 * (test-c4pc compares them); only a PC's installer asks whether an x86-64
 * entry can run. */
int plat_longmode(void) {
#ifdef C4PC_W64
  return 1;
#else
  return 0;
#endif
}
int plat_random(u32 *v) {
  if (no_random) { *v = 0; return 0; }
  if (!weak_random && syscall(SYS_getrandom, v, sizeof *v, 0) == (long)sizeof *v) return 2;
  /* no getrandom: the clocks' low bits, mixed (weak) */
  static u32 x = 0x9e3779b9u;
  struct timespec ts;
  clock_gettime(CLOCK_MONOTONIC, &ts);
  x ^= (u32)ts.tv_nsec + ((u32)ts.tv_sec << 7); x ^= x << 13; x ^= x >> 17; x ^= x << 5;
  *v = x;
  return 1;
}

/* ---- the display, for tests: a PNG of what it shows, and events on cue ---- */
static u32 crc_tab[256];
static u32 png_crc(u32 c, const u8 *b, size_t n) {
  if (!crc_tab[1]) for (u32 i = 0; i < 256; i++) { u32 v = i; for (int k = 0; k < 8; k++) v = v & 1 ? 0xEDB88320u ^ (v >> 1) : v >> 1; crc_tab[i] = v; }
  c = ~c;
  for (size_t i = 0; i < n; i++) c = crc_tab[(c ^ b[i]) & 255] ^ (c >> 8);
  return ~c;
}
static void be32(u8 *p, u32 v) { p[0] = v >> 24; p[1] = v >> 16; p[2] = v >> 8; p[3] = v; }
static void chunk(FILE *f, const char *t, const u8 *d, u32 n) {
  u8 h[8]; be32(h, n); memcpy(h + 4, t, 4);
  fwrite(h, 1, 8, f); if (n) fwrite(d, 1, n, f);
  u32 c = png_crc(0, (const u8 *)t, 4); c = png_crc(c, d, n);
  u8 cb[4]; be32(cb, c); fwrite(cb, 1, 4, f);
}
/* stored (uncompressed) deflate: a PNG anything reads, made with no zlib */
static void write_png(const char *path, const u32 *px, int w, int h) {
  FILE *f = fopen(path, "wb");
  if (!f) { fprintf(stderr, "c4pc: cannot write %s\n", path); return; }
  fwrite("\x89PNG\r\n\x1a\n", 1, 8, f);
  u8 ih[13]; be32(ih, (u32)w); be32(ih + 4, (u32)h); ih[8] = 8; ih[9] = 2; ih[10] = ih[11] = ih[12] = 0;
  chunk(f, "IHDR", ih, 13);
  size_t raw_n = (size_t)h * (1 + (size_t)w * 3);
  u8 *raw = malloc(raw_n);
  for (int y = 0; y < h; y++) {
    u8 *r = raw + (size_t)y * (1 + (size_t)w * 3); *r++ = 0;
    for (int x = 0; x < w; x++) { u32 v = px[(size_t)y * w + x]; *r++ = v >> 16; *r++ = v >> 8; *r++ = v; }
  }
  size_t nblk = (raw_n + 65534) / 65535, zn = 2 + raw_n + nblk * 5 + 4;
  u8 *z = malloc(zn), *q = z;
  *q++ = 0x78; *q++ = 0x01;
  u32 a = 1, b = 0;
  for (size_t i = 0; i < raw_n; i++) { a = (a + raw[i]) % 65521; b = (b + a) % 65521; }
  for (size_t off = 0; off < raw_n; off += 65535) {
    size_t n = raw_n - off < 65535 ? raw_n - off : 65535;
    *q++ = off + n >= raw_n; *q++ = n & 255; *q++ = n >> 8; *q++ = ~n & 255; *q++ = (~n >> 8) & 255;
    memcpy(q, raw + off, n); q += n;
  }
  be32(q, b << 16 | a); q += 4;
  chunk(f, "IDAT", z, (u32)(q - z));
  chunk(f, "IEND", 0, 0);
  fclose(f);
  free(raw); free(z);
}

/* --events FILE: a line each, "MS what ...", MS the machine's own
 * milliseconds (machine_sim_ms), so a run is the same every time:
 *   move X Y | down X Y B | up X Y B | click X Y | key CODE CHAR MODS |
 *   keydown CODE CHAR MODS | keyup CODE CHAR MODS (a key held: Alt+Tab) |
 *   type TEXT | shot FILE.png | quit |
 *   stats: the display's counts so far, a line on stderr ("c4pc: at MS
 *   ms: screen S, N presents, N flips, N commands, N switches") |
 *   packet DX DY BUTTONS: a PS/2 packet's worth, motion and buttons at
 *   once (pc/screen.c mouse_poll), BUTTONS a mask |
 *   mouse: wait until a ring on the display has asked for the mouse's
 *   moves (the desktop up, however long the boot took), and put off what
 *   follows by as long as that wait |
 *   wait TEXT: wait until the display draws a string with TEXT in it,
 *   since the last event that acted (a click, a key...), and put off what
 *   follows by as long as that wait; after 60 s a line on stderr and on |
 *   clicktext TEXT: click the string the display drew last as TEXT
 *   (the whole string), wherever that is: a test needs no
 *   coordinates, and none of a machine's own speed (--net runs on the
 *   wall clock) */
typedef struct { i64 ms; char what[16]; int a, b, c; char s[256]; } gev;
static gev *gevs; static int ngev, gev_at;
static void load_events(const char *path) {
  FILE *f = fopen(path, "r");
  if (!f) { fprintf(stderr, "c4pc: cannot read %s\n", path); exit(1); }
  char line[512];
  while (fgets(line, sizeof line, f)) {
    gev e; memset(&e, 0, sizeof e);
    long long ms; int off = 0;
    if (line[0] == '#' || sscanf(line, "%lld %15s %n", &ms, e.what, &off) < 2) continue;
    e.ms = ms;
    char *rest = line + off; rest[strcspn(rest, "\n")] = 0;
    sscanf(rest, "%d %d %d", &e.a, &e.b, &e.c);
    snprintf(e.s, sizeof e.s, "%s", rest);
    gevs = realloc(gevs, sizeof *gevs * (ngev + 1)); gevs[ngev++] = e;
  }
  fclose(f);
}
/* a character as the page's keydown gives it: the DOM's keyCode, the character */
/* . , - / as a browser's keydown has them (190 188 189 191): their ASCII
 * codes are the DOM's Delete, PrintScreen, Insert and Help, and grin's
 * fields took a typed '.' for Delete */
static void type_char(gui *g, int c) {
  int code = c >= 'a' && c <= 'z' ? c - 32 : c == '\n' ? 13 : c == '\b' ? 8 :
             c == '.' ? 190 : c == ',' ? 188 : c == '-' ? 189 : c == '/' ? 191 : c;
  if (c >= 'A' && c <= 'Z') { gui_key(g, 1, 16, 0, 1); gui_key(g, 1, c, c, 1); gui_key(g, 0, c, c, 1); gui_key(g, 0, 16, 0, 0); return; }
  gui_key(g, 1, code, c == '\n' ? 10 : c, 0); gui_key(g, 0, code, c == '\n' ? 10 : c, 0);
}
/* the strings drawn, for wait and clicktext: each distinct one's latest
 * place, and the count of strings drawn before it last was (seq); when the
 * table is full, the one drawn longest ago gives way */
enum { DRAWN = 2048, WAIT_MS = 60000 };
static struct { int x, y; long seq; char s[64]; } drawn[DRAWN];
static int ndistinct;
static long ndrawn, act_seq;
static FILE *texts;
static const char *wait_for; static int wait_seen;
static void text_hook(int x, int y, const char *s, int n) {
  if (texts) fprintf(texts, "%d %d %.*s\n", x, y, n, s);
  char t[64]; int c = n < 63 ? n : 63, k, old = 0;
  memcpy(t, s, c); t[c] = 0;
  for (k = 0; k < ndistinct && strcmp(drawn[k].s, t); k++) if (drawn[k].seq < drawn[old].seq) old = k;
  if (k == ndistinct) { if (ndistinct < DRAWN) ndistinct++; else k = old; memcpy(drawn[k].s, t, c + 1); }
  drawn[k].x = x; drawn[k].y = y; drawn[k].seq = ndrawn++;
  if (wait_for && strstr(t, wait_for)) wait_seen = 1;
}
/* drawn since the last action: 1 */
static int drawn_since(const char *t) {
  for (int k = 0; k < ndistinct; k++) if (drawn[k].seq >= act_seq && strstr(drawn[k].s, t)) return 1;
  return 0;
}
/* the events due by now; 1 at quit */
static int run_events(machine *m) {
  i64 now = machine_sim_ms(m);
  while (gev_at < ngev && gevs[gev_at].ms <= now) {
    gev *e = &gevs[gev_at++];
    gui *g = m->gui;
    if (!strcmp(e->what, "mouse")) {
      if (!gui_wants_mouse(g)) { gev_at--; return 0; }
      for (int k = gev_at; k < ngev; k++) gevs[k].ms += now - e->ms;
    }
    else if (!strcmp(e->what, "wait")) {
      if (wait_for != e->s) { wait_for = e->s; wait_seen = drawn_since(e->s); }
      if (!wait_seen && now - e->ms < WAIT_MS) { gev_at--; return 0; }
      if (!wait_seen) fprintf(stderr, "c4pc: at %lld ms: waited %d s for \"%s\", not drawn\n", (long long)now, WAIT_MS / 1000, e->s);
      wait_for = 0;
      for (int k = gev_at; k < ngev; k++) gevs[k].ms += now - e->ms;
      continue;
    }
    else if (!strcmp(e->what, "clicktext")) {
      int k = 0;
      while (k < ndistinct && strcmp(drawn[k].s, e->s)) k++;
      if (k == ndistinct) fprintf(stderr, "c4pc: at %lld ms: no \"%s\" drawn to click\n", (long long)now, e->s);
      else { gui_mouse_at(g, drawn[k].x + 6, drawn[k].y + 5, 0); gui_mouse(g, 0, 0, 1, 0); gui_mouse(g, 0, 0, 0, 0); }
    }
    else if (!strcmp(e->what, "move")) gui_mouse_at(g, e->a, e->b, 0);
    else if (!strcmp(e->what, "down")) { gui_mouse_at(g, e->a, e->b, 0); gui_mouse(g, 0, 0, 1 << e->c, 0); }
    else if (!strcmp(e->what, "up")) { gui_mouse_at(g, e->a, e->b, 1 << e->c); gui_mouse(g, 0, 0, 0, 0); }
    else if (!strcmp(e->what, "click")) { gui_mouse_at(g, e->a, e->b, 0); gui_mouse(g, 0, 0, 1, 0); gui_mouse(g, 0, 0, 0, 0); }
    else if (!strcmp(e->what, "packet")) gui_mouse(g, e->a * 256, e->b * 256, e->c, 0);
    else if (!strcmp(e->what, "key")) { gui_key(g, 1, e->a, e->b, e->c); gui_key(g, 0, e->a, e->b, e->c); }
    else if (!strcmp(e->what, "keydown")) gui_key(g, 1, e->a, e->b, e->c);
    else if (!strcmp(e->what, "keyup")) gui_key(g, 0, e->a, e->b, e->c);
    else if (!strcmp(e->what, "stats")) {
      u32 c, p, ev, fl; gui_stats(g, &c, &p, &ev, &fl);
      fprintf(stderr, "c4pc: at %lld ms: screen %d, %u presents, %u flips, %u commands, %u switches\n",
              (long long)now, gui_screen(g), p, fl, c, gui_switches(g));
    }
    else if (!strcmp(e->what, "type")) { for (char *p = e->s; *p; p++) type_char(g, *p == '|' ? '\n' : *p); }
    else if (!strcmp(e->what, "shot")) { int w, h; u32 *px = gui_front(g, &w, &h); write_png(e->s, px, w, h); fprintf(stderr, "c4pc: %s at %lld ms\n", e->s, (long long)now); }
    else if (!strcmp(e->what, "quit")) return 1;
    if (strcmp(e->what, "shot") && strcmp(e->what, "stats")) act_seq = ndrawn;   /* it acted */
  }
  return 0;
}

/* --texts FILE: the strings the display draws, a line each: x y string
 * (text_hook, above) */

static void usage(void) {
  fprintf(stderr, "usage: c4pc-host --version\n       c4pc-host [-m MB] [-c cycles] [-s] [-d dir] [-w dir] [-i] [-hz MHz] [--clock wall|cycles] [--no-fpu] [--mmu [--swap MB] [--all-memory] [--dma-transit N]] [--cpus N [-q N] [--parallel]] [--cdrom FILE.iso] [--disk FILE.img] [--tar FILE.tar] [--no-accel] [--no-osaccel] [--debug PORT [--debug-wait]] [--wav FILE] [--gui WxH [--events FILE] [--shot FILE.png] [--texts FILE] [--fonts DIR|FILE.tar|none]] [--c4m] [--as-libjs] [--net udp:LPORT:[HOST:]PPORT [--net-id N]] [--net lan:IFACE[=A.B.C.D/N[,GW[,DNS]]] [--net-id N] [--net-name NAME]] [--vt FILE | --vt-live FILE] program.c4r [args...]\n");
  exit(1);
}

/* --cdrom FILE: an ISO image as a CD drive (cdrom.c), its sectors read
 * from the file as they are wanted */
static int iso_rd(void *ctx, u32 lba, u32 n, u8 *buf) {
  FILE *f = ctx;
  if (fseeko(f, (off_t)lba * 2048, SEEK_SET)) return -1;
  size_t got = fread(buf, 2048, n, f);
  if (got < n) memset(buf + got * 2048, 0, (size_t)(n - got) * 2048);
  return 0;
}

/* --disk FILE: a disk image as a block device (dev.c BLK_*), read and
 * written in place */
static int img_rw(blkdev *b, int write, u32 lba, u32 n, u8 *buf) {
  FILE *f = b->ctx;
  if (fseeko(f, (off_t)lba * 512, SEEK_SET)) return -1;
  if (write) return fwrite(buf, 512, n, f) == n ? 0 : -1;
  size_t got = fread(buf, 512, n, f);
  if (got < n) memset(buf + got * 512, 0, (size_t)(n - got) * 512);
  return 0;
}
/* written out of this program, and onto the host's disk: a machine's flush
 * says that it is there if the power goes (the Pi's root.img) */
static int img_flush(blkdev *b) {
  FILE *f = (FILE *)b->ctx;
  if (b->flags & 1) return 0;
  return fflush(f) || fdatasync(fileno(f)) ? -1 : 0;
}

/* --net udp:LPORT:[HOST:]PPORT (docs/c4pc-network.md, N2): a network card,
 * on a switch of its own whose uplink is a UDP socket -- each frame a
 * datagram from LPORT to HOST:PPORT (HOST 127.0.0.1 if not given), and
 * what comes to LPORT a frame in. Two c4pc-hosts, or one and cli.js,
 * pointed at each other are machines on one cable. --net-id N: its id
 * there, its MAC 52:54:00:c4:00:N and address 10.4.0.N+1 (1, 10.4.0.2, if
 * not given). The machine runs on the real clock then (TIME, as pc.c's
 * paced machine), its naps waited out on the socket, so that its timers
 * and its peer's agree. */
static int net_fd = -1;
static struct sockaddr_in net_peer;
static void udp_out(const u8 *f, u32 len) {
  if (sendto(net_fd, f, len, 0, (struct sockaddr *)&net_peer, sizeof net_peer) < 0) { /* dropped, as a cable would */ }
}
static void udp_drain(void) {
  u8 b[1600];
  ssize_t n;
  while (net_fd >= 0 && (n = recv(net_fd, b, sizeof b, MSG_DONTWAIT)) > 0) net_inject(b, (u32)n);
}
static int udp_open(const char *spec) {
  char host[256] = "127.0.0.1";
  int lport, pport;
  if (strncmp(spec, "udp:", 4)) return -1;
  const char *p = spec + 4;
  lport = atoi(p);
  if (!(p = strchr(p, ':'))) return -1;
  p++;
  const char *c = strrchr(p, ':');
  if (c) {
    size_t l = (size_t)(c - p);
    if (l >= sizeof host) return -1;
    memcpy(host, p, l); host[l] = 0;
    pport = atoi(c + 1);
  } else pport = atoi(p);
  if (lport <= 0 || lport > 65535 || pport <= 0 || pport > 65535) return -1;
  struct addrinfo hints, *res;
  memset(&hints, 0, sizeof hints);
  hints.ai_family = AF_INET; hints.ai_socktype = SOCK_DGRAM;
  if (getaddrinfo(host, 0, &hints, &res) || !res) return -1;
  memcpy(&net_peer, res->ai_addr, sizeof net_peer);
  net_peer.sin_port = htons((u16)pport);
  freeaddrinfo(res);
  struct sockaddr_in me;
  memset(&me, 0, sizeof me);
  me.sin_family = AF_INET; me.sin_port = htons((u16)lport); me.sin_addr.s_addr = htonl(INADDR_ANY);
  if ((net_fd = socket(AF_INET, SOCK_DGRAM, 0)) < 0 || bind(net_fd, (struct sockaddr *)&me, sizeof me)) return -1;
  net_uplink_fn = udp_out;
  return 0;
}

/* --net lan:IFACE[=A.B.C.D/N[,GW[,DNS]]] (docs/c4ix-pi.md): the card
 * bridged onto the host's own Ethernet IFACE, as the PC's card is in
 * bridged mode (docs/c4pc-network.md, vm net NAME bridge). A raw socket
 * (AF_PACKET, which needs CAP_NET_RAW) is net.c's PC card, and IFACE is
 * in promiscuous mode while the machine is on the LAN. The machine is a
 * station of the LAN's own: its MAC 06: with IFACE's bytes 2-5 and its
 * --net-id, its address the LAN's DHCP server's lease (dhcp.c, asked
 * under --net-name, "c4ix" if not given), or the one given. A BPF filter
 * lets in only broadcasts and frames for 06:..., so the LAN's other
 * traffic never wakes the engine. The router (nat.c) stays off. The host
 * itself cannot reach the machine: what a raw socket sends never comes
 * back up the host's own IP stack. */
static int net_lan, lan_ifx;
static u8 lan_mac[6];
static unsigned long long lan_big;      /* frames in larger than a frame (GRO's), dropped */
static void lan_out(const u8 *f, u32 len) {
  u8 b[60];
  if (len < 60) { memcpy(b, f, len); memset(b + len, 0, 60 - len); f = b; len = 60; }
  if (send(net_fd, f, len, MSG_DONTWAIT) < 0) { /* dropped, as a busy wire would */ }
}
static void lan_promisc(int on) {
  static int now;
  struct packet_mreq mr;
  if (on == now) return;
  memset(&mr, 0, sizeof mr);
  mr.mr_ifindex = lan_ifx; mr.mr_type = PACKET_MR_PROMISC;
  if (!setsockopt(net_fd, SOL_PACKET, on ? PACKET_ADD_MEMBERSHIP : PACKET_DROP_MEMBERSHIP, &mr, sizeof mr)) now = on;
}
/* what has come, onto the LAN (net_lan_in: DHCP's answers to dhcp.c), and
 * the leases' timers. net.c calls it as the machine reads its card's
 * STATUS (each ms) or sends, and the loop below between runs */
static int lan_take(void) {
  static u8 b[1 << 16];
  struct sockaddr_ll from;
  socklen_t fl;
  ssize_t r;
  int n = 0;
  while (net_fd >= 0) {
    fl = sizeof from;
    r = recvfrom(net_fd, b, sizeof b, MSG_DONTWAIT, (struct sockaddr *)&from, &fl);
    if (r <= 0) break;
    if (from.sll_pkttype == PACKET_OUTGOING) continue;   /* our own, and the host's */
    if (r > 1514) {
      if (!lan_big++) fprintf(stderr, "c4pc-host: --net lan: a %d-byte frame in, dropped: turn off the card's receive offload (ethtool -K IFACE gro off)\n", (int)r);
      continue;
    }
    net_lan_in(b, (u32)r);
    n++;
  }
  dhcp_tick(plat_now_ms());
  return n;
}
static int lan_info(char *s, int max) {
  return snprintf(s, (size_t)max, "\ncard raw socket %02x:%02x:%02x:%02x:%02x:%02x%s",
                  lan_mac[0], lan_mac[1], lan_mac[2], lan_mac[3], lan_mac[4], lan_mac[5],
                  lan_big ? " (oversized frames dropped)" : "");
}
/* A.B.C.D, ended by the string's end or a comma */
static int ip4(const char *s, u32 *v) {
  unsigned a, b, c, d;
  char t = 0;
  int n = sscanf(s, "%u.%u.%u.%u%c", &a, &b, &c, &d, &t);
  if ((n != 4 && !(n == 5 && t == ',')) || a > 255 || b > 255 || c > 255 || d > 255) return -1;
  *v = a << 24 | b << 16 | c << 8 | d;
  return 0;
}
static void lan_dhcp_log(const char *s) { fputs(s, stderr); }
static int lan_open(const char *spec, u32 *ip, int *bits, u32 *gw, u32 *dns) {
  char ifn[IF_NAMESIZE], a[64];
  const char *p = spec + 4, *e = strchr(p, '=');
  size_t l = e ? (size_t)(e - p) : strlen(p);
  *ip = *gw = *dns = 0; *bits = 24;
  if (!l || l >= sizeof ifn) { fprintf(stderr, "c4pc-host: --net %s: no interface named\n", spec); return -1; }
  memcpy(ifn, p, l); ifn[l] = 0;
  if (e) {
    /* A.B.C.D/N,GW,DNS: the address given, not leased */
    const char *q = e + 1, *c1 = strchr(q, ','), *c2 = c1 ? strchr(c1 + 1, ',') : 0, *sl = strchr(q, '/');
    size_t al = c1 ? (size_t)(c1 - q) : strlen(q);
    if (sl && sl < q + al) { *bits = atoi(sl + 1); al = (size_t)(sl - q); }
    if (al >= sizeof a) al = sizeof a - 1;
    memcpy(a, q, al); a[al] = 0;
    if (ip4(a, ip) || *bits < 8 || *bits > 30 || (c1 && ip4(c1 + 1, gw)) || (c2 && ip4(c2 + 1, dns))) {
      fprintf(stderr, "c4pc-host: --net %s: not lan:IFACE=A.B.C.D/N[,GW[,DNS]]\n", spec);
      return -1;
    }
  }
  if (!(lan_ifx = (int)if_nametoindex(ifn))) { fprintf(stderr, "c4pc-host: --net %s: no interface %s\n", spec, ifn); return -1; }
  if ((net_fd = socket(AF_PACKET, SOCK_RAW, htons(ETH_P_ALL))) < 0) {
    fprintf(stderr, "c4pc-host: --net %s: no raw socket (%s): it needs CAP_NET_RAW, as setcap cap_net_raw+ep or a systemd unit's AmbientCapabilities give (docs/c4ix-pi.md)\n", spec, strerror(errno));
    return -1;
  }
  struct ifreq ifr;
  memset(&ifr, 0, sizeof ifr);
  memcpy(ifr.ifr_name, ifn, l + 1);
  if (ioctl(net_fd, SIOCGIFHWADDR, &ifr) < 0 || ifr.ifr_hwaddr.sa_family != ARPHRD_ETHER) {
    fprintf(stderr, "c4pc-host: --net %s: %s is not an Ethernet card\n", spec, ifn);
    return -1;
  }
  memcpy(lan_mac, ifr.ifr_hwaddr.sa_data, 6);
  /* broadcasts (ff:ff:ff:ff:ff:ff) and 06:MAC[2..5]:*, the bridged machines' */
  struct sock_filter bpf[] = {
    BPF_STMT(BPF_LD | BPF_W | BPF_ABS, 0),
    BPF_JUMP(BPF_JMP | BPF_JEQ | BPF_K, 0xffffffffu, 0, 2),
    BPF_STMT(BPF_LD | BPF_H | BPF_ABS, 4),
    BPF_JUMP(BPF_JMP | BPF_JEQ | BPF_K, 0xffff, 3, 4),
    BPF_JUMP(BPF_JMP | BPF_JEQ | BPF_K, 0x06u << 24 | (u32)lan_mac[2] << 16 | (u32)lan_mac[3] << 8 | lan_mac[4], 0, 3),
    BPF_STMT(BPF_LD | BPF_B | BPF_ABS, 4),
    BPF_JUMP(BPF_JMP | BPF_JEQ | BPF_K, lan_mac[5], 0, 1),
    BPF_STMT(BPF_RET | BPF_K, 0xffff),
    BPF_STMT(BPF_RET | BPF_K, 0),
  };
  struct sock_fprog prog = { (unsigned short)(sizeof bpf / sizeof bpf[0]), bpf };
  struct sockaddr_ll me;
  memset(&me, 0, sizeof me);
  me.sll_family = AF_PACKET; me.sll_protocol = htons(ETH_P_ALL); me.sll_ifindex = lan_ifx;
  int rb = 1 << 20;
  if (setsockopt(net_fd, SOL_SOCKET, SO_ATTACH_FILTER, &prog, sizeof prog) ||
      bind(net_fd, (struct sockaddr *)&me, sizeof me)) {
    fprintf(stderr, "c4pc-host: --net %s: %s\n", spec, strerror(errno));
    return -1;
  }
  setsockopt(net_fd, SOL_SOCKET, SO_RCVBUF, &rb, sizeof rb);
  { u8 b[1600]; while (recv(net_fd, b, sizeof b, MSG_DONTWAIT) > 0) ; }   /* what came before the filter */
  net_lan = 1;
  net_card_mac = lan_mac;
  net_card_fn = lan_out;
  net_promisc_fn = lan_promisc;
  net_card_poll_fn = lan_take;
  net_card_info_fn = lan_info;
  dhcp_out_fn = net_lan_from_router;
  dhcp_changed_fn = net_dhcp_changed;
  dhcp_log_fn = lan_dhcp_log;
  return 0;
}
/* the card's: what has come in, between the machine's runs */
static void net_drain(void) {
  if (net_lan) lan_take();
  else udp_drain();
}

/* SIGTERM: the machine's power button, SIGTERM to the program (C4IX shuts
 * down, sched.c); a second, or a program that takes none, ends it here */
static volatile sig_atomic_t host_terms;
static void on_term(int s) { (void)s; host_terms++; }

/* --debug PORT: the debugger's server (dbg.c) on 127.0.0.1:PORT, one
 * client at a time (tools/c4dbg.mjs); 0 any free port, said on stderr */
static dbgst *dsrv;
static int dbg_lfd = -1, dbg_cfd = -1;
static void dbg_send(void *ctx, const char *s, u32 n) {
  (void)ctx;
  while (dbg_cfd >= 0 && n) {
    ssize_t k = send(dbg_cfd, s, n, MSG_NOSIGNAL);
    if (k < 0) { if (errno == EINTR || errno == EAGAIN) { struct pollfd pf = { dbg_cfd, POLLOUT, 0 }; poll(&pf, 1, 100); continue; } break; }
    s += k; n -= (u32)k;
  }
}
static int dbg_listen(int port) {
  int fd = socket(AF_INET, SOCK_STREAM, 0), one = 1;
  if (fd < 0) return -1;
  setsockopt(fd, SOL_SOCKET, SO_REUSEADDR, &one, sizeof one);
  struct sockaddr_in a = { 0 };
  a.sin_family = AF_INET; a.sin_port = htons((uint16_t)port); a.sin_addr.s_addr = htonl(0x7f000001);
  if (bind(fd, (struct sockaddr *)&a, sizeof a) || listen(fd, 1)) { close(fd); return -1; }
  socklen_t al = sizeof a;
  getsockname(fd, (struct sockaddr *)&a, &al);
  fprintf(stderr, "c4pc: debugger on 127.0.0.1:%d\n", ntohs(a.sin_port));
  return fd;
}
/* what the client sent, and a client coming or going: waiting up to ms */
static void dbg_poll(int ms) {
  struct pollfd pf[2] = { { dbg_lfd, POLLIN, 0 }, { dbg_cfd, POLLIN, 0 } };
  if (poll(pf, dbg_cfd >= 0 ? 2 : 1, ms) <= 0) return;
  if (pf[0].revents & POLLIN) {
    int c = accept(dbg_lfd, 0, 0);
    if (c >= 0 && dbg_cfd >= 0) close(c);
    else if (c >= 0) { int one = 1; setsockopt(c, IPPROTO_TCP, 1 /* TCP_NODELAY */, &one, sizeof one); dbg_cfd = c; dbg_client_new(dsrv); }
  }
  if (dbg_cfd >= 0 && (pf[1].revents & (POLLIN | POLLHUP | POLLERR))) {
    u8 b[4096];
    ssize_t n = recv(dbg_cfd, b, sizeof b, 0);
    if (n > 0) dbg_feed(dsrv, b, (u32)n);
    else if (n == 0 || (errno != EINTR && errno != EAGAIN)) { close(dbg_cfd); dbg_cfd = -1; dbg_client_gone(dsrv); }
  }
}

/* stdin that is no terminal, without -i: into the keyboard as it comes,
 * byte for byte (no echo; a Ctrl-C or Ctrl-D byte like any other), its
 * end the keyboard's end of input. What is there at the start goes in
 * before the boot, so a file or a pipe already written gives the machine
 * what it always did, all of it with end of input (as cli.js); a pipe
 * still being written reaches the machine as it is written. Until
 * 2026-12-18 all of stdin was read before the boot, so a sleep between
 * commands only put the boot off, and the commands then ran back to back.
 * At most `most` bytes a call, so a writer that never stops (yes |) does
 * not keep the machine from running; wait_ms: how long to wait for the
 * first byte */
static int piped;                 /* stdin is that, and not at its end yet */
static void piped_in(machine *m, int wait_ms, long most) {
  static u8 b[65536];
  while (piped && most > 0) {
    struct pollfd pf = { 0, POLLIN, 0 };
    if (poll(&pf, 1, wait_ms) <= 0) return;   /* nothing yet, or a signal */
    wait_ms = 0;
    ssize_t n = pf.revents & POLLNVAL ? 0 : read(0, b, sizeof b);
    if (n < 0 && (errno == EINTR || errno == EAGAIN)) return;
    if (n <= 0) { piped = 0; m->rx_eof = 1; return; }
    for (ssize_t k = 0; k < n; k++) kbd_push(m, b[k]);
    most -= n;
  }
}

/* -i: what is waiting on stdin, into the keyboard as a terminal would give
 * it (echoed, Backspace taken back, Enter as LF), unless a program has the
 * raw keyboard open; Ctrl-C the program's SIGINT, as on a PC (pc/pc.c),
 * and Ctrl-D the end of input -- but a key like any other while the
 * keyboard is raw: the shell's line editor (sh.c's ed_line) takes it as
 * the end of input on an empty line and a Delete on any other */
static void keys_in(machine *m) {
  u8 b[256]; ssize_t n = read(0, b, sizeof b);
  if (n <= 0) m->rx_eof = 1;
  for (ssize_t k = 0; k < n; k++) {
    int c = b[k];
    if (c == 4 && m->raw_kbd <= 0) { m->rx_eof = 1; continue; }
    if (c == 3) { if (m->sigh[2]) m->pending_signal = 2; continue; }
    if (m->raw_kbd > 0) { kbd_push(m, c); continue; }
    if (c == 127 || c == 8) {
      if (m->rx_tail > m->rx_head && m->rx[m->rx_tail - 1] != 10) { m->rx_tail--; fputs("\b \b", stdout); fflush(stdout); }
      continue;
    }
    if (c == 13) c = 10;
    kbd_push(m, c);
    putchar(c); fflush(stdout);
  }
}

/* the display's faces (font.c; plan-fonts): every .c4f of a folder, by
 * name, or of a tar (c4fonts.tar, as a PC's boot module); kept, as font.c
 * reads them where they lie. Their number, or -1 when PATH is neither */
static int c4f_cmp(const void *a, const void *b) { return strcmp(*(char *const *)a, *(char *const *)b); }
static u8 *slurp_file(const char *path, long *n) {
  FILE *f = fopen(path, "rb");
  if (!f) return 0;
  fseek(f, 0, SEEK_END); *n = ftell(f); fseek(f, 0, SEEK_SET);
  u8 *b = *n > 0 ? malloc(*n) : 0;
  if (b && fread(b, 1, *n, f) != (size_t)*n) { free(b); b = 0; }
  fclose(f);
  return b;
}
static int load_fonts(const char *path) {
  struct stat st;
  if (stat(path, &st)) return -1;
  long n;
  if (!S_ISDIR(st.st_mode)) {
    u8 *b = slurp_file(path, &n);
    return b ? font_add_tar(b, (u32)n) : -1;
  }
  DIR *d = opendir(path);
  if (!d) return -1;
  char *names[FONT_MAX]; int nn = 0, k = 0;
  struct dirent *e;
  while ((e = readdir(d)) && nn < FONT_MAX) {
    size_t l = strlen(e->d_name);
    if (l > 4 && !strcmp(e->d_name + l - 4, ".c4f")) names[nn++] = strdup(e->d_name);
  }
  closedir(d);
  qsort(names, nn, sizeof *names, c4f_cmp);
  for (int i = 0; i < nn; i++) {
    char p[4096];
    snprintf(p, sizeof p, "%s/%s", path, names[i]);
    u8 *b = slurp_file(p, &n);
    if (b) k += font_add(b, (u32)n);
    free(names[i]);
  }
  return k;
}

int main(int argc, char **argv) {
  u32 mb = 32; int swapmb = -1; double maxc = -1, mhz = 20; int cpus = 0, quantum = 0, parallel = 0, stats = 0, inter = 0, nofpu = 0, mmu_on = 0, noaccel = 0, noosaccel = 0, gw = 0, gh = 0, c4m_info = 0, dbg_port = -1, dbg_wait = 0;
  const char *shot = 0, *wav = 0, *fonts = 0;
  int modes = 0;
  int clock_sel = -1, hz_given = 0, events_given = 0;   /* --clock: 1 wall, 0 cycles; -1 not given */
  const char *net = 0, *net_name = "c4ix"; int net_id = 1;
  drive *drives[16]; int nd = 0;
  const char *cds[4]; int ncd = 0;
  const char *disks[8]; int ndisk = 0;
  int i = 1;
  for (; i < argc && argv[i][0] == '-'; i++) {
    const char *f = argv[i];
    if (!strcmp(f, "--version")) {                        /* version.h: as c4pc's first line on a PC */
      printf("c4pc-host " C4PC_VERSION " (%s)%s%s\n", WB == 8 ? "64-bit" : "32-bit", C4PC_COMMIT[0] ? " " : "", C4PC_COMMIT);
      return 0;
    }
    if (!strcmp(f, "-m") && i + 1 < argc) mb = (u32)atoi(argv[++i]);
    else if (!strcmp(f, "-c") && i + 1 < argc) maxc = atof(argv[++i]);
    else if (!strcmp(f, "-s")) stats = 1;
    else if ((!strcmp(f, "-d") || !strcmp(f, "-w")) && i + 1 < argc && nd < 16) {
      int w = f[1] == 'w';
      const char *dir = argv[++i];
      drive *d = drive_new(w);
      if (w) { mkdir(dir, 0777); d->sink = dir_sink; d->remove = dir_remove; d->ctx = (void *)dir; }
      load_dir(d, dir, "");
      drives[nd++] = d;
    }
    else if (!strcmp(f, "-i")) inter = 1;
    else if (!strcmp(f, "-hz") && i + 1 < argc) { mhz = atof(argv[++i]); hz_given = 1; }
    else if (!strcmp(f, "--clock") && i + 1 < argc) {   /* the machine's clock: the host's, or the cycles' (top of file) */
      const char *c = argv[++i];
      if (!strcmp(c, "wall")) clock_sel = 1;
      else if (!strcmp(c, "cycles")) clock_sel = 0;
      else { fprintf(stderr, "c4pc-host: --clock %s: not wall or cycles\n", c); return 1; }
    }
    else if (!strcmp(f, "--no-fpu")) nofpu = 1;
    else if (!strcmp(f, "--blk-selftest")) {             /* dev.c's queue, several in flight, against a disk in memory: and out */
      extern int blk_selftest(int, u32, u32 *);
      int bad = 0; u32 o[6], t[6] = { 0 };
      for (u32 seed = 1; seed <= 40; seed++) {
        int b = blk_selftest(4000, seed, o);
        if (b) printf("blk selftest: seed %u: %d problems (%u merged, %u most in flight, %u overlaps)\n", seed, b, o[1], o[3], o[4]);
        bad += b; t[0] += o[0]; t[1] += o[1]; t[2] += o[2]; if (o[3] > t[3]) t[3] = o[3]; t[4] += o[4]; t[5] += o[5];
      }
      printf("blk selftest: %u commands, %u merged (%u writes), %u started beside others, %u most in flight, %u overlaps: %s\n",
             t[0], t[1], t[2], t[5], t[3], t[4], bad ? "FAILED" : "ok");
      return bad ? 1 : 0;
    }
    else if (!strcmp(f, "--trim-selftest")) {            /* dev.c's discard, BLK_CMD 4: its ranges checked (plan-trim) */
      extern int blk_trim_selftest(void);
      int bad = blk_trim_selftest();
      printf("trim selftest: %d problems: %s\n", bad, bad ? "FAILED" : "ok");
      return bad ? 1 : 0;
    }
    else if (!strcmp(f, "--no-accel")) noaccel = 1;      /* cli.js's: no accelerators at all */
    else if (!strcmp(f, "--no-osaccel")) noosaccel = 1;  /* ... nor C4IX's own (accel.c) */
    else if (!strcmp(f, "--mmu")) mmu_on = 1;            /* cli.js's: fit an MMU (mmu.c) */
    else if (!strcmp(f, "--all-memory")) mmu_all_memory = 1;   /* a 64-bit machine past 768 MB keeps it all, with no user window (mmu.c) */
    else if (!strcmp(f, "--dma-transit") && i + 1 < argc) mmu_dma_transit = atoi(argv[++i]);   /* tests: every Nth device check refused, as if its page moved (mmu.c) */
    else if (!strcmp(f, "--debug") && i + 1 < argc) dbg_port = atoi(argv[++i]);   /* cli.js's: the debugger (dbg.c) */
    else if (!strcmp(f, "--debug-wait")) dbg_wait = 1;   /* ... and wait for it to say go */
    else if (!strcmp(f, "--cpus") && i + 1 < argc) cpus = atoi(argv[++i]);   /* cli.js's: N processors (smp.c) */
    else if (!strcmp(f, "-q") && i + 1 < argc) quantum = atoi(argv[++i]);    /* ... each -q instructions in turn */
    else if (!strcmp(f, "--parallel")) parallel = 1;                         /* ... each on a thread (par.c) */
    else if (!strcmp(f, "--cdrom") && i + 1 < argc && ncd < 4) cds[ncd++] = argv[++i];   /* an ISO image as a CD drive, from drive 2 */
    else if (!strcmp(f, "--tar") && i + 1 < argc && nd < 16) {
      /* a ustar archive as a drive, as a PC's bootloader hands c4pc one
       * (drive.c: its .c4pcz members compressed, inflated when read) */
      FILE *tf = fopen(argv[++i], "rb");
      if (!tf) { fprintf(stderr, "c4pc-host: cannot open %s\n", argv[i]); return 1; }
      fseek(tf, 0, SEEK_END); long tl = ftell(tf); fseek(tf, 0, SEEK_SET);
      u8 *tb = malloc((size_t)tl + 1);
      if (!tb || fread(tb, 1, (size_t)tl, tf) != (size_t)tl) { fprintf(stderr, "c4pc-host: cannot read %s\n", argv[i]); return 1; }
      fclose(tf);
      drive *d = drive_new(0);
      drive_add_tar(d, tb, (u32)tl);
      drives[nd++] = d;
    }
    else if (!strcmp(f, "--disk") && i + 1 < argc && ndisk < 8) disks[ndisk++] = argv[++i];  /* a disk image as a block device */
    else if (!strcmp(f, "--gui") && i + 1 < argc) { if (sscanf(argv[++i], "%dx%d", &gw, &gh) != 2) usage(); }   /* fit a display (gui.c) */
    else if (!strcmp(f, "--modes")) modes = 1;      /* ... and give it a PC's list of modes (gui.c MODE), taken as asked */
    else if (!strcmp(f, "--events") && i + 1 < argc) {
      extern void (*gui_text_hook)(int, int, const char *, int);
      load_events(argv[++i]);
      events_given = 1;
      gui_text_hook = text_hook;        /* for wait and clicktext */
    }
    else if (!strcmp(f, "--shot") && i + 1 < argc) shot = argv[++i];    /* the display as a PNG at the end */
    else if (!strcmp(f, "--fonts") && i + 1 < argc) fonts = argv[++i];  /* the display's faces: a folder of .c4f, a tar, or none */
    else if (!strcmp(f, "--wav") && i + 1 < argc) wav = argv[++i];      /* cli.js's: fit a sound card, write what it played */
    else if (!strcmp(f, "--texts") && i + 1 < argc) {
      extern void (*gui_text_hook)(int, int, const char *, int);
      if (!(texts = fopen(argv[++i], "w"))) { fprintf(stderr, "c4pc: cannot write %s\n", argv[i]); return 1; }
      gui_text_hook = text_hook;
    }
    else if (!strcmp(f, "--no-mmu")) mmu_on = 0;
    else if (!strcmp(f, "--swap") && i + 1 < argc) swapmb = atoi(argv[++i]);   /* the pages the host keeps for swap, MB (256; to 4096) */
    /* random numbers from the clocks' bits, as a PC's without RDSEED or
     * RDRAND: WCAPS says weak (sshd on must refuse, test-sshd) */
    else if (!strcmp(f, "--weak-random")) weak_random = 1;
    /* ... or none at all; and the date: S seconds since 1970 at the start
     * (0: no date). For test-tls's certificate dates (docs/c4ix-tls.md) */
    else if (!strcmp(f, "--no-random")) no_random = 1;
    else if (!strcmp(f, "--date") && i + 1 < argc) { date_given = atoll(argv[++i]); date_start = time(0); }
    else if (!strcmp(f, "--vt-live") && i + 1 < argc) { vt_path = argv[++i]; vt_live = 1; }   /* ... and written as it changes */
    else if (!strcmp(f, "--vt") && i + 1 < argc) vt_path = argv[++i];   /* the console on a vterm.h screen, written to a file at the end (test-vt) */
    else if (!strcmp(f, "--net") && i + 1 < argc) net = argv[++i];        /* a network card: udp:..., its uplink a UDP socket; lan:..., bridged onto an Ethernet */
    else if (!strcmp(f, "--net-id") && i + 1 < argc) net_id = atoi(argv[++i]);
    else if (!strcmp(f, "--net-name") && i + 1 < argc) net_name = argv[++i];   /* --net lan:'s, the name DHCP is asked under */
    else if (!strcmp(f, "--as-libjs")) world_as_libjs = 1;   /* WHOST says libjs (dev.c): a C4IX session libjs's byte for byte */
    else if (!strcmp(f, "--c4m")) c4m_info = 1;          /* INFO as native c4m's: no devices (engine.c machine_info) */
    else if (!strcmp(f, "--fast") || !strcmp(f, "--no-accel") || !strcmp(f, "--no-osaccel")) ;
    else if (!strcmp(f, "--")) { i++; break; }
    else { fprintf(stderr, "c4pc: unknown option %s\n", f); usage(); }
  }
  if (i >= argc) usage();
  /* the display's faces: --fonts's, else .fonts/c4pc beside c4pc-host (the
   * tree's, ports/fonts) if it is there, else only the one compiled in */
  if (fonts && strcmp(fonts, "none") && load_fonts(fonts) < 0) { fprintf(stderr, "c4pc: no faces in %s\n", fonts); return 1; }
  if (!fonts) {
    char p[4096]; const char *sl = strrchr(argv[0], '/');
    snprintf(p, sizeof p, "%.*s.fonts/c4pc", sl ? (int)(sl - argv[0] + 1) : 0, argv[0]);
    load_fonts(p);
  }
  if (!nd) drives[nd++] = drive_new(0);
  /* CD drives from 2 on, as on a PC (pc.c): drive 1 is persist's, an
   * empty read-only one where -w gave none */
  for (int k = 0; k < ncd && nd < 16; k++) {
    FILE *f = fopen(cds[k], "rb");
    if (!f) { fprintf(stderr, "c4pc: cannot read %s\n", cds[k]); return 1; }
    fseeko(f, 0, SEEK_END);
    u32 blocks = (u32)(ftello(f) / 2048);
    if (nd < 2) { drive *e = drive_new(0); e->kind = "none"; drives[nd++] = e; }
    drives[nd++] = cdrom_image(iso_rd, f, blocks, cds[k]);
  }
  u32 len; u8 *img = read_file(argv[i], &len);
  if (!img) { fprintf(stderr, "c4pc: cannot read %s\n", argv[i]); return 1; }

  machine *m = machine_new(mb * 1024 * 1024, drives, nd, mhz);
  if (swapmb >= 0 && swapmb <= 4096) m->dv->swap_slots = (u32)swapmb * 256;   /* to 4 GB: the slot's 20 bits in C4IX's entries */
  m->on_byte = on_byte;
  m->no_fpu = nofpu;
  m->c4m_info = c4m_info;
  m->tty = inter;                       /* -i: keys_in echoes what is typed (INFO's C4I_TTY) */
  if (noaccel) m->accel = 0;
  if (noosaccel) m->osaccel = 0;
  if (mmu_on) mmu_new(m);
  for (int k = 0; k < ndisk; k++) {
    FILE *f = fopen(disks[k], "r+b");
    int ro = 0;
    if (!f) { f = fopen(disks[k], "rb"); ro = 1; }
    if (!f) { fprintf(stderr, "c4pc: cannot open %s\n", disks[k]); return 1; }
    fseeko(f, 0, SEEK_END);
    blkdev *b = calloc(1, sizeof *b);
    b->sectors = (u32)(ftello(f) / 512); b->flags = ro; b->rw = img_rw; b->flush = img_flush; b->ctx = f;
    snprintf(b->what, sizeof b->what, "%s", disks[k]);
    m->blk[m->nblk++] = b;
  }
  if (cpus > 0) smp_new(m, cpus, quantum);
  if (net && !strncmp(net, "lan:", 4)) {
    u32 ip, gw, dns; int bits;
    if (net_id < 1 || net_id > 253) { fprintf(stderr, "c4pc-host: --net-id %d: not 1-253\n", net_id); return 1; }
    if (lan_open(net, &ip, &bits, &gw, &dns)) return 1;
    net_attach(m, net_id, net_name);
    dhcp_tick(plat_now_ms());          /* its clock, before the lease begins (else a minute gone at once) */
    if (net_set_mode(net_id, 1, ip, bits, gw, dns, net_name)) { fprintf(stderr, "c4pc-host: --net %s: the LAN refused it\n", net); return 1; }
    m->dv->wall = 1; m->dv->wall_base = plat_now_ms();
  } else if (net) {
    if (net_id < 1 || net_id > 253 || udp_open(net)) { fprintf(stderr, "c4pc-host: --net %s: not udp:LPORT:[HOST:]PPORT, or that port is taken\n", net); return 1; }
    char nm[16]; snprintf(nm, sizeof nm, "vm%d", net_id);
    net_attach(m, net_id, nm);
    m->dv->wall = 1; m->dv->wall_base = plat_now_ms();
  }
  /* the clock, as the top of the file says: --clock, else cycles for -hz
   * or --events, else $C4PC_CLOCK, else the real clock */
  if (clock_sel < 0 && (hz_given || events_given)) clock_sel = 0;
  if (clock_sel < 0) {
    const char *e = getenv("C4PC_CLOCK");
    clock_sel = e && !strcmp(e, "cycles") ? 0 : 1;
  }
  if (clock_sel == 1 && !net) { m->dv->wall = 1; m->dv->wall_base = plat_now_ms(); }
  if (gw > 0 && gh > 0) m->gui = gui_new(m, gw, gh);
  if (m->gui && getenv("C4PC_FRAMES")) {
    extern void (*gui_frame_hook)(gui *);
    frames_log = fopen(getenv("C4PC_FRAMES"), "w");
    if (frames_log) { setvbuf(frames_log, 0, _IOFBF, 1 << 16); gui_frame_hook = log_frame; }
  }
  if (m->gui && modes) {
    static const int mw[] = { 640, 800, 1024, 1152, 1280, 1280, 1280, 1366, 1440, 1600, 1680, 1920, 1920 };
    static const int mh[] = { 480, 600, 768, 864, 720, 800, 1024, 768, 900, 1200, 1050, 1080, 1200 };
    gui_set_modes(m->gui, mw, mh, (int)(sizeof mw / sizeof mw[0]), gw, gh);
  }
  if (wav) m->snd = snd_new(m, 44100, 0);
  if (vt_path) { hvt = calloc(1, sizeof *hvt); vt_init(hvt, 0); hvt->reply = hvt_reply; hvt->ctx = m; }
  if (!inter && !isatty(0)) { piped = 1; piped_in(m, 0, LONG_MAX); }
  else if (!inter && !m->gui) m->rx_eof = 1;
  struct termios saved;
  int raw = inter && isatty(0);
  if (raw) {
    /* ISIG too: Ctrl-C is a byte for keys_in, the machine's SIGINT. With
     * it left on, the terminal sent this program SIGINT and it ended,
     * C4IX and all -- the Pi's console, Ctrl-C at its prompt (until
     * 2026-12-14); Ctrl-Z stopped it. IEXTEN: Ctrl-V is a byte too */
    struct termios t; tcgetattr(0, &saved); t = saved;
    t.c_lflag &= ~(ICANON | ECHO | ISIG | IEXTEN); tcsetattr(0, TCSANOW, &t);
  }
  if (machine_boot(m, img, len, argc - i, argv + i)) { flush_out(); return 1; }
  if (dbg_port >= 0) {
    if ((dbg_lfd = dbg_listen(dbg_port)) < 0) { fprintf(stderr, "c4pc-host: --debug %d: cannot listen there\n", dbg_port); return 1; }
    dsrv = dbg_attach(m, dbg_send, 0, dbg_wait, argv[i]);
  }
  /* on threads: one for each CPU but 0, each waiting for a CPUS */
  if (cpus > 1 && parallel) par_start(m->smp);

  i64 t0 = plat_now_ms();
  i64 limit = maxc < 0 ? INT64_MAX : (i64)maxc;
  int status, terms_seen = 0;
  i64 term_at = 0;
  signal(SIGTERM, on_term);
  for (;;) {
    if (host_terms != terms_seen) {
      terms_seen = host_terms;
      /* a second a second later: the one a signal to the process group
       * also sends (timeout(1)) is the same press */
      if (!m->sigh[15] || (term_at && plat_now_ms() - term_at >= 1000)) { flush_out(); fprintf(stderr, "c4pc-host: terminated\n"); status = 143; break; }
      if (!term_at) { term_at = plat_now_ms(); m->pending_signal = 15; }
    }
    /* the machine's time: with several CPUs, the round robin's, not CPU 0's */
    i64 left = limit - machine_clock(m);
    if (left <= 0) { flush_out(); fprintf(stderr, "libjs: stopped at cycle budget (%lld cycles)\n", (long long)machine_clock(m)); status = 9; break; }
    i64 slice = m->gui || net ? 1000000 : dsrv ? 2000000 : 50000000;
    /* the debugger's: stopped, the machine waits for it to say go */
    if (dsrv) {
      dbg_poll(0);
      if (!dbg_running(dsrv)) {
        while (!dbg_running(dsrv) && !m->halted) dbg_poll(100);
        if (m->halted) { status = m->status; break; }
        continue;
      }
    }
    int r = machine_run(m, left < slice ? left : slice);
    flush_out();
    if (dsrv) {
      dbg_poll(0);
      if (r == STOP_DEBUG) { dbg_stopped(dsrv, 0); continue; }
      if (dbg_pause_req(dsrv) && r != STOP_HALT && !m->halted) { dbg_stopped(dsrv, 1); continue; }
    }
    if (hvt) vt_dump_live();
    net_drain();
    /* -i: a machine that polls its keyboard (C4IX reads /dev/stdin without
     * blocking, and naps when idle) never stops for input, so its keys are
     * taken here, between runs, whatever stopped it */
    if (inter && r != STOP_INPUT && !m->rx_eof) {
      /* when the machine naps at an empty keyboard, wait for the rest of its
       * nap on the real clock (as the piped path does), so a key typed at a
       * raw-keyboard prompt (a login password) is caught, not missed by a
       * 0-timeout poll that runs once a nap. */
      int kw = (r == STOP_SLEEP && m->rx_starved && !kbd_pending(m) && !(m->smp && m->smp->par))
               ? (m->nap_ms < 100 ? (int)m->nap_ms : 100) : 0;
      m->rx_starved = 0;
      struct pollfd pf = { 0, POLLIN, 0 };
      if (poll(&pf, 1, kw) > 0 && (pf.revents & (POLLIN | POLLHUP))) keys_in(m);
    }
    /* ... and piped stdin's, as they come. A machine napping at an empty
     * keyboard (it looked, and found none) waits here for the rest of its
     * nap, at most 100 ms, on the real clock: else its naps, on its own
     * clock, would go by as fast as it runs while the writer is slow.
     * Not on the parallel engine, whose CPU 0 naps in par_after, nor with
     * a network card, whose naps are the real clock's already */
    if (piped) {
      int w = 0;
      if (r == STOP_SLEEP && m->rx_starved && !kbd_pending(m) && !net && !(m->smp && m->smp->par))
        w = m->nap_ms < 100 ? (int)m->nap_ms : 100;
      m->rx_starved = 0;
      piped_in(m, w, 1 << 20);
    }
    /* the parallel engine: CPU 0 answers the others between runs, and
     * waits for them when it is parked or halted (cli.js) */
    if (m->smp && m->smp->par && !m->halted) {
      int k = par_after(m->smp, r, &status);
      flush_out();
      if (k == 2) break;
      if (k == 1) continue;
    }
    if (m->gui) {
      gui_tick(m->gui);
      { int w, h; if (gui_mode_request(m->gui, &w, &h)) gui_mode_now(m->gui, w, h); }   /* --modes: any it lists */
      if (run_events(m)) { status = 0; break; }
      if (r == STOP_INPUT && !inter) { struct timespec ts = {0, 1000000}; nanosleep(&ts, 0); continue; }
    }
    if (r == STOP_HALT) {
      status = m->status;
      if (dsrv) { dbg_exited(dsrv, status); if (dbg_cfd >= 0) { shutdown(dbg_cfd, SHUT_WR); close(dbg_cfd); dbg_cfd = -1; } }
      break;
    }
    /* --net: a nap on the real clock, until its time, or a frame comes; none
     * with a frame already waiting for the card (hv.c's guests' rule) */
    if (net && r == STOP_SLEEP) {
      net_drain();
      i64 now = guest_now_ms(m), w = m->dv->wall_base + m->dv->nap_until - now;
      if (m->pit_ms && m->pit_next - now < w) w = m->pit_next - now;
      if (w > 100) w = 100;
      if (w > 0 && !net_waiting(m)) { struct pollfd nf = { net_fd, POLLIN, 0 }; poll(&nf, 1, (int)w); }
      net_drain();
      continue;
    }
    /* --clock wall with no card: the same, the rest of the nap on the real
     * clock (what -i and piped stdin waited above is gone from it already),
     * until it ends or the PIT is due, ended early by a key at -i, a
     * SIGTERM or the debugger; a display is drawn every 10 ms of it. The
     * nap's USLP is over when the machine runs again, so a program that
     * naps once (a bare one) must not run before its time: waiting 100 ms
     * and no more, as --net does for C4IX, which naps again, cut a bare
     * program's 1 s to 100 ms. Without a wait at all the machine wakes,
     * finds its nap not over, and naps again, a CPU's worth spent on it */
    if (m->dv->wall && r == STOP_SLEEP && !m->halted) {
      for (;;) {
        i64 now = guest_now_ms(m), w = m->dv->wall_base + m->dv->nap_until - now;
        if (m->pit_ms && m->pit_next - now < w) w = m->pit_next - now;
        if (w <= 0 || kbd_pending(m) || host_terms != terms_seen) break;
        if (w > (m->gui ? 10 : 100)) w = m->gui ? 10 : 100;
        struct pollfd kf = { inter && !m->rx_eof ? 0 : -1, POLLIN, 0 };
        if (poll(&kf, 1, (int)w) > 0 && (kf.revents & (POLLIN | POLLHUP))) { keys_in(m); break; }
        if (m->gui) { gui_tick(m->gui); if (gev_at < ngev && gevs[gev_at].ms <= machine_sim_ms(m)) break; }   /* an event due: the loop's run_events takes it */
        if (dsrv) { dbg_poll(0); if (dbg_pause_req(dsrv)) break; }
      }
      continue;
    }
    if (r == STOP_INPUT) {
      if (!inter && !piped) { fprintf(stderr, "libjs: blocked on input with nothing left to read\n"); status = 8; break; }
      int wait = 100;
      if (m->pit_ms) { i64 w = m->pit_next - guest_now_ms(m); wait = w < 1 ? 1 : (int)w; }
      if (piped) { piped_in(m, wait, 1 << 20); continue; }   /* a blocking read: for the pipe's next bytes */
      struct pollfd pfs[2] = { { 0, POLLIN, 0 }, { net_fd, POLLIN, 0 } };
      if (poll(pfs, net_fd >= 0 ? 2 : 1, wait) > 0 && (pfs[0].revents & (POLLIN | POLLHUP))) keys_in(m);
    }
  }
  flush_out();
  if (m->smp && m->smp->par) par_shutdown(m->smp);
  if (raw) tcsetattr(0, TCSANOW, &saved);
  if (m->snd) {
    u32 n, w, p; u8 *b = snd_wav(m->snd, &n);
    FILE *f = fopen(wav, "wb");
    if (!f || fwrite(b, 1, n, f) != n) fprintf(stderr, "c4pc: cannot write %s\n", wav);
    if (f) fclose(f);
    free(b);
    snd_stats(m->snd, &w, &p);
    if (stats) fprintf(stderr, "c4pc: sound: %u OPL writes, %u samples played\n", w, p);
  }
  if (hvt) vt_dump(vt_path);
  if (m->gui && shot) { int w, h; u32 *px = gui_front(m->gui, &w, &h); write_png(shot, px, w, h); }
  if (m->gui && stats) { u32 c, p, e, fl; gui_stats(m->gui, &c, &p, &e, &fl); fprintf(stderr, "c4pc: display: %u commands, %u presents, %u flips, %u events\n", c, p, fl, e); }
  if (mmu_dma_transit) fprintf(stderr, "c4pc: --dma-transit %d: %u device checks refused, as if their pages moved\n", mmu_dma_transit, mmu_dma_refused);
  if (stats) {
    double dt = (double)(plat_now_ms() - t0) / 1000;
    i64 ran = m->cycle - m->skipped;
    fprintf(stderr, "c4pc: %lld cycles in %.2fs (%lldk inst/s), %lld missed traps, status %d\n",
            (long long)ran, dt, (long long)(dt > 0 ? ran / dt / 1000 : 0), (long long)m->missed_traps, status);
    if (m->smp && m->smp->par) { char b[512]; par_stats(m->smp, b, sizeof b); fprintf(stderr, "c4pc: %s\n", b); }
    { extern unsigned long long blk_counts[4];
      if (blk_counts[0] || blk_counts[1])
        fprintf(stderr, "c4pc: disks: %llu reads (%llu KB), %llu writes (%llu KB)\n", (unsigned long long)blk_counts[0],
                (unsigned long long)blk_counts[2] / 2, (unsigned long long)blk_counts[1], (unsigned long long)blk_counts[3] / 2); }
    fprintf(stderr, "c4pc: heap %d KB in use at exit, %d KB at most\n", heap_used(m->heap) / 1024, heap_peak(m->heap) / 1024);
  }
  return status & 0xff;
}
