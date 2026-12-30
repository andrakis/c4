// c4games.h -- where a game keeps its settings and saved games (plan-nonroot.md
// NR9, docs/c4ix-users.md "Games' saves"). Header-only: each game's C4IX glue
// includes it and changes into c4_gamedir("NAME") where it changed into
// /usr/games/NAME.
//
// The game's own folder, /usr/games/NAME, is root's: a user cannot write
// there, and on the CD and the page it is the host's. So for anyone but
// root a game keeps its things in ~/.local/share/games/NAME, which this
// makes and fills once from the game's folder: its small files (up to 1 MB:
// settings, old saved games) copied, so that the game may write them as its
// own, and the rest (its data) linked, read where they are. A folder in the
// game's folder (Quake's id1, Rise of the Triad's darkwar) is made and
// filled the same way, one level down. Sources and their papers are linked
// however small (on the CD and the page /usr/games/NAME is also the game's
// repository, for the IDE's Code tab), and so is a folder that has any. A
// file the game's folder gains later (a package's) is linked or copied at
// the next start; what the person has is never replaced.
//
// The game's folder as it was, where that is the one to use: root's (it can
// write there), or no home (the bare machine, C4DOS: no users), or anything
// on the way failing.
#ifndef C4GAMES_H
#define C4GAMES_H
#if defined(__cplusplus) && defined(__c4_gcc__)
extern "C" {
#endif

#include <stdlib.h>
#include <string.h>
#include <fcntl.h>
#include <unistd.h>
#include <dirent.h>
#include <sys/stat.h>

enum { C4G_PATH = 512, C4G_SMALL = 1048576 };
// a link made by libc's system layer itself (sys.h): libc's own symlink()
// is not in the bare machine's libc, whose layer says no (EPERM) as it
// should, there being no users there
int usymlink(char *target, char *path);
static char c4g_dir[C4G_PATH];

// FROM copied to TO (made 0644): 1, or 0
static int c4g_copy(const char *from, const char *to) {
    char buf[4096];
    int in, out, n, ok;
    if ((in = open(from, O_RDONLY)) < 0) return 0;
    if ((out = open(to, O_WRONLY | O_CREAT | O_EXCL, 0644)) < 0) { close(in); return 0; }
    ok = 1;
    while ((n = read(in, buf, sizeof buf)) > 0) if (write(out, buf, n) != n) { ok = 0; break; }
    if (n < 0) ok = 0;
    close(in);
    close(out);
    if (!ok) unlink(to);
    return ok;
}
// a source or a paper of the repository's (by its name), never a game's
// settings or saves: 1
static int c4g_source(const char *n) {
    static const char *ext[] = { "c", "h", "cc", "cpp", "cxx", "hpp", "hh", "inc", "s", "S", "asm",
        "md", "txt", "TXT", "mk", "sh", "py", "js", "mjs", "json", "build", "cmake", "in", "am", "ac",
        "m4", "yml", "yaml", "html", "css", "patch", "diff", "lisp", "1", "6", 0 };
    static const char *whole[] = { "Makefile", "makefile", "COPYING", "LICENSE", "LICENCE", "AUTHORS",
        "CHANGES", "ChangeLog", "NEWS", "INSTALL", "TODO", 0 };
    const char *x = strrchr(n, '.');
    int i;
    for (i = 0; whole[i]; i++) if (!strcmp(n, whole[i])) return 1;
    if (!strncmp(n, "README", 6)) return 1;
    if (!x || x == n) return 0;
    for (i = 0; ext[i]; i++) if (!strcmp(x + 1, ext[i])) return 1;
    return 0;
}
// a folder with a source or a paper in it: 1
static int c4g_hassrc(const char *dir) {
    struct dirent *e;
    DIR *d;
    int has = 0;
    if (!(d = opendir(dir))) return 0;
    while (!has && (e = readdir(d))) if (e->d_name[0] != '.' && c4g_source(e->d_name)) has = 1;
    closedir(d);
    return has;
}
// TO (a folder of the person's) given what FROM (the game's) has and it
// has not: DEPTH folders down at most
static void c4g_fill(const char *from, const char *to, int depth) {
    char a[C4G_PATH], b[C4G_PATH];
    struct stat st;
    struct dirent *e;
    DIR *d;
    if (!(d = opendir(from))) return;
    while ((e = readdir(d))) {
        if (e->d_name[0] == '.') continue;
        if (strlen(from) + strlen(e->d_name) + 2 >= C4G_PATH || strlen(to) + strlen(e->d_name) + 2 >= C4G_PATH) continue;
        strcpy(a, from); strcat(a, "/"); strcat(a, e->d_name);
        strcpy(b, to); strcat(b, "/"); strcat(b, e->d_name);
        if (lstat(b, &st) == 0 || stat(a, &st) != 0) continue;     // the person's already, or gone
        if (S_ISDIR(st.st_mode)) {
            if (depth > 0 && !c4g_hassrc(a) && mkdir(b, 0755) == 0) c4g_fill(a, b, depth - 1);
            else usymlink(a, b);
        } else if (S_ISREG(st.st_mode) && st.st_size <= C4G_SMALL && !c4g_source(e->d_name)) c4g_copy(a, b);
        else usymlink(a, b);
    }
    closedir(d);
}
static const char *c4_gamedir(const char *name) {
    char sys[C4G_PATH];
    const char *home, *base;
    // C4GAMES_DIR: another place than /usr/games for the games' own folders
    // (gamedirtest; a person's own choice of where their games are)
    base = getenv("C4GAMES_DIR");
    if (!base || !base[0]) base = "/usr/games";
    if (strlen(base) + strlen(name) + 2 >= C4G_PATH) return "/";
    strcpy(sys, base); strcat(sys, "/"); strcat(sys, name);
    home = getenv("HOME");
    strcpy(c4g_dir, sys);
    if (!home || !home[0] || access(sys, W_OK) == 0) return c4g_dir;
    if (strlen(home) + strlen(name) + 26 >= C4G_PATH) return c4g_dir;
    strcpy(c4g_dir, home);
    strcat(c4g_dir, "/.local"); mkdir(c4g_dir, 0755);
    strcat(c4g_dir, "/share"); mkdir(c4g_dir, 0755);
    strcat(c4g_dir, "/games"); mkdir(c4g_dir, 0755);
    strcat(c4g_dir, "/"); strcat(c4g_dir, name); mkdir(c4g_dir, 0700);
    if (access(c4g_dir, W_OK) != 0) { strcpy(c4g_dir, sys); return c4g_dir; }
    c4g_fill(sys, c4g_dir, 1);
    return c4g_dir;
}
#if defined(__cplusplus) && defined(__c4_gcc__)
}
#endif
#endif
