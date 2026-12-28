/* third_party/opendoas/config.h
 *
 * C4IX build of OpenDoas 6.8.2 (plan-users.md U5, docs/c4ix-users.md).
 * Hand-written in place of ./configure's output: shadow authentication,
 * no PAM, timestamps (persist: plan-nonroot.md NR5) in /tmp/.doas, no
 * login_cap.  c4ix libc supplies setresuid/setresgid
 * (U1), initgroups, crypt and getspnam; the err(3) family comes from
 * c4ix/err.c; the remaining BSD helpers from libopenbsd.  parse.c was
 * generated once with byacc; see README.c4ix.
 */
#ifndef DOAS_CONFIG_H
#define DOAS_CONFIG_H

#include <string.h>

#define USE_SHADOW 1
#define DOAS_CONF "/etc/doas.conf"

/* persist (plan-nonroot.md NR5): a rule's `persist` remembers the password
   5 minutes, per login session (timestamp.c). /tmp is the RAM's on every
   C4IX, a --root disk's too, so a boot starts with none; the kernel makes
   /tmp/.doas, root's, 0700, at boot (vfs.c), before any user could. */
#define USE_TIMESTAMP 1
#define TIMESTAMP_DIR "/tmp/.doas"

/* c4ix libc provides these; keep openbsd.h's prototypes out of the way
   (err.c and libc own the definitions). */
#define HAVE_SETRESUID 1
#define HAVE_SETRESGID 1
#define HAVE_ERRC 1
#define HAVE_VERRC 1

/* c4ix has <crypt.h>; let shadow.c reach crypt(3) through it. */
#define HAVE_CRYPT_H 1

/* c4ix libc has no UID_MAX/GID_MAX (the "invalid id" sentinel doas tests
   a parsed id against); use the all-ones value, as Linux does. */
#ifndef UID_MAX
#define UID_MAX ((uid_t)-1)
#endif
#ifndef GID_MAX
#define GID_MAX ((gid_t)-1)
#endif

/* execvpe.c uses the legacy bcopy; c4ix libc has memmove. */
#define bcopy(s, d, n) memmove((d), (s), (n))

/* c4ix <limits.h> has no LINE_MAX (doas's config-line buffer); POSIX's
   minimum is 2048. */
#ifndef LINE_MAX
#define LINE_MAX 2048
#endif

/* The BSD u_int, used by env.c; c4ix <sys/types.h> lacks it, as Dropbear's
   localoptions.h finds. */
typedef unsigned int u_int;

/* Supplementary groups: C4IX keeps 32 (plan-users.md decision 6,
   _SC_NGROUPS_MAX); c4ix <limits.h> does not spell NGROUPS_MAX. */
#ifndef NGROUPS_MAX
#define NGROUPS_MAX 32
#endif

#endif /* DOAS_CONFIG_H */
