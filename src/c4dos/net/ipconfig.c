// ipconfig.c -- IPCONFIG: IFCONFIG by its other name (the user's word,
// 2026-12-24: either should work). C4DOS has no links and its batch files
// take no %1, so this passes its own words on to IFCONFIG through DOS's
// exec (slot 19), as the prompt would run it, and answers its status.
// IFCONFIG takes Windows' /ALL, /RENEW and /RELEASE, so the two are one.

#include <stdio.h>
#include <string.h>

extern int *__c4dos_api;
enum { D_VERSION = 5, D_EXEC = 19, LINE = 256 };

int main(int argc, char **argv) {
    char line[LINE];
    int i, n, k;
    if (!__c4dos_api || __c4dos_api[D_VERSION] < 4 || !__c4dos_api[D_EXEC]) { printf("IPCONFIG: needs C4DOS\n"); return 1; }
    strcpy(line, "IFCONFIG");
    n = strlen(line);
    for (i = 1; i < argc; i++) {
        k = strlen(argv[i]);
        if (n + 1 + k >= LINE) { printf("IPCONFIG: the line is too long\n"); return 1; }
        line[n++] = ' ';
        strcpy(line + n, argv[i]);
        n += k;
    }
    return ((int (*)(char *))__c4dos_api[D_EXEC])(line);
}
