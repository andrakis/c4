// c4sp: io:, net: and json: -- a program's standard input and output, its
// environment, TCP connections, and JSON's string quoting, for Lisp that
// serves (the code engine's API handler, docs/codeengine.md M1.3).
//
//   (io:read-line)        the next line of standard input, its newline
//                         taken off; nil at the end
//   (io:read N)           N bytes of it (fewer at the end); nil at the end
//   (io:write X ...)      each written to standard output, a string as its
//                         bytes, anything else as print shows it; true
//   (io:getenv "NAME")    the variable's value, or nil
//   (io:exit N)           the program ends, N its status
//   (io:sleep MS)         MS milliseconds waited; true
//   (net:connect HOST PORT)  a TCP connection's descriptor, or false
//   (net:send FD S)       all of S's bytes sent: true, or false
//   (net:recv-line FD)    the next line, as io:read-line
//   (net:recv FD N)       N bytes, as io:read
//   (net:close FD)        true
//   (net:listen PORT)     a TCP socket listening on PORT (any address):
//                         its descriptor, or false
//   (net:accept FD)       the next connection to it, waited for: its
//                         descriptor, or false
//   (json:quote X)        X's bytes (its display form, if not a string) as
//                         a JSON string: quoted, " \ and control bytes
//                         escaped, the rest as they are (cedb's escaping)
//
// Written once, over a platform's few calls, which the file included
// before this one gives (c4sp.c picks it):
//   sysio-posix.h   the native build, for the host's tests
//   sysio-c4ix.h    /bin/c4sp in C4IX, over libc4ix
// The DOS image (c4sp.c4r) has none of these, and is as it was.
//
//   int   sio_read(int fd, char *buf, int n)    bytes, 0 at the end, -1 an error (waits)
//   int   sio_write(int fd, char *buf, int n)   0 when all are written, else -1
//   char *sio_getenv(char *name)                 or 0
//   void  sio_exit(int code)
//   int   sio_connect(char *host, int port)      a descriptor, or -1
//   int   sio_listen(int port)                   a listening socket, or -1
//   int   sio_accept(int fd)                     a connection, or -1 (waits)
//   void  sio_sleep(int ms)
//   int   sio_close(int fd)
//
// Each descriptor read by line keeps what it read past the line, so lines
// and counted reads mix (CE1: a head line, then a body of its length).

enum { SIO_N = 16, SIO_CHUNK = 4096 };

int   sio_fd[SIO_N];         // the descriptor a slot buffers, -1 none
char *sio_buf[SIO_N];
int   sio_len[SIO_N], sio_cap[SIO_N], sio_eof[SIO_N], sio_ready;

int sio_slot (int fd) {
	int i, free_;
	if (!sio_ready) {
		i = 0;
		while (i < SIO_N) { sio_fd[i] = -1; sio_buf[i] = 0; ++i; }
		sio_ready = 1;
	}
	free_ = -1;
	i = 0;
	while (i < SIO_N) {
		if (sio_fd[i] == fd) return i;
		if (sio_fd[i] < 0 && free_ < 0) free_ = i;
		++i;
	}
	if (free_ < 0) return -1;
	if (!sio_buf[free_] && !(sio_buf[free_] = malloc(SIO_CHUNK))) return -1;
	sio_fd[free_] = fd;
	sio_cap[free_] = SIO_CHUNK;
	sio_len[free_] = 0;
	sio_eof[free_] = 0;
	return free_;
}

void sio_drop (int fd) {
	int i;
	i = 0;
	while (sio_ready && i < SIO_N) {
		if (sio_fd[i] == fd) { sio_fd[i] = -1; sio_len[i] = 0; }
		++i;
	}
}

// slot K's buffer holding at least NEED more bytes' room: 0, or -1
int sio_room (int k, int need) {
	char *n;
	int c, i;
	if (sio_len[k] + need <= sio_cap[k]) return 0;
	c = sio_cap[k];
	while (sio_len[k] + need > c) c = c * 2;
	if (!(n = malloc(c))) return -1;
	i = 0;
	while (i < sio_len[k]) { n[i] = sio_buf[k][i]; ++i; }
	free(sio_buf[k]);
	sio_buf[k] = n;
	sio_cap[k] = c;
	return 0;
}

// one more read into slot K: bytes read, 0 at the end (or an error)
int sio_fill (int k) {
	int n;
	if (sio_eof[k]) return 0;
	if (sio_room(k, SIO_CHUNK)) return 0;
	n = sio_read(sio_fd[k], sio_buf[k] + sio_len[k], SIO_CHUNK);
	if (n <= 0) { sio_eof[k] = 1; return 0; }
	sio_len[k] = sio_len[k] + n;
	return n;
}

// the first N bytes of slot K as a string, taken out of it
int *sio_take (int k, int n, int skip) {
	int *x, i;
	x = mk_string_len(sio_buf[k], n);
	i = 0;
	while (n + skip + i < sio_len[k]) { sio_buf[k][i] = sio_buf[k][n + skip + i]; ++i; }
	sio_len[k] = sio_len[k] - n - skip;
	return x;
}

int *sio_line (int fd) {
	int k, i;
	if ((k = sio_slot(fd)) < 0) { c4sp_error("io: too many descriptors read at once"); return 0; }
	i = 0;
	while (1) {
		while (i < sio_len[k]) {
			if (sio_buf[k][i] == 10) return sio_take(k, i, 1);
			++i;
		}
		if (!sio_fill(k)) break;
	}
	if (!sio_len[k]) return 0;
	return sio_take(k, sio_len[k], 0);
}

int *sio_count (int fd, int *n) {
	int k, want;
	if (cell_type(n) != T_INT || n[CELL_A] < 0) { c4sp_error("io:read and net:recv need a count"); return 0; }
	want = n[CELL_A];
	if ((k = sio_slot(fd)) < 0) { c4sp_error("io: too many descriptors read at once"); return 0; }
	while (sio_len[k] < want && sio_fill(k)) {}
	if (!sio_len[k] && want) return 0;
	return sio_take(k, sio_len[k] < want ? sio_len[k] : want, 0);
}

// X written to FD: a string as its bytes, anything else as print shows it
int sio_put (int fd, int *x) {
	if (cell_type(x) == T_STRING) return sio_write(fd, (char *)x[CELL_A], x[CELL_B]);
	pr_reset();
	cell_write(x, 0);
	return sio_write(fd, pr_buf, pr_len);
}

int *sio_json (int *x) {
	char *s, *hx;
	int n, i, c;
	if (cell_type(x) == T_STRING) { s = (char *)x[CELL_A]; n = x[CELL_B]; }
	else {
		pr_reset();
		cell_write(x, 0);
		s = cs_strdup_len(pr_buf, pr_len);
		n = pr_len;
	}
	hx = "0123456789abcdef";
	pr_reset();
	pr_ch(34);
	i = 0;
	while (i < n) {
		c = s[i++] & 255;
		if (c == 34 || c == 92) { pr_ch(92); pr_ch(c); }
		else if (c == 10) { pr_ch(92); pr_ch('n'); }
		else if (c == 13) { pr_ch(92); pr_ch('r'); }
		else if (c == 9) { pr_ch(92); pr_ch('t'); }
		else if (c < 32) { pr_ch(92); pr_ch('u'); pr_ch('0'); pr_ch('0'); pr_ch(hx[c >> 4]); pr_ch(hx[c & 15]); }
		else pr_ch(c);
	}
	pr_ch(34);
	if (cell_type(x) != T_STRING) free(s);
	return mk_string_len(pr_buf, pr_len);
}

// a string argument as a NUL-ended copy (freed by the caller), or 0
char *sio_cstr (int *x, char *what) {
	if (cell_type(x) != T_STRING) { c4sp_error(what); return 0; }
	return cs_strdup_len((char *)x[CELL_A], x[CELL_B]);
}

int *sysio_call (int id, int *args) {
	int *a0, *a1, *x, fd;
	char *s, *v;
	a0 = car(args);
	a1 = list_index(args, 1);
	if (id == B_IO_READLINE) return sio_line(0);
	if (id == B_IO_READ) return sio_count(0, a0);
	if (id == B_IO_WRITE) {
		x = args;
		while (cell_type(x) == T_CONS) {
			if (sio_put(1, (int *)x[CELL_A])) return cell_false;
			x = (int *)x[CELL_B];
		}
		return cell_true;
	}
	if (id == B_IO_GETENV) {
		if (!(s = sio_cstr(a0, "io:getenv needs a name"))) return 0;
		v = sio_getenv(s);
		free(s);
		return v ? mk_string(v) : 0;
	}
	if (id == B_IO_EXIT) { sio_exit(cell_type(a0) == T_INT ? a0[CELL_A] : 0); return 0; }
	if (id == B_JSON_QUOTE) return sio_json(a0);
	if (id == B_NET_CONNECT) {
		if (cell_type(a1) != T_INT) { c4sp_error("net:connect needs a host and a port"); return 0; }
		if (!(s = sio_cstr(a0, "net:connect needs a host and a port"))) return 0;
		fd = sio_connect(s, a1[CELL_A]);
		free(s);
		if (fd < 0) return cell_false;
		sio_drop(fd);
		return mk_int(fd);
	}
	if (id == B_IO_SLEEP) {
		if (cell_type(a0) != T_INT) { c4sp_error("io:sleep needs milliseconds"); return 0; }
		sio_sleep(a0[CELL_A]);
		return cell_true;
	}
	if (id == B_NET_LISTEN) {
		if (cell_type(a0) != T_INT) { c4sp_error("net:listen needs a port"); return 0; }
		fd = sio_listen(a0[CELL_A]);
		return fd < 0 ? cell_false : mk_int(fd);
	}
	if (cell_type(a0) != T_INT) { c4sp_error("net: needs a connection's descriptor"); return 0; }
	fd = a0[CELL_A];
	if (id == B_NET_ACCEPT) {
		if ((fd = sio_accept(fd)) < 0) return cell_false;
		sio_drop(fd);
		return mk_int(fd);
	}
	if (id == B_NET_SEND) {
		if (cell_type(a1) != T_STRING) { c4sp_error("net:send needs a string"); return 0; }
		return bool_cell(!sio_write(fd, (char *)a1[CELL_A], a1[CELL_B]));
	}
	if (id == B_NET_RECVLINE) return sio_line(fd);
	if (id == B_NET_RECV) return sio_count(fd, a1);
	if (id == B_NET_CLOSE) { sio_drop(fd); sio_close(fd); return cell_true; }
	c4sp_error("unknown builtin");
	return 0;
}

void sysio_init (int *env) {
	stdlib_bind(env, "io:read-line", T_PROC, B_IO_READLINE);
	stdlib_bind(env, "io:read", T_PROC, B_IO_READ);
	stdlib_bind(env, "io:write", T_PROC, B_IO_WRITE);
	stdlib_bind(env, "io:getenv", T_PROC, B_IO_GETENV);
	stdlib_bind(env, "io:exit", T_PROC, B_IO_EXIT);
	stdlib_bind(env, "net:connect", T_PROC, B_NET_CONNECT);
	stdlib_bind(env, "net:send", T_PROC, B_NET_SEND);
	stdlib_bind(env, "net:recv-line", T_PROC, B_NET_RECVLINE);
	stdlib_bind(env, "net:recv", T_PROC, B_NET_RECV);
	stdlib_bind(env, "net:close", T_PROC, B_NET_CLOSE);
	stdlib_bind(env, "json:quote", T_PROC, B_JSON_QUOTE);
	stdlib_bind(env, "net:listen", T_PROC, B_NET_LISTEN);
	stdlib_bind(env, "net:accept", T_PROC, B_NET_ACCEPT);
	stdlib_bind(env, "io:sleep", T_PROC, B_IO_SLEEP);
}
