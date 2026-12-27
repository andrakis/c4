/* termcap-stub.c -- for mysql-r0.sh (R0) only: a host with no 32-bit ncurses,
   and MySQL 5.1's configure wants a termcap library for libedit. No entry
   is ever found, so libedit falls back to a dumb terminal, which is all
   mysql-test-run's batch clients need. */
char PC;
char *BC, *UP;
short ospeed;
int tgetent (char *bp, const char *name) { return 0; }
int tgetflag (const char *id) { return 0; }
int tgetnum (const char *id) { return -1; }
char *tgetstr (const char *id, char **area) { return 0; }
char *tgoto (const char *cap, int col, int row) { return (char *) ""; }
int tputs (const char *s, int affcnt, int (*out) (int))
{
	if (s) while (*s) out (*s++);
	return 0;
}
