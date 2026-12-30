// sys/sysinfo.h -- sysinfo(2), Linux's: what the system has been doing and
// what it has. C4IX's libc makes it from /proc/uptime, /proc/loadavg and
// /proc/meminfo (posix.c), for Busybox's uptime.
#ifndef _SYS_SYSINFO_H
#define _SYS_SYSINFO_H
#if defined(__cplusplus) && defined(__c4_gcc__)
extern "C" {
#endif

#define SI_LOAD_SHIFT 16

struct sysinfo {
    long uptime;                 // seconds since boot
    unsigned long loads[3];      // the load over 1, 5 and 15 minutes, times 1 << SI_LOAD_SHIFT
    unsigned long totalram;      // the heap, in mem_unit
    unsigned long freeram;       // ... what of it is free
    unsigned long sharedram;     // 0
    unsigned long bufferram;     // 0
    unsigned long totalswap;     // swap, in mem_unit
    unsigned long freeswap;
    unsigned short procs;        // the tasks, /proc/loadavg's count
    unsigned long totalhigh;     // 0
    unsigned long freehigh;      // 0
    unsigned int mem_unit;       // 1024: the counts are in KB
};

int sysinfo(struct sysinfo *info);

#if defined(__cplusplus) && defined(__c4_gcc__)
}
#endif
#endif
