// C4IX userland: sudo -- the forms of sudo people type from habit, run by
// doas (plan-nonroot.md NR5, docs/c4ix-users.md "sudo"). It is no sudo: it
// reads no sudoers, is not setuid, and holds no rules of its own. It turns
// what it is given into a doas command line and runs /bin/doas, whose
// rules are /etc/doas.conf (man doas.conf). Anything sudo has that doas does
// not, it refuses by name rather than half-do it.
//
//   sudo CMD [ARG]...        doas CMD [ARG]...
//   sudo -u USER CMD ...     doas -u USER CMD ...
//   sudo -n CMD ...          doas -n CMD ...   (never ask for a password)
//   sudo -i | sudo -s        doas -s           (a shell, as root or -u's user)
//   sudo -v                  doas true         (ask now, so later ones need not)
//   sudo -k | sudo -K        doas -L           (forget that it was asked)
//   sudo -h | sudo -V        what this sudo is
//
// Flags may be joined (-nu bob) and the value given in one (-ubob); `--`
// ends them.
#include "c4ix_user.h"

static char *me = "sudo";
static char *DOAS = "/bin/doas";

static int help() {
    uprintf("sudo: C4IX's sudo runs doas (man doas); who may do what is /etc/doas.conf (man doas.conf)\n");
    uprintf("  sudo CMD...           doas CMD...\n");
    uprintf("  sudo -u USER CMD...   doas -u USER CMD...\n");
    uprintf("  sudo -n CMD...        doas -n CMD... (never ask for a password)\n");
    uprintf("  sudo -i, sudo -s      doas -s (a shell)\n");
    uprintf("  sudo -v               doas true (ask now)\n");
    uprintf("  sudo -k, sudo -K      doas -L (forget that it asked)\n");
    uprintf("Any other flag of sudo's is refused, by name: it has no doas form.\n");
    return 0;
}
static int refuse(char *what) {
    ufprintf(STDERR, "%s: %s is not supported here: C4IX's sudo runs doas, whose rules are /etc/doas.conf (sudo -h, man doas)\n", me, what);
    return 1;
}
// what an unsupported flag C is, for its refusal
static char *flag_name(int c, char *buf) {
    buf[0] = '-'; buf[1] = c; buf[2] = 0;
    return buf;
}

int main(int argc, char **argv) {
    char *av[256], *user, *p, fb[4];
    int i, k, n, shell, nopass, validate, forget;
    user = 0; shell = 0; nopass = 0; validate = 0; forget = 0;
    i = 1;
    while (i < argc && argv[i][0] == '-' && argv[i][1]) {
        p = argv[i];
        if (!ustrcmp(p, "--")) { ++i; break; }
        if (p[1] == '-') {
            if (!ustrcmp(p, "--help") || !ustrcmp(p, "--version")) return help();
            if (!ustrcmp(p, "--non-interactive")) { nopass = 1; ++i; continue; }
            if (!ustrcmp(p, "--login") || !ustrcmp(p, "--shell")) { shell = 1; ++i; continue; }
            if (!ustrcmp(p, "--validate")) { validate = 1; ++i; continue; }
            if (!ustrcmp(p, "--reset-timestamp") || !ustrcmp(p, "--remove-timestamp")) { forget = 1; ++i; continue; }
            if (!ustrncmp(p, "--user=", 7)) { user = p + 7; ++i; continue; }
            if (!ustrcmp(p, "--user")) {
                if (i + 1 >= argc) { ufprintf(STDERR, "%s: --user needs a user\n", me); return 1; }
                user = argv[i + 1]; i = i + 2; continue;
            }
            return refuse(p);
        }
        ++p;
        while (*p) {
            if (*p == 'n') nopass = 1;
            else if (*p == 'i' || *p == 's') shell = 1;
            else if (*p == 'v') validate = 1;
            else if (*p == 'k' || *p == 'K') forget = 1;
            else if (*p == 'h' || *p == 'V') return help();
            else if (*p == 'u') {
                if (p[1]) { user = p + 1; break; }
                if (i + 1 >= argc) { ufprintf(STDERR, "%s: -u needs a user\n", me); return 1; }
                user = argv[++i];
                break;
            } else return refuse(flag_name(*p, fb));
            ++p;
        }
        ++i;
    }
    // sudo's VAR=VALUE before the command: doas keeps no such thing
    if (i < argc) {
        p = argv[i];
        while (*p && *p != '=' && *p != '/') ++p;
        if (*p == '=' && p != argv[i]) return refuse("VAR=VALUE before the command");
    }
    n = 0;
    av[n++] = "doas";
    if (forget) {
        if (i < argc || shell || validate) { ufprintf(STDERR, "%s: -k with a command: run sudo -k, then the command\n", me); return 1; }
        av[n++] = "-L";
    } else {
        if (nopass) av[n++] = "-n";
        if (user) { av[n++] = "-u"; av[n++] = user; }
        if (validate) {
            if (i < argc || shell) { ufprintf(STDERR, "%s: -v takes no command\n", me); return 1; }
            av[n++] = "true";
        } else if (shell) {
            if (i < argc) return refuse("a command after -i or -s");
            av[n++] = "-s";
        } else if (i >= argc) {
            ufprintf(STDERR, "usage: sudo [-n] [-u USER] CMD [ARG]... | sudo -i | sudo -s | sudo -v | sudo -k   (sudo -h)\n");
            return 1;
        }
    }
    k = i;
    while (k < argc && n < 254) av[n++] = argv[k++];
    if (k < argc) { ufprintf(STDERR, "%s: too many arguments\n", me); return 1; }
    av[n] = 0;
    // doas [-Lns] [-u user] [command]: its flags in any order before the command
    uexecve(DOAS, av, uenviron());
    ufprintf(STDERR, "%s: cannot run %s\n", me, DOAS);
    return 1;
}
