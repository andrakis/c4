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
int dn_recv_until(int s, char *buf, int len, int *ip, int *port, int deadline);  // NET_TIMEDOUT
int dn_now(void);               // the machine's ms
void dn_sleep(int ms);          // the stack looked at meanwhile
char *dn_ipstr(int a, char *out);
int dn_dnsq(char *name, int server);
int dn_resolve(char *name);     // dotted, localhost, the switch's machines, DNS; 0 none
