/* This is a generated file, don't edit */

#define NUM_APPLETS 76
#define KNOWN_APPNAME_OFFSETS 4

const uint16_t applet_nameofs[] ALIGN2 = {
119,
223,
331,
};

const char applet_names[] ALIGN1 = ""
"addgroup" "\0"
"adduser" "\0"
"ash" "\0"
"awk" "\0"
"basename" "\0"
"cat" "\0"
"chgrp" "\0"
"chmod" "\0"
"chown" "\0"
"chpasswd" "\0"
"cmp" "\0"
"comm" "\0"
"cp" "\0"
"cryptpw" "\0"
"cut" "\0"
"delgroup" "\0"
"deluser" "\0"
"diff" "\0"
"dirname" "\0"
"echo" "\0"
"egrep" "\0"
"env" "\0"
"expr" "\0"
"false" "\0"
"fgrep" "\0"
"find" "\0"
"flock" "\0"
"ftpd" "\0"
"ftpget" "\0"
"ftpput" "\0"
"grep" "\0"
"groups" "\0"
"head" "\0"
"httpd" "\0"
"hush" "\0"
"id" "\0"
"install" "\0"
"ln" "\0"
"login" "\0"
"ls" "\0"
"mkdir" "\0"
"mkfifo" "\0"
"mktemp" "\0"
"mv" "\0"
"nc" "\0"
"nslookup" "\0"
"od" "\0"
"passwd" "\0"
"pgrep" "\0"
"pidof" "\0"
"ping" "\0"
"pkill" "\0"
"printf" "\0"
"ps" "\0"
"readlink" "\0"
"realpath" "\0"
"rm" "\0"
"rmdir" "\0"
"sed" "\0"
"sleep" "\0"
"sort" "\0"
"stat" "\0"
"tail" "\0"
"tcpsvd" "\0"
"tee" "\0"
"telnet" "\0"
"touch" "\0"
"tr" "\0"
"true" "\0"
"udpsvd" "\0"
"uname" "\0"
"uniq" "\0"
"wc" "\0"
"wget" "\0"
"whoami" "\0"
"xargs" "\0"
;

#define APPLET_NO_addgroup 0
#define APPLET_NO_adduser 1
#define APPLET_NO_ash 2
#define APPLET_NO_awk 3
#define APPLET_NO_basename 4
#define APPLET_NO_cat 5
#define APPLET_NO_chgrp 6
#define APPLET_NO_chmod 7
#define APPLET_NO_chown 8
#define APPLET_NO_chpasswd 9
#define APPLET_NO_cmp 10
#define APPLET_NO_comm 11
#define APPLET_NO_cp 12
#define APPLET_NO_cryptpw 13
#define APPLET_NO_cut 14
#define APPLET_NO_delgroup 15
#define APPLET_NO_deluser 16
#define APPLET_NO_diff 17
#define APPLET_NO_dirname 18
#define APPLET_NO_echo 19
#define APPLET_NO_egrep 20
#define APPLET_NO_env 21
#define APPLET_NO_expr 22
#define APPLET_NO_false 23
#define APPLET_NO_fgrep 24
#define APPLET_NO_find 25
#define APPLET_NO_flock 26
#define APPLET_NO_ftpd 27
#define APPLET_NO_ftpget 28
#define APPLET_NO_ftpput 29
#define APPLET_NO_grep 30
#define APPLET_NO_groups 31
#define APPLET_NO_head 32
#define APPLET_NO_httpd 33
#define APPLET_NO_hush 34
#define APPLET_NO_id 35
#define APPLET_NO_install 36
#define APPLET_NO_ln 37
#define APPLET_NO_login 38
#define APPLET_NO_ls 39
#define APPLET_NO_mkdir 40
#define APPLET_NO_mkfifo 41
#define APPLET_NO_mktemp 42
#define APPLET_NO_mv 43
#define APPLET_NO_nc 44
#define APPLET_NO_nslookup 45
#define APPLET_NO_od 46
#define APPLET_NO_passwd 47
#define APPLET_NO_pgrep 48
#define APPLET_NO_pidof 49
#define APPLET_NO_ping 50
#define APPLET_NO_pkill 51
#define APPLET_NO_printf 52
#define APPLET_NO_ps 53
#define APPLET_NO_readlink 54
#define APPLET_NO_realpath 55
#define APPLET_NO_rm 56
#define APPLET_NO_rmdir 57
#define APPLET_NO_sed 58
#define APPLET_NO_sleep 59
#define APPLET_NO_sort 60
#define APPLET_NO_stat 61
#define APPLET_NO_tail 62
#define APPLET_NO_tcpsvd 63
#define APPLET_NO_tee 64
#define APPLET_NO_telnet 65
#define APPLET_NO_touch 66
#define APPLET_NO_tr 67
#define APPLET_NO_true 68
#define APPLET_NO_udpsvd 69
#define APPLET_NO_uname 70
#define APPLET_NO_uniq 71
#define APPLET_NO_wc 72
#define APPLET_NO_wget 73
#define APPLET_NO_whoami 74
#define APPLET_NO_xargs 75

#ifndef SKIP_applet_main
int (*const applet_main[])(int argc, char **argv) = {
addgroup_main,
adduser_main,
ash_main,
awk_main,
basename_main,
cat_main,
chgrp_main,
chmod_main,
chown_main,
chpasswd_main,
cmp_main,
comm_main,
cp_main,
cryptpw_main,
cut_main,
deluser_main,
deluser_main,
diff_main,
dirname_main,
echo_main,
grep_main,
env_main,
expr_main,
false_main,
grep_main,
find_main,
flock_main,
ftpd_main,
ftpgetput_main,
ftpgetput_main,
grep_main,
id_main,
head_main,
httpd_main,
hush_main,
id_main,
install_main,
ln_main,
login_main,
ls_main,
mkdir_main,
mkfifo_main,
mktemp_main,
mv_main,
nc_main,
nslookup_main,
od_main,
passwd_main,
pgrep_main,
pidof_main,
ping_main,
pgrep_main,
printf_main,
ps_main,
readlink_main,
realpath_main,
rm_main,
rmdir_main,
sed_main,
sleep_main,
sort_main,
stat_main,
tail_main,
tcpudpsvd_main,
tee_main,
telnet_main,
touch_main,
tr_main,
true_main,
tcpudpsvd_main,
uname_main,
uniq_main,
wc_main,
wget_main,
whoami_main,
xargs_main,
};
#endif

const uint8_t applet_install_loc[] ALIGN1 = {
0x44,
0x31,
0x13,
0x11,
0x41,
0x33,
0x31,
0x43,
0x34,
0x13,
0x31,
0x13,
0x31,
0x43,
0x33,
0x31,
0x43,
0x31,
0x13,
0x11,
0x31,
0x11,
0x33,
0x33,
0x13,
0x31,
0x13,
0x33,
0x11,
0x11,
0x13,
0x33,
0x33,
0x31,
0x31,
0x31,
0x33,
0x33,
};
