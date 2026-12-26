// ar.h -- an ar archive's layout, as POSIX's ar writes it (Busybox's ar
// on C4IX): the magic, then each member behind a header of fixed text
// fields, padded with spaces. Only a header: no libc function reads
// archives (make reads lib.a(member.o)'s times by it)

#ifndef __C4IX_AR_H
#define __C4IX_AR_H 1
#define ARMAG   "!<arch>\n"     // the file's first 8 bytes
#define SARMAG  8
#define ARFMAG  "`\n"           // each header's last 2
struct ar_hdr {
    char ar_name[16];           // the name, "/" ended (GNU) or space padded
    char ar_date[12];           // decimal seconds since 1970
    char ar_uid[6];
    char ar_gid[6];
    char ar_mode[8];            // octal
    char ar_size[10];           // decimal bytes, the header not counted
    char ar_fmag[2];            // ARFMAG
};
#endif
