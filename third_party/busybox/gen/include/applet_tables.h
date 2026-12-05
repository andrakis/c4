/* This is a generated file, don't edit */

#define NUM_APPLETS 20
#define KNOWN_APPNAME_OFFSETS 0

const char applet_names[] ALIGN1 = ""
"cat" "\0"
"cp" "\0"
"echo" "\0"
"false" "\0"
"grep" "\0"
"head" "\0"
"httpd" "\0"
"hush" "\0"
"ls" "\0"
"mkdir" "\0"
"mv" "\0"
"nc" "\0"
"nslookup" "\0"
"ping" "\0"
"rm" "\0"
"tail" "\0"
"telnet" "\0"
"true" "\0"
"wc" "\0"
"wget" "\0"
;

#define APPLET_NO_cat 0
#define APPLET_NO_cp 1
#define APPLET_NO_echo 2
#define APPLET_NO_false 3
#define APPLET_NO_grep 4
#define APPLET_NO_head 5
#define APPLET_NO_httpd 6
#define APPLET_NO_hush 7
#define APPLET_NO_ls 8
#define APPLET_NO_mkdir 9
#define APPLET_NO_mv 10
#define APPLET_NO_nc 11
#define APPLET_NO_nslookup 12
#define APPLET_NO_ping 13
#define APPLET_NO_rm 14
#define APPLET_NO_tail 15
#define APPLET_NO_telnet 16
#define APPLET_NO_true 17
#define APPLET_NO_wc 18
#define APPLET_NO_wget 19

#ifndef SKIP_applet_main
int (*const applet_main[])(int argc, char **argv) = {
cat_main,
cp_main,
echo_main,
false_main,
grep_main,
head_main,
httpd_main,
hush_main,
ls_main,
mkdir_main,
mv_main,
nc_main,
nslookup_main,
ping_main,
rm_main,
tail_main,
telnet_main,
true_main,
wc_main,
wget_main,
};
#endif

const uint8_t applet_install_loc[] ALIGN1 = {
0x11,
0x11,
0x31,
0x14,
0x11,
0x31,
0x13,
0x31,
0x13,
0x33,
};
