/* This is a generated file, don't edit */

#define NUM_APPLETS 2
#define KNOWN_APPNAME_OFFSETS 0

const char applet_names[] ALIGN1 = ""
"passwd" "\0"
"su" "\0"
;

#define APPLET_NO_passwd 0
#define APPLET_NO_su 1

#ifndef SKIP_applet_main
int (*const applet_main[])(int argc, char **argv) = {
passwd_main,
su_main,
};
#endif

const uint8_t applet_suid[] ALIGN1 = {
0x0a,
};

