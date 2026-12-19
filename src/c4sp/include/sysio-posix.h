// c4sp: sysio.h's calls on the host (the native build, which the tests
// run): POSIX descriptors and sockets. c4sp.c includes the system's
// headers before c4.h, which makes int a word.

int sio_read (int fd, char *buf, int n) {
	int k;
	if (fd == 1 || fd == 2) return -1;
	k = read(fd, buf, n);
	return k < 0 ? -1 : k;
}

int sio_write (int fd, char *buf, int n) {
	int k;
	// print's printf and these writes reach standard output in order
	fflush(stdout);
	while (n > 0) {
		k = write(fd, buf, n);
		if (k <= 0) return -1;
		buf = buf + k;
		n = n - k;
	}
	return 0;
}

char *sio_getenv (char *name) { return getenv(name); }

void sio_exit (int code) { fflush(stdout); exit(code); }

int sio_connect (char *host, int port) {
	struct addrinfo hints, *res, *r;
	char ps[16];
	int fd;
	memset(&hints, 0, sizeof(hints));
	hints.ai_family = AF_INET;
	hints.ai_socktype = SOCK_STREAM;
	snprintf(ps, sizeof(ps), "%ld", (long)port);
	if (getaddrinfo(host, ps, &hints, &res) != 0) return -1;
	fd = -1;
	r = res;
	while (r && fd < 0) {
		fd = socket(r->ai_family, r->ai_socktype, r->ai_protocol);
		if (fd >= 0 && connect(fd, r->ai_addr, r->ai_addrlen) != 0) { close(fd); fd = -1; }
		r = r->ai_next;
	}
	freeaddrinfo(res);
	return fd;
}

int sio_close (int fd) { return close(fd); }

int sio_listen (int port) {
	struct sockaddr_in a;
	int fd, one;
	if ((fd = socket(AF_INET, SOCK_STREAM, 0)) < 0) return -1;
	one = 1;
	setsockopt(fd, SOL_SOCKET, SO_REUSEADDR, &one, sizeof(one));
	memset(&a, 0, sizeof(a));
	a.sin_family = AF_INET;
	a.sin_port = htons(port);
	if (bind(fd, (struct sockaddr *)&a, sizeof(a)) != 0 || listen(fd, 8) != 0) { close(fd); return -1; }
	return fd;
}

int sio_accept (int fd) {
	int k;
	k = accept(fd, 0, 0);
	return k < 0 ? -1 : k;
}

void sio_sleep (int ms) { fflush(stdout); usleep(ms * 1000); }
