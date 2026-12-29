// gamedirtest -- where a game keeps a user's settings and saves (c4_gamedir,
// include/c4games.h; plan-nonroot.md NR9). Run as root: it makes a game's
// folder (under C4GAMES_DIR, /tmp/gdsys, not /usr/games), asks c4_gamedir
// for it as root (the folder itself), then becomes alice (1000) with HOME a
// folder of hers and asks again: her ~/.local/share/games/zz, the game's
// small files copied (hers, writable), its big ones linked, its folder made
// and filled one level down; asked once more, what she changed is kept.
// "ok"/"FAIL" lines; test-c4ix-nonroot holds it to having no FAIL.
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <fcntl.h>
#include <unistd.h>
#include <sys/stat.h>
#include <c4games.h>

static int fails;
static void check(int ok, const char *what) { printf("%s gamedir: %s\n", ok ? "ok  " : "FAIL", what); if (!ok) ++fails; }
static void put(const char *path, int n) {
    char buf[1024];
    int fd, k;
    memset(buf, 'x', sizeof buf);
    if ((fd = open(path, O_WRONLY | O_CREAT | O_TRUNC, 0644)) < 0) return;
    while (n > 0) { k = n > 1024 ? 1024 : n; write(fd, buf, k); n = n - k; }
    close(fd);
}
static int is_link(const char *p) { struct stat st; return lstat(p, &st) == 0 && S_ISLNK(st.st_mode); }
static int is_file(const char *p, int uid) { struct stat st; return lstat(p, &st) == 0 && S_ISREG(st.st_mode) && (int)st.st_uid == uid; }
static int is_dir(const char *p, int uid) { struct stat st; return lstat(p, &st) == 0 && S_ISDIR(st.st_mode) && (int)st.st_uid == uid; }

int main() {
    char p[600], q[600];
    const char *d;
    int fd, n;
    gid_t g[1];
    mkdir("/tmp/gdsys", 0755);
    mkdir("/tmp/gdsys/zz", 0755);
    put("/tmp/gdsys/zz/zz.cfg", 20);
    put("/tmp/gdsys/zz/big.dat", 2 * 1048576);
    mkdir("/tmp/gdsys/zz/id1", 0755);
    put("/tmp/gdsys/zz/id1/pak0.pak", 2 * 1048576);
    put("/tmp/gdsys/zz/id1/config.cfg", 30);
    put("/tmp/gdsys/zz/game.c", 40);                // the repository's, on the CD and the page
    put("/tmp/gdsys/zz/README.md", 40);
    mkdir("/tmp/gdsys/zz/source", 0755);
    put("/tmp/gdsys/zz/source/main.c", 50);
    chmod("/tmp/gdsys/zz/source", 0755);
    chmod("/tmp/gdsys", 0755); chmod("/tmp/gdsys/zz", 0755); chmod("/tmp/gdsys/zz/id1", 0755);
    setenv("C4GAMES_DIR", "/tmp/gdsys", 1);
    setenv("HOME", "/root", 1);
    check(!strcmp(c4_gamedir("zz"), "/tmp/gdsys/zz"), "root: the game's own folder");
    mkdir("/tmp/gdhome", 0700);
    chown("/tmp/gdhome", 1000, 1000);
    g[0] = 1000;
    if (setgroups(1, g) != 0 || setresgid(1000, 1000, 1000) != 0 || setresuid(1000, 1000, 1000) != 0) { check(0, "becoming alice"); return 1; }
    setenv("HOME", "/tmp/gdhome", 1);
    d = c4_gamedir("zz");
    check(!strcmp(d, "/tmp/gdhome/.local/share/games/zz"), "alice: ~/.local/share/games/zz");
    check(is_dir(d, 1000), "... hers");
    strcpy(p, d); strcat(p, "/zz.cfg");
    check(is_file(p, 1000), "... a small file copied, hers");
    check((fd = open(p, O_WRONLY | O_TRUNC)) >= 0, "... and hers to write");
    if (fd >= 0) { write(fd, "mine\n", 5); close(fd); }
    strcpy(q, d); strcat(q, "/big.dat");
    check(is_link(q), "... a big one linked");
    strcpy(q, d); strcat(q, "/id1");
    check(is_dir(q, 1000), "... the game's folder made, hers");
    strcpy(q, d); strcat(q, "/id1/pak0.pak");
    check(is_link(q), "... its big file linked");
    strcpy(q, d); strcat(q, "/id1/config.cfg");
    check(is_file(q, 1000), "... its small one copied");
    strcpy(q, d); strcat(q, "/game.c");
    check(is_link(q), "... a source linked, however small");
    strcpy(q, d); strcat(q, "/README.md");
    check(is_link(q), "... and a paper");
    strcpy(q, d); strcat(q, "/source");
    check(is_link(q), "... a folder of sources linked, not made");
    d = c4_gamedir("zz");
    n = 0;
    if ((fd = open(p, O_RDONLY)) >= 0) { char b[8]; n = read(fd, b, 8); close(fd); }
    check(n == 5, "asked again: what she wrote is kept");
    check(access("/tmp/gdsys/zz", W_OK) != 0, "the game's own folder: not hers to write");
    printf("gamedir: %d failed\n", fails);
    return fails != 0;
}
