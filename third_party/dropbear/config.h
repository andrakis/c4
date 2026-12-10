/* config.h: Dropbear's configure results for C4IX, by hand (docs/c4ix-ssh.md).
 * Started from configure's output on the build host (glibc; --disable-zlib,
 * --disable-pam, --disable-syslog, --disable-lastlog, --disable-utmp,
 * --disable-utmpx, --disable-wtmp, --disable-wtmpx, --disable-loginfunc,
 * --disable-pututline, --disable-pututxline, --enable-bundled-libtom),
 * keeping only what src/c4ix/libc/include has. What it lacks, Dropbear's
 * compat.c and fake-rfc2553.c stand in for (strlcpy, strlcat, getusershell,
 * daemon, getaddrinfo's IPv6 structures).
 *
 * Random numbers come from getrandom, and the time from clock_gettime
 * (TLS0, docs/c4ix-tls.md). */

#define BUNDLED_LIBTOM 1
#define DISABLE_LASTLOG 1
#define DISABLE_PAM 1
#define DISABLE_PUTUTLINE 1
#define DISABLE_PUTUTXLINE 1
/* syslog is on: C4IX has no log daemon, and libc's syslog writes to the
 * program's standard error (posix.c); -E, which needs it, says the same
 * in Dropbear's own words (docs/c4ix-ssh.md, S2) */
/* S1's ptys (docs/c4ix-ssh.md): openpty in <pty.h>, the slave named by
 * ttyname, which sshpty.c's pty_allocate uses */
#define HAVE_OPENPTY 1
#define HAVE_PTY_H 1
#define DISABLE_UTMP 1
#define DISABLE_UTMPX 1
#define DISABLE_WTMP 1
#define DISABLE_WTMPX 1
#define DISABLE_ZLIB 1
#define DROPBEAR_FUZZ 0
#define DROPBEAR_PLUGIN 0

/* headers */
#define HAVE_CRYPT_H 1
#define HAVE_ENDIAN_H 1
#define HAVE_INTTYPES_H 1
#define HAVE_LIBGEN_H 1
#define HAVE_NETDB_H 1
#define HAVE_NETINET_IN_H 1
#define HAVE_NETINET_TCP_H 1
#define HAVE_PATHS_H 1
#define HAVE_SHADOW_H 1
#define HAVE_STDINT_H 1
#define HAVE_STDIO_H 1
#define HAVE_STDLIB_H 1
#define HAVE_STRINGS_H 1
#define HAVE_STRING_H 1
#define HAVE_SYS_PRCTL_H 1
#define HAVE_SYS_RANDOM_H 1
#define HAVE_SYS_SELECT_H 1
#define HAVE_SYS_SOCKET_H 1
#define HAVE_SYS_STAT_H 1
#define HAVE_SYS_TYPES_H 1
#define HAVE_SYS_WAIT_H 1
#define HAVE_UNISTD_H 1
#define STDC_HEADERS 1

/* functions */
#define HAVE_BASENAME 1
#define HAVE_CLEARENV 1
#define HAVE_CLOCK_GETTIME 1
#define HAVE_CRYPT 1
#define HAVE_FORK 1	/* under the MMU (docs/c4ix-fork.md); S2 decides NOMMU's way */
#define HAVE_FREEADDRINFO 1
#define HAVE_GAI_STRERROR 1
#define HAVE_GETADDRINFO 1
#define HAVE_GETGROUPLIST 1
#define HAVE_GETNAMEINFO 1
#define HAVE_GETRANDOM 1
#define HAVE_GETSPNAM 1
#define HAVE_PUTENV 1

/* types */
#define HAVE_STRUCT_ADDRINFO 1
#define HAVE_STRUCT_SOCKADDR_STORAGE 1
#define HAVE_STRUCT_SOCKADDR_STORAGE_SS_FAMILY 1
#define HAVE_UINT16_T 1
#define HAVE_UINT32_T 1
#define HAVE_UINT8_T 1

#define PACKAGE_BUGREPORT ""
#define PACKAGE_NAME ""
#define PACKAGE_STRING ""
#define PACKAGE_TARNAME ""
#define PACKAGE_URL ""
#define PACKAGE_VERSION ""
#define SELECT_TYPE_ARG1 int
#define SELECT_TYPE_ARG234 (fd_set *)
#define SELECT_TYPE_ARG5 (struct timeval *)
