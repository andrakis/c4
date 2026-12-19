// c4sp: sysio.h's calls in C4IX (/bin/c4sp), over libc4ix: its write,
// environment and sockets (c4ix_net.h; a host's name as uresolve finds it:
// dotted, a machine on the hypervisor's switch, or DNS's). Reading is the
// machine's READ opcode, which C4IX serves on any descriptor.

int sio_read (int fd, char *buf, int n) {
	int k;
	if (fd == 1 || fd == 2) return -1;
	k = read(fd, buf, n);
	return k < 0 ? -1 : k;
}

int sio_write (int fd, char *buf, int n) {
	int k;
	while (n > 0) {
		k = write(fd, buf, n);
		if (k <= 0) return -1;
		buf = buf + k;
		n = n - k;
	}
	return 0;
}

char *sio_getenv (char *name) {
	char **e, *p, *q;
	if (!(e = uenviron())) return 0;
	while (*e) {
		p = *e; q = name;
		while (*q && *p == *q) { ++p; ++q; }
		if (!*q && *p == '=') return p + 1;
		++e;
	}
	return 0;
}

void sio_exit (int code) { exit(code); }

int sio_connect (char *host, int port) {
	int ip, fd;
	if (!(ip = uresolve(host))) return -1;
	if ((fd = usocket(SOCK_TCP)) < 0) return -1;
	if (uconnect(fd, ip, port) < 0) { uclose(fd); return -1; }
	return fd;
}

int sio_close (int fd) { return uclose(fd); }

int sio_listen (int port) {
	int fd;
	if ((fd = usocket(SOCK_TCP)) < 0) return -1;
	if (ubind(fd, port) < 0 || ulisten(fd, 8) < 0) { uclose(fd); return -1; }
	return fd;
}

int sio_accept (int fd) {
	int k;
	k = uaccept(fd, 0, 0);
	return k < 0 ? -1 : k;
}

void sio_sleep (int ms) { umsleep(ms); }
