/* c4ix/c4ix_sftp.h -- sftp-server's file positions and sizes whole, on
 * C4IX (docs/c4ix-ssh.md, S7); this tree's own, in c4ix/compat.c, called
 * by patch 0002. libc's off_t is the word: at 32 bits lseek, truncate and
 * ftruncate would cut a 64-bit SFTP offset to its low word. A position
 * past 2 GB goes to the kernel whole (SYS_LSEEK64, libc4ix's ulseek64),
 * which refuses one its build cannot keep; a size past 2 GB is refused,
 * EFBIG, as C4IX's RAM files are a word long. 0, or -1 with errno. */
#ifndef C4IX_SFTP_H
#define C4IX_SFTP_H 1
int c4ix_seek(int fd, u_int64_t off);
int c4ix_truncate(const char *path, u_int64_t size);
int c4ix_ftruncate(int fd, u_int64_t size);
/* An owner C4IX keeps: root's, uid and gid 0 (or -1, unchanged); any
 * other is refused, EPERM, where libc's chown takes it and changes
 * nothing, since C4IX has no users before U (patch 0003). */
int c4ix_chown(const char *path, uid_t uid, gid_t gid);
int c4ix_fchown(int fd, uid_t uid, gid_t gid);
#endif
