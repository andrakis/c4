// dostls.h -- libtls on C4DOS (plan-c4dos-net.md N7): what tls.c, built
// with -D TLS_C4DOS, calls for its socket, its random numbers and a name
// to dial (dostls.c), and FETCH's reader over a connection's TLS
#ifndef DOSTLS_H
#define DOSTLS_H 1
int tlsdos_send(int s, const void *buf, int len);   // len, or -1
int tlsdos_recv(int s, void *buf, int len);         // bytes, 0 the end, -1 (timed out: errno ETIMEDOUT)
void tlsdos_close(int s);
int tlsdos_dial(const char *host, const char *port, char *err, int errlen);   // the socket, or -1 (err says)
int tlsdos_randomness(void);    // 1 strong, 2 weak, 3 none: the world window's WCAPS
void tlsdos_deadline(int deadline);     // dn_now()'s ms by which a receive gives up (0: never)
// a dn_rd's bytes from TLS T (dn_rd_from): as dn_recv_until answers
int tlsdos_rx(void *t, char *buf, int len, int deadline);
#endif
