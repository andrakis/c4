// dosnetc.h -- dosnet.c's calls, for a program that links it (PING,
// NSLOOKUP, ...): NET.SYS's table with waits, DNS and spellings added.
int *dn_open(char *prog);       // NET.SYS's table, or 0 having said why, as PROG
int dn_poll(void);
int dn_ifinfo(int *out, int n);
int dn_socket(int kind);
int dn_bind(int s, int port);
int dn_close(int s);
int dn_sendto(int s, char *buf, int len, int ip, int port);
int dn_recvfrom(int s, char *buf, int len, int *ip, int *port);   // NET_AGAIN: none yet
int dn_recvfrom_until(int s, char *buf, int len, int *ip, int *port, int deadline);  // NET_TIMEDOUT
int dn_now(void);               // the machine's ms
void dn_sleep(int ms);          // the stack looked at meanwhile
char *dn_ipstr(int a, char *out);
int dn_dnsq(char *name, int server);
int dn_resolve(char *name);     // dotted, localhost, HOSTS (\NET\HOSTS, then the current directory's), the switch's machines, DNS; 0 none
// TCP (N3)
int dn_connect(int ip, int port, int ms);          // the socket, NET_REFUSED, NET_TIMEDOUT, -1
int dn_tcp_listen(int port, int backlog);          // the listener, -1
int dn_listen(int s, int backlog);
int dn_accept(int s, int *peer);                   // NET_AGAIN: none yet
int dn_accept_until(int l, int *peer, int deadline);
int dn_send(int s, char *buf, int len);            // bytes taken, 0 no room
int dn_send_all(int s, char *buf, int len);
int dn_recv(int s, char *buf, int len);            // NET_AGAIN none yet, 0 the end
int dn_recv_until(int s, char *buf, int len, int deadline);   // deadline 0: none
int dn_shutdown(int s);
int dn_state(int s, int *out);                     // NETST_WORDS
int dn_drain(int s, int ms);
// a connection read a line at a time (N4)
enum { DN_RDBUF = 2048, DN_LINE = 600 };
// rx: where the bytes come from, if not the socket's receive (FETCH's TLS:
// tls_read); it answers as dn_recv_until does. dn_rd_poll reads the socket.
struct dn_rd { int s, pos, len, end, ln; int (*rx)(void *ctx, char *buf, int len, int deadline); void *ctx; char b[DN_RDBUF]; char l[DN_LINE]; };
void dn_rd_init(struct dn_rd *r, int s);
void dn_rd_from(struct dn_rd *r, int (*rx)(void *, char *, int, int), void *ctx);
int dn_rd_line(struct dn_rd *r, char *line, int max, int deadline);   // length; -1 end, NET_TIMEDOUT, -3 too long
int dn_rd_read(struct dn_rd *r, char *buf, int len, int deadline);    // bytes, 0 end, NET_TIMEDOUT, -1
int dn_rd_poll(struct dn_rd *r, char *line, int max);   // never waits: a whole line's length, NET_AGAIN (a part kept), -1 end, -3 too long
// POSIX cksum
void dn_cksum_init(int *crc);
void dn_cksum_add(int *crc, char *p, int n);
int dn_cksum_end(int *crc, int len);
int dn_cksum_file(char *name, int *sum, int *len);
