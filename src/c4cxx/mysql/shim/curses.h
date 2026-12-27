/* curses.h -- what MySQL 5.1's client/mysql.cc takes from curses and
   term.h when config.h says HAVE_CURSES_H and HAVE_TERM_H (C4IX's does: the
   ncurses port). For mysql-units.sh only: the unit is compiled, never
   linked, so declarations are enough on a host with no 32-bit curses. */
#ifndef C4CXX_MYSQL_CURSES_H
#define C4CXX_MYSQL_CURSES_H
#define A_STANDOUT 0x10000
#define A_BOLD 0x200000
#define A_NORMAL 0
#ifdef __cplusplus
extern "C" {
#endif
int setupterm (char *term, int fd, int *err);
int vidattr (unsigned long attrs);
int tgetent (char *bp, const char *name);
char *tgetstr (const char *id, char **area);
int tputs (const char *s, int affcnt, int (*out) (int));
#ifdef __cplusplus
}
#endif
#endif
