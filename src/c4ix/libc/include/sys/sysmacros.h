// sys/sysmacros.h -- a device number's halves. C4IX's st_dev is a small
// number (libc.h's struct stat), and these are Linux's split of one.

#ifndef __C4IX_SYS_SYSMACROS_H
#define __C4IX_SYS_SYSMACROS_H 1

#define major(d) ((unsigned int)(((d) >> 8) & 4095))
#define minor(d) ((unsigned int)(((d) & 255) | (((d) >> 12) & 1048320)))
#define makedev(ma, mi) ((((ma) & 4095) << 8) | ((mi) & 255) | (((mi) & 1048320) << 12))

#endif
