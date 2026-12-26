/* This is a generated file, don't edit */

#define NUM_APPLETS 84
#define KNOWN_APPNAME_OFFSETS 4

const uint16_t applet_nameofs[] ALIGN2 = {
128,
243,
361,
};

const char applet_names[] ALIGN1 = ""
"addgroup" "\0"
"adduser" "\0"
"ar" "\0"
"ash" "\0"
"awk" "\0"
"basename" "\0"
"cat" "\0"
"chgrp" "\0"
"chmod" "\0"
"chown" "\0"
"chpasswd" "\0"
"clear" "\0"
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
"less" "\0"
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
"reset" "\0"
"rm" "\0"
"rmdir" "\0"
"sed" "\0"
"seq" "\0"
"sleep" "\0"
"sort" "\0"
"stat" "\0"
"stty" "\0"
"tail" "\0"
"tcpsvd" "\0"
"tee" "\0"
"telnet" "\0"
"timeout" "\0"
"touch" "\0"
"tr" "\0"
"true" "\0"
"udpsvd" "\0"
"uname" "\0"
"uniq" "\0"
"uptime" "\0"
"wc" "\0"
"wget" "\0"
"whoami" "\0"
"xargs" "\0"
;

#define APPLET_NO_addgroup 0
#define APPLET_NO_adduser 1
#define APPLET_NO_ar 2
#define APPLET_NO_ash 3
#define APPLET_NO_awk 4
#define APPLET_NO_basename 5
#define APPLET_NO_cat 6
#define APPLET_NO_chgrp 7
#define APPLET_NO_chmod 8
#define APPLET_NO_chown 9
#define APPLET_NO_chpasswd 10
#define APPLET_NO_clear 11
#define APPLET_NO_cmp 12
#define APPLET_NO_comm 13
#define APPLET_NO_cp 14
#define APPLET_NO_cryptpw 15
#define APPLET_NO_cut 16
#define APPLET_NO_delgroup 17
#define APPLET_NO_deluser 18
#define APPLET_NO_diff 19
#define APPLET_NO_dirname 20
#define APPLET_NO_echo 21
#define APPLET_NO_egrep 22
#define APPLET_NO_env 23
#define APPLET_NO_expr 24
#define APPLET_NO_false 25
#define APPLET_NO_fgrep 26
#define APPLET_NO_find 27
#define APPLET_NO_flock 28
#define APPLET_NO_ftpd 29
#define APPLET_NO_ftpget 30
#define APPLET_NO_ftpput 31
#define APPLET_NO_grep 32
#define APPLET_NO_groups 33
#define APPLET_NO_head 34
#define APPLET_NO_httpd 35
#define APPLET_NO_hush 36
#define APPLET_NO_id 37
#define APPLET_NO_install 38
#define APPLET_NO_less 39
#define APPLET_NO_ln 40
#define APPLET_NO_login 41
#define APPLET_NO_ls 42
#define APPLET_NO_mkdir 43
#define APPLET_NO_mkfifo 44
#define APPLET_NO_mktemp 45
#define APPLET_NO_mv 46
#define APPLET_NO_nc 47
#define APPLET_NO_nslookup 48
#define APPLET_NO_od 49
#define APPLET_NO_passwd 50
#define APPLET_NO_pgrep 51
#define APPLET_NO_pidof 52
#define APPLET_NO_ping 53
#define APPLET_NO_pkill 54
#define APPLET_NO_printf 55
#define APPLET_NO_ps 56
#define APPLET_NO_readlink 57
#define APPLET_NO_realpath 58
#define APPLET_NO_reset 59
#define APPLET_NO_rm 60
#define APPLET_NO_rmdir 61
#define APPLET_NO_sed 62
#define APPLET_NO_seq 63
#define APPLET_NO_sleep 64
#define APPLET_NO_sort 65
#define APPLET_NO_stat 66
#define APPLET_NO_stty 67
#define APPLET_NO_tail 68
#define APPLET_NO_tcpsvd 69
#define APPLET_NO_tee 70
#define APPLET_NO_telnet 71
#define APPLET_NO_timeout 72
#define APPLET_NO_touch 73
#define APPLET_NO_tr 74
#define APPLET_NO_true 75
#define APPLET_NO_udpsvd 76
#define APPLET_NO_uname 77
#define APPLET_NO_uniq 78
#define APPLET_NO_uptime 79
#define APPLET_NO_wc 80
#define APPLET_NO_wget 81
#define APPLET_NO_whoami 82
#define APPLET_NO_xargs 83

#ifndef SKIP_applet_main
int (*const applet_main[])(int argc, char **argv) = {
addgroup_main,
adduser_main,
ar_main,
ash_main,
awk_main,
basename_main,
cat_main,
chgrp_main,
chmod_main,
chown_main,
chpasswd_main,
clear_main,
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
less_main,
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
reset_main,
rm_main,
rmdir_main,
sed_main,
seq_main,
sleep_main,
sort_main,
stat_main,
stty_main,
tail_main,
tcpudpsvd_main,
tee_main,
telnet_main,
timeout_main,
touch_main,
tr_main,
true_main,
tcpudpsvd_main,
uname_main,
uniq_main,
uptime_main,
wc_main,
wget_main,
whoami_main,
xargs_main,
};
#endif

const uint8_t applet_install_loc[] ALIGN1 = {
0x44,
0x13,
0x33,
0x11,
0x11,
0x34,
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
0x33,
0x11,
0x11,
0x13,
0x31,
0x33,
0x33,
0x11,
0x33,
0x31,
0x33,
0x11,
0x31,
0x31,
0x11,
0x33,
0x33,
0x13,
0x13,
0x13,
0x33,
0x33,
0x33,
};
