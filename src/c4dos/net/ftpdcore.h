// ftpdcore.h -- FTPD's server, a step at a time (ftpdcore.c): the FTPD
// program and grin's FTP Server window
int   ftpd_start(int port, char *dir, int writable, char *user, char *pass, int verbose, void (*log)(char *));   // 0, or -1
int   ftpd_poll(void);      // the next step: 1 if one was taken, 0 nothing to do
int   ftpd_sessions(void);  // sessions ended since it started
int   ftpd_busy(void);      // a session open
char *ftpd_root(void);      // DIR as DOS names it
void  ftpd_stop(void);
