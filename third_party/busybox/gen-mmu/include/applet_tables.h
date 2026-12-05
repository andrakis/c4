/* This is a generated file, don't edit */

#define NUM_APPLETS 6
#define KNOWN_APPNAME_OFFSETS 0

const char applet_names[] ALIGN1 = ""
"httpd" "\0"
"nc" "\0"
"nslookup" "\0"
"ping" "\0"
"telnet" "\0"
"wget" "\0"
;

#define APPLET_NO_httpd 0
#define APPLET_NO_nc 1
#define APPLET_NO_nslookup 2
#define APPLET_NO_ping 3
#define APPLET_NO_telnet 4
#define APPLET_NO_wget 5

#ifndef SKIP_applet_main
int (*const applet_main[])(int argc, char **argv) = {
httpd_main,
nc_main,
nslookup_main,
ping_main,
telnet_main,
wget_main,
};
#endif

const uint8_t applet_install_loc[] ALIGN1 = {
0x34,
0x13,
0x33,
};
