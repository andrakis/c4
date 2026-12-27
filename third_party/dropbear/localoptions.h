/* localoptions.h: Dropbear's settings for C4IX (docs/c4ix-ssh.md).
 * Overrides src/default_options.h. The algorithms are the plan's set
 * only: curve25519-sha256, ed25519 host keys, chacha20-poly1305@openssh.com,
 * aes-ctr with hmac-sha2. No RSA, DSS, ECDSA, DH groups, SHA-1, CBC or GCM. */

/* Things C4IX lacks or the plan leaves out: X11, agent forwarding,
 * security keys (FIDO), PAM, the ssh config file. zlib and
 * utmp are configure's (--disable-zlib, --disable-utmp and the rest). */
#define DROPBEAR_X11FWD 0
#define DROPBEAR_SVR_AGENTFWD 0
#define DROPBEAR_CLI_AGENTFWD 0
#define DROPBEAR_SK_KEYS 0
#define DROPBEAR_SVR_PAM_AUTH 0
#define DROPBEAR_USE_SSH_CONFIG 0

/* S6: scp, and TCP forwarding (plan-ssh.md decision 7). The server takes
 * ssh -L (a login reaches what the machine reaches) and -R. Remote
 * forwards listen on loopback alone: dropbear runs without -a, so
 * svr-tcpfwd.c binds them to 127.0.0.1 whatever address the client asks
 * for, and C4IX's kernel gives a socket bound to 127.0.0.1 no connection
 * made to the LAN address (net.c tcp_listener). A key with
 * no-port-forwarding (or restrict) in authorized_keys is refused both.
 * dbclient forwards too. Unix-socket forwards are off: C4IX has no
 * AF_UNIX sockets. scp's client runs the client as /bin/dbclient, where
 * the images put it, not /usr/bin. */
#define DROPBEAR_SVR_LOCALTCPFWD 1
#define DROPBEAR_SVR_REMOTETCPFWD 1
#define DROPBEAR_CLI_LOCALTCPFWD 1
#define DROPBEAR_CLI_REMOTETCPFWD 1
#define DROPBEAR_SVR_LOCALSTREAMFWD 0
#define DROPBEAR_SVR_REMOTESTREAMFWD 0
#define DROPBEAR_SVR_PUBKEY_OPTIONS 1
#define DROPBEAR_PATH_SSH_PROGRAM "/bin/dbclient"

/* A command run over ssh (ssh HOST CMD: the login's shell runs sh -c CMD, which
 * keeps the PATH it is given) finds the games' programs as a login's prompt
 * does (docs/c4ix-design.md, "Variables and the environment"): /usr/games/bin
 * last, after upstream's directories, as Debian's sshd has /usr/games. So
 * ssh -t HOST tdoom plays, and ssh -t HOST doom starts the game. */
#define DEFAULT_PATH "/usr/bin:/bin:/usr/games/bin"
#define DEFAULT_ROOT_PATH "/usr/sbin:/usr/bin:/sbin:/bin:/usr/games/bin"

/* S7: a client's "sftp" subsystem runs OpenSSH's sftp-server
 * (third_party/openssh, tools/sftp-build.sh), which the images put in
 * /bin beside dropbearmulti. Dropbear runs it as it runs any command,
 * through the login's shell, so a forced command (command= in
 * authorized_keys) takes its place as it would any other's. */
#define DROPBEAR_SFTPSERVER 1
#define SFTPSERVER_PATH "/bin/sftp-server"

/* Users log in as themselves (plan-users.md U6): C4IX now has users
 * (U1-U4), so Dropbear's server, running as root, switches to the user it
 * authenticates -- svr-auth.c's svr_switch_user does setgid, initgroups and
 * setuid after the fork, in multiuser mode, whatever DROP_PRIVS is.  We keep
 * upstream's DROP_PRIVS (defaults to MULTIUSER, so on): it needs setresgid,
 * which U1's libc has (HAVE_SETRESGID below).  Its one extra job -- keeping a
 * utmp/wtmp group to write login records -- is dormant: C4IX has no "utmp"
 * group or wtmp yet (plan-users.md U8), so getgrnam("utmp") returns NULL and
 * Dropbear carries on without it. */
#define DROPBEAR_SVR_MULTIUSER 1
#define HAVE_SETRESGID 1

/* Host and user keys: ed25519 only */
#define DROPBEAR_RSA 0
#define DROPBEAR_RSA_SHA1 0
#define DROPBEAR_DSS 0
#define DROPBEAR_ECDSA 0
#define DROPBEAR_ED25519 1

/* Key exchange (S8, docs/c4ix-ssh.md): the post-quantum hybrids
 * mlkem768x25519-sha256 (OpenSSH 10's first choice) and
 * sntrup761x25519-sha512, and curve25519-sha256 for clients that have
 * neither (the client's order decides). Both KEMs need c4lc's -conforming
 * literals (0x80000000 is unsigned) and, at 64 bits, its exact int32_t
 * (c4lc-design 14.19). */
#define DROPBEAR_DH_GROUP1 0
#define DROPBEAR_DH_GROUP1_CLIENTONLY 0
#define DROPBEAR_DH_GROUP14_SHA1 0
#define DROPBEAR_DH_GROUP14_SHA256 0
#define DROPBEAR_DH_GROUP16 0
#define DROPBEAR_ECDH 0
#define DROPBEAR_CURVE25519 1
#define DROPBEAR_SNTRUP761 1
#define DROPBEAR_MLKEM768 1

/* Ciphers and MACs */
#define DROPBEAR_AES128 1
#define DROPBEAR_AES256 1
#define DROPBEAR_3DES 0
#define DROPBEAR_CHACHA20POLY1305 1
#define DROPBEAR_ENABLE_CTR_MODE 1
#define DROPBEAR_ENABLE_CBC_MODE 0
#define DROPBEAR_ENABLE_GCM_MODE 0
#define DROPBEAR_SHA1_HMAC 0
#define DROPBEAR_SHA1_96_HMAC 0
#define DROPBEAR_SHA2_256_HMAC 1
#define DROPBEAR_SHA2_512_HMAC 1

/* libtomcrypt in plain C: no inline assembly (tomcrypt_cfg.h reads this
 * after options.h has included this file) */
#define LTC_NO_ASM

/* BSD's short type names, which glibc's sys/types.h has and C4IX's libc
 * leaves to the programs that use them (bsdgames' c4bsd.h makes its own):
 * compat.c's getusershell wants u_int */
#ifdef __c4__
typedef unsigned char u_char;
typedef unsigned short u_short;
typedef unsigned int u_int;
typedef unsigned long u_long;
#endif

/* c4m is little-endian at both word sizes, which libtomcrypt cannot tell
 * from any compiler's macros (tomcrypt_cfg.h); c4lc gives the word size */
#ifdef __c4__
#define ENDIAN_LITTLE
#if __c4_word__ == 8
#define ENDIAN_64BITWORD
#else
#define ENDIAN_32BITWORD
#endif
#endif

/* `sshd on` (docs/c4ix-ssh.md, S3) starts `dropbear -p 22`, which forks
 * into the background. Its pid goes in /var/run, a folder only root writes
 * (patch 0008 makes it, and writes the file afresh): `sshd off` reads it and
 * kills that task. A RAM root's /var/run is never kept from one boot to the
 * next (persist.c); a disk's may be, and sshd checks the task is a Dropbear
 * of root's. Its log goes to a file (patch 0004): C4IX's syslog is standard
 * error, which daemon() makes /dev/null. /var/log is not kept either. */
#define DROPBEAR_PIDFILE "/var/run/dropbear.pid"
#define DROPBEAR_C4IX_LOG "/var/log/dropbear"

/* A slow password check makes a cheap denial of service (plan section 5) */
#define MAX_UNAUTH_CLIENTS 2
#define MAX_AUTH_TRIES 3
