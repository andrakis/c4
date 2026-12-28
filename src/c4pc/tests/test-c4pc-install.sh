#!/bin/bash
# test-c4pc-install.sh -- the installer's engine on two disks (make
# test-c4pc-install; plan-installer.md, docs/c4ix-install.md).
# One PC in QEMU with KVM, driven over COM1 (qser.py), the disks read back
# with debugfs:
#   hd0  1 GB, a partition table that is not C4IX's: never written
#   hd1  2 GB, blank: the one installed onto
#   1. the CD's 32-bit system: c4si --probe names both disks; answers
#      that name hd1 wrongly (its size, its model) are refused; a dry run
#      plans; then c4si -a installs some components (source=copy: from
#      the running system, not the CD's packages), two versions, the
#      SSH server on at boot, a hostname, the CD ejected; modes, a link and a FIFO as they
#      are in the running system; /bin/install is Busybox's (install -m,
#      install -d), as on Linux; its /etc/pkg.conf asks the CD, then the
#      public repository over https (@repo-after)
#   2. hd1 booted ALONE (its number hd0 now: the root found by its uuid):
#      the text entry its menu starts, the hostname, the components; a file
#      of the person's in /home and root's password are kept by ...
#      pkg repo --off, --https, --http: its public line out, back, then
#      plain http
#   2u. hd1 booted alone by UEFI (OVMF), as Hyper-V's Generation 2 boots
#      it: its partition 4 the EFI system partition (0xEF, the disc's
#      /boot/efi.img), GRUB's x86_64-efi build finding grub-efi.cfg on
#      partition 1, c4pc started by multiboot2; the same root and hostname
#   2b. hd1's recovery entry's boot (init --single): a root shell, /etc/rc
#      and so SSH not run
#   3. ... the 32-bit CD's c4si -u -y hd1 (partition 4 made someone else's
#      first: the table and its data come through as they are): the upgrade keeps them, the
#      menu's entries and default, and adds nothing left out before; /etc/shadow and
#      /root left open by an older install are closed
#      From the CD's packages: a disk that was copied gets their records, and
#      an account, a file in a game's directory and one in /vm stay; the
#      plain http pkg repo chose stays too
#   4. the CD's 64-bit system installs onto hd1 (reinstall: erased), menu=all:
#      every 64-bit entry offered, the text one first, the 64-bit hypervisor
#      both NAT and bridged; booted alone it is the 64-bit system; the CD,
#      then https in its pkg.conf
#   4b. hd1 reinstalled with the 64-bit bridged hypervisor its default
#      (repo=http://pkgs.jaithe.dev/: its pkg.conf's public line plain
#      http); the 64-bit CD's c4si -u -y -m short hd1 takes it for the
#      hypervisor's and keeps it first, and the plain http
#   5. setup, the text installer, its keys typed over COM1: hd1 (the
#      64-bit C4IX: Reinstall), nothing but SSH (on at boot), vi and Doom,
#      the short menu (the text entry, the desktop not ticked, and recovery),
#      the menu waiting 3 s, a hostname, hd1 typed
#   6. setup -u: Upgrade hd1, its hostname and menu (both entries) kept; SSH and Doom
#      unticked: taken off it
#   7. the desktop's installer (desktop --install, the display fitted), its
#      keys typed as each page waits (-k): a dry run of what it ticks
#      first (the desktop, not the hypervisor's tools), the wheel turned
#      past both lists' ends (they stop at their last rows); a dry run, Every entry in the
#      menu, then hd1 reinstalled with the desktop and Doom alone, the short
#      menu (the desktop entry and recovery), the menu waiting 3 s, a
#      hostname, "I understand" ticked
#   8. two systems on one disk (I6): the 32-bit CD's c4si puts the 64-bit
#      system beside its own (partition 3, from the 64-bit packages, the
#      hostname and SSH with it); one menu, both systems' entries, the
#      64-bit ones booting partition 3; booted alone it is the 64-bit
#      system, and the 32-bit one boots from partition 1; c4si -u upgrades
#      both, the menu as it was. Each system's desktop entry loads the
#      display's faces from its own /boot (plan-fonts), the text ones none
# hd0's bytes are the same at the end as at the start.
# Needs c4pc.elf, c4pcw64.elf, c4pc.iso, .c4pc/kernel/c4ix32.c4r,
# .c4pc/disk.tar, .c4pc/disk64/c4ix.c4r and .c4pc/disk64.tar (make
# c4pc.iso), QEMU with KVM, python3 and debugfs.
set -u
cd "$(dirname "$0")/../../.."
[ -f ~/opt/pctools/env.sh ] && . ~/opt/pctools/env.sh
Q=${QEMU:-$(command -v qemu-system-x86_64 || echo ~/opt/pctools/bin/qemu-system-x86_64)}
W=.c4pc/install; mkdir -p $W
fail=0
ok () { echo "  ok    $*"; }
bad () { echo "  FAIL  $*"; fail=1; }
for f in c4pc.elf c4pcw64.elf c4pc.iso .c4pc/kernel/c4ix32.c4r .c4pc/disk.tar .c4pc/disk64/c4ix.c4r .c4pc/disk64.tar; do
  [ -f $f ] || { echo "test-c4pc-install: $f is not built (make c4pc.iso)"; exit 1; }
done
. src/c4pc/tests/skip.sh
if [ ! -x "$Q" ] || [ ! -w /dev/kvm ]; then skip_all "the installer in QEMU (no qemu-system-x86_64 with KVM)"; fi
command -v debugfs > /dev/null || skip_all "the installer (no debugfs to read the disk)"
A=$W/hd0.img; B=$W/hd1.img
rm -f $A $B; truncate -s 1G $A; truncate -s 2G $B
# hd0: a table with a FAT32 partition and a Linux one, and bytes in them
python3 - "$A" <<'EOF'
import struct, sys
f = open(sys.argv[1], 'r+b')
mbr = bytearray(512)
mbr[440:444] = b'\x12\x34\x56\x78'
mbr[446:462] = bytes([0, 0, 0, 0, 0x0b, 0, 0, 0]) + struct.pack('<II', 2048, 409600)
mbr[462:478] = bytes([0, 0, 0, 0, 0x83, 0, 0, 0]) + struct.pack('<II', 411648, 409600)
mbr[510:512] = b'\x55\xaa'
f.write(mbr)
for lba in (2048, 2050, 411648, 411650):
    f.seek(lba * 512); f.write(b'not C4IX\'s: never to be written ' * 16)
EOF
sum0=$(md5sum < $A)

# one boot: NAME, how (cd32, cd64: the CD's system with both disks; disk:
# hd1 alone, as the PC's first), then qser's steps; the log $W/NAME.lf
boot () {
  local n=$1 how=$2; shift 2
  local k=()
  case $how in
    cd32) k=(-drive file=$A,format=raw,if=ide,index=0 -drive file=$B,format=raw,if=ide,index=1
             -drive file=c4pc.iso,media=cdrom,if=ide,index=2,readonly=on -kernel c4pc.elf
             -append "--mmu --no-store -- --no-top" -initrd ".c4pc/kernel/c4ix32.c4r,.c4pc/disk.tar drive") ;;
    cd64) k=(-drive file=$A,format=raw,if=ide,index=0 -drive file=$B,format=raw,if=ide,index=1
             -drive file=c4pc.iso,media=cdrom,if=ide,index=2,readonly=on -kernel c4pcw64.elf
             -append "--mmu --no-store -- --no-top" -initrd ".c4pc/disk64/c4ix.c4r,.c4pc/disk64.tar drive") ;;
    cd32g) k=(-drive file=$A,format=raw,if=ide,index=0 -drive file=$B,format=raw,if=ide,index=1
             -drive file=c4pc.iso,media=cdrom,if=ide,index=2,readonly=on -kernel c4pc.elf
             -append "--gui 1024x768 --mmu --no-store -- --no-top" -initrd ".c4pc/kernel/c4ix32.c4r,.c4pc/disk.tar drive") ;;
    disk) k=(-drive file=$B,format=raw,if=ide,index=0 -boot c) ;;
    diskefi) cp "$OVMF_VARS_" $W/vars.fd
             k=(-drive if=pflash,format=raw,readonly=on,file=$OVMF_CODE_ -drive if=pflash,format=raw,file=$W/vars.fd
                -drive file=$B,format=raw,if=ide,index=0) ;;
    rec) k=(-drive file=$B,format=raw,if=ide,index=0 -kernel c4pc.elf -append "--mmu -- --root hd0p1 --single" -initrd .c4pc/kernel/c4ix32.c4r) ;;
  esac
  rm -f $W/$n.sock $W/$n.txt
  # (512: the 32-bit disk archive GRUB loads beside c4pc is past 330 MB)
  local mem=${QEMU_MEM:-512}; [ $how = diskefi ] && mem=768
  timeout 1500 "$Q" -accel kvm -cpu host -smp 2 -m $mem -machine pc,vmport=off -display none -no-reboot \
    -nic user,model=e1000 -serial unix:$W/$n.sock,server=on,wait=off "${k[@]}" 2> $W/$n-qemu.err &
  local q=$!
  QSER_T=${QSER_T:-600} python3 src/c4pc/tests/qser.py $W/$n.sock $W/$n.txt "$@" > $W/$n-qser.out
  echo $? > $W/$n.st
  kill $q 2> /dev/null; wait $q 2> /dev/null
  tr -d '\r' < $W/$n.txt > $W/$n.lf
}
# hd1's partition 1 (its start from the MBR), read with debugfs
p1 () { python3 -c 'import sys,struct; b=open(sys.argv[1],"rb").read(512); print(struct.unpack("<I", b[446+8:446+12])[0])' $B; }
dfs () { debugfs -R "$1" "$B?offset=$(( $(p1) * 512 ))" 2> /dev/null; }
has () { dfs "stat $1" | grep -q "^Inode:"; }
# PATH a link to /usr/games/doom/doom.c4r: a symbolic one to it (the image's, as c4si
# copies it), or the same inode (a package's hard link), never a copy of its own
ino () { dfs "stat $1" | sed -n 's/^Inode: *\([0-9]*\).*/\1/p' | head -1; }
doomlink () {
  { dfs "stat $1" | grep -q "Type: symlink" && dfs "stat $1" | grep -q "/usr/games/doom/doom.c4r"; } ||
    { [ -n "$(ino $1)" ] && [ "$(ino $1)" = "$(ino /usr/games/doom/doom.c4r)" ]; }
}
# a menu's entries (its grub.cfg), a title a line
entries () { sed -n 's/^menuentry "\(.*\)" {$/\1/p' "$1"; }
# versions.txt's titles (or ids: FIELD) of WORD whose stanza has KEY: VALUE
# (offer: install ...), in its order, a line each; NOT a key it must not say yes to
vers () { python3 - src/c4pc/pc/versions.txt "$@" <<'PYEOF'
import sys
f, field, word, key, value = sys.argv[1:6]
nokey = sys.argv[6] if len(sys.argv) > 6 else None
cur, out = {}, []
for line in open(f).read().split('\n') + ['']:
    if line.startswith('#'): continue
    if not line.strip():
        if cur.get('word') == word and cur.get(key) == value and (not nokey or cur.get(nokey) != 'yes'): out.append(cur[field])
        cur = {}; continue
    if line.startswith(' '): continue
    k, _, v = line.partition(':'); cur[k] = v.strip()
print('\n'.join(out))
PYEOF
}
REC32=$(vers title 32 recovery yes); REC64=$(vers title 64 recovery yes)
TEXT32="C4IX on c4pc, text (MMU)"; DESK32="C4IX desktop, every processor (with games)"
# an answers file typed at the prompt, a line an echo
answers () {
  local f=$1; shift
  local s=("send:rm -f $f\\n" "sleep:1")
  for l in "$@"; do s+=("send:echo $l >> $f\\n" "sleep:1"); done
  printf '%s\n' "${s[@]}"
}

# ---- 1: the 32-bit CD: probe, refusals, a dry run, the install ----
mapfile -t ANS < <(answers /tmp/a "mode=install" "disk=hd1" "components=desktop ssh vi doom" "services=sshd" \
  "versions=text desktop" "default=text" "hostname=instone" "swap=256" "eject=1" "source=copy")
mapfile -t BAD1 < <(answers /tmp/b1 "mode=install" "disk=hd1" "disk_sectors=1234")
mapfile -t BAD2 < <(answers /tmp/b2 "mode=install" "disk=hd1" "disk_model=primary slave, NOT THIS ONE")
boot i32 cd32 "expect:c4ix-sh" "sleep:2" "send:mount cdrom\\n" "sleep:2" \
  "send:c4si --probe\\n" "expect:@version" "sleep:2" \
  "${BAD1[@]}" "send:c4si -a /tmp/b1\\n" "expect:its size differs" "sleep:1" \
  "${BAD2[@]}" "send:c4si -a /tmp/b2\\n" "expect:its model differs" "sleep:1" \
  "send:install -m 0750 /etc/passwd /etc/inst.txt\\n" "sleep:1" "send:install -d -m 0711 /etc/instdir/sub\\n" "sleep:1" \
  "send:echo m > /etc/six.txt\\n" "sleep:1" "send:chmod 640 /etc/six.txt\\n" "sleep:1" \
  "send:ln -s hostname /etc/alias\\n" "sleep:1" "send:mkfifo /etc/pipe\\n" "sleep:1" \
  "send:privtest as setup\\n" "sleep:2" "send:privtest as c4si --probe\\n" "sleep:2" "send:privtest as eject\\n" "sleep:2" \
  "send:privtest as hostcp /a /b\\n" "sleep:2" "send:privtest as pkg install doom\\n" "sleep:2" "send:privtest as pkg list\\n" "sleep:2" \
  "${ANS[@]}" "send:c4si -a /tmp/a --dry-run\\n" "expect:@plan install hd1" "sleep:1" \
  "send:c4si -a /tmp/a --progress\\n" "expect:@done" "sleep:2" \
  "send:shutdown\\n" "sleep:15"
[ "$(cat $W/i32.st)" = 0 ] && ok "1: the 32-bit install ran to its end" || bad "1: a step's answer never came ($(tail -2 $W/i32-qser.out))"
grep -aqE "^@disk hd0 2097152 rw,parts=2 other primary master, QEMU HARDDISK" $W/i32.lf && ok "1: --probe: hd0, its partitions not C4IX's" || bad "1: --probe's hd0: '$(grep -a '^@disk hd0' $W/i32.lf | head -1)'"
grep -aqE "^@disk hd1 4194304 rw,parts=0 none primary slave, QEMU HARDDISK" $W/i32.lf && ok "1: --probe: hd1, blank" || bad "1: --probe's hd1: '$(grep -a '^@disk hd1' $W/i32.lf | head -1)'"
grep -aqE "^@comp quake [0-9]+ [0-9]+" $W/i32.lf && ok "1: --probe: the components' sizes" || bad "1: --probe has no @comp quake"
grep -aqE "^@progress [0-9]+ [0-9]+ [0-9]+ /" $W/i32.lf && ok "1: --progress: the copy's progress" || bad "1: no @progress lines"
grep -aqx "@eject ok" $W/i32.lf && has /bin/eject && has /bin/mkfifo && ok "1: the CD ejected at the end; hd1 has /bin's last names (eject, mkfifo)" \
  || bad "1: the eject: '$(grep -a '^@eject' $W/i32.lf)', or /bin/eject or mkfifo is not on hd1"
grep -aq "^@error" $W/i32.lf && bad "1: an @error: '$(grep -a '^@error' $W/i32.lf | tail -1)'"
n=0; for t in setup c4si eject hostcp pkg; do grep -aq "^$t: only root may " $W/i32.lf && n=$((n + 1)) || echo "        $t did not say so"; done
[ $n = 5 ] && ! grep -aqiE 'page fault|killed by' $W/i32.lf && ok "1: setup, c4si, eject, hostcp and pkg tell a user that only root may" || bad "1: $n of 5 tools told a user only root may, or one faulted"
[ "$(md5sum < $A)" = "$sum0" ] && ok "1: hd0 is as it was, byte for byte" || bad "1: hd0 was written to"
has /bin/sh && has /usr/games/doom/doom.c4r && has /bin/vi && has /bin/dropbear && ok "1: hd1 has the system, Doom, vi and Dropbear" || bad "1: hd1 lacks one of /bin/sh, Doom, vi, Dropbear"
has /usr/games/quake || has /usr/src || has /bin/c4exporter && bad "1: hd1 has what was left out (Quake, the sources or c4exporter)" || ok "1: hd1 has not Quake, the sources, c4exporter"
dfs "stat /usr/games/bin/doom" | grep -q "Type: symlink" && dfs "stat /usr/games/bin/tdoom" | grep -q "Type: symlink" && doomlink /usr/games/bin/doom && doomlink /usr/games/bin/tdoom \
  && ok "1: /usr/games/bin/doom and tdoom are symbolic links to /usr/games/doom/doom.c4r, as the image has them" \
  || bad "1: /usr/games/bin/doom, tdoom: $(dfs 'stat /usr/games/bin/doom' | head -2 | tr '\n' ' ') / $(dfs 'stat /usr/games/bin/tdoom' | head -2 | tr '\n' ' ')"
dfs "cat /boot/grub/grub.cfg" > $W/menu1.cfg
head -1 $W/menu1.cfg | grep -qxF 'set default="C4IX on c4pc, text (MMU)"' && ok "1: the menu starts the text entry" || bad "1: the menu starts '$(head -1 $W/menu1.cfg)'"
[ "$(grep -c '^menuentry ' $W/menu1.cfg)" = 2 ] && ok "1: two entries, the versions chosen" || bad "1: $(grep -c '^menuentry ' $W/menu1.cfg) entries"
grep -qE 'multiboot /boot/c4pc.elf --mmu -- --root UUID=[0-9a-f]{8}-[0-9a-f]{4}-' $W/menu1.cfg && ok "1: the root by its uuid" || bad "1: the text entry's multiboot line: '$(grep -a multiboot $W/menu1.cfg | head -1)'"
dfs "cat /etc/rc" | grep -qx 'dropbear -p 22' && has /etc/dropbear/dropbear_ed25519_host_key && ok "1: SSH on at boot, its host key made" || bad "1: /etc/rc or the host key"
dfs "cat /etc/hostname" | grep -qx instone && ok "1: the hostname" || bad "1: /etc/hostname"
dfs "cat /etc/install.conf" | grep -qx 'versions=text desktop' && ok "1: /etc/install.conf" || bad "1: /etc/install.conf: '$(dfs 'cat /etc/install.conf' | grep versions)'"
dfs "cat /usr/lib/pkg/records/doom-32.files" | grep -q '^/usr/games/doom/doom.c4r [0-9]* -$' && dfs "cat /usr/lib/pkg/records/doom-32.pkg" | grep -qx 'name: doom-32' \
  && ok "1: the package records (doom-32)" || bad "1: /usr/lib/pkg/records/doom-32.*"
mode () { dfs "stat $1" | sed -n 's/.*Mode: *\([0-7]*\) .*/\1/p' | head -1; }
modes="$(mode /root) $(mode /etc/shadow) $(mode /tmp) $(mode /etc/six.txt) $(mode /bin/sh) $(mode /etc/passwd)"
[ "$modes" = "0700 0600 01777 0640 0755 0644" ] && ok "1: the files' modes (/root, /etc/shadow, /tmp, a file's own, a program's)" || bad "1: /root, /etc/shadow, /tmp, six.txt, /bin/sh, /etc/passwd are $modes"
[ "$(mode /bin/su) $(mode /bin/passwd)" = "04755 04755" ] && ok "1: su and passwd are setuid on the disk" || bad "1: /bin/su, /bin/passwd are $(mode /bin/su) $(mode /bin/passwd)"
dfs "stat /etc/alias" | grep -q "Type: symlink" && dfs "stat /etc/alias" | grep -q 'Fast link dest: "hostname"' && dfs "stat /etc/pipe" | grep -q "Type: FIFO" \
  && ok "1: a symbolic link is a link, a FIFO a FIFO" || bad "1: /etc/alias '$(dfs 'stat /etc/alias' | head -1)', /etc/pipe '$(dfs 'stat /etc/pipe' | head -1)'"
dfs "cat /etc/desktop.apps" | grep -q 'Games/Quake' && bad "1: the Go menu still has Quake" || ok "1: the Go menu has not Quake"
[ "$(mode /etc/inst.txt) $(mode /etc/instdir) $(mode /etc/instdir/sub)" = "0750 0755 0711" ] && [ -n "$(dfs 'cat /etc/inst.txt')" ] \
  && ok "1: /bin/install is Busybox's, as on Linux: install -m copies with a mode, install -d makes directories" || bad "1: install -m / -d: /etc/inst.txt, instdir, instdir/sub are $(mode /etc/inst.txt) $(mode /etc/instdir) $(mode /etc/instdir/sub)"
# a PC's disk asks the public repository too, after its own copy and the CD (2026-12-26:
# "default to the HTTPS source"): CONF's repo lines end NAME's, and say it once
pubconf () {
  local f=$1 last=$2
  [ "$(grep '^repo ' $f | tail -1)" = "repo $last" ] && grep -qx 'repo /mnt/c4pc/pkgs' $f && [ "$(grep -c '^repo https\?://pkgs.jaithe.dev' $f)" = 1 ]
}
dfs "cat /etc/pkg.conf" > $W/pkgconf1.txt
pubconf $W/pkgconf1.txt https://pkgs.jaithe.dev/ && grep -aqx "@repo-after https://pkgs.jaithe.dev/" $W/i32.lf \
  && ok "1: /etc/pkg.conf: the disk's and the CD's lines, then the public repository over https (@repo-after)" || bad "1: /etc/pkg.conf's repo lines: '$(grep '^repo ' $W/pkgconf1.txt | tr '\n' '|')', c4si: '$(grep -a '^@repo' $W/i32.lf)'"

# ---- 2: hd1 alone, the first disk now ----
boot d32 disk "expect:c4ix-sh" "sleep:5" \
  "send:cat /etc/hostname\\n" "expect:instone" "sleep:1" \
  "send:cat /proc/mounts\\n" "expect:hd0p1 / ext2" "sleep:1" \
  "send:echo ann:x:1000:1000::/home/ann:/bin/sh >> /etc/passwd\\n" "sleep:1" \
  "send:echo wad > /usr/games/doom/mine.wad\\n" "sleep:1" "send:mkdir /vm\\n" "sleep:1" "send:echo m > /vm/mine\\n" "sleep:1" \
  "send:echo /vm/mine 2 - >> /usr/lib/pkg/records/base-32.files\\n" "sleep:1" "send:echo /usr/games/doom/mine.wad 4 - >> /usr/lib/pkg/records/doom-32.files\\n" "sleep:1" \
  "send:echo mine > /home/mine.txt\\n" "sleep:1" "send:chmod 600 /home/mine.txt\\n" "sleep:1" \
  "send:chmod 644 /etc/shadow\\n" "sleep:1" "send:chmod 755 /root\\n" "sleep:1" \
  "send:pkg repo --off\\n" "expect:is not asked" "sleep:1" "send:pkg repo\\n" "expect:--https adds it" "sleep:1" \
  "send:pkg repo --https\\n" "expect:over https" "sleep:1" "send:pkg repo --http\\n" "expect:over plain http" "sleep:1" \
  "send:pkg repo\\n" "expect:(the public repository, plain http)" "sleep:1" "send:sync\\n" "sleep:3" \
  "send:shutdown\\n" "sleep:15"
[ "$(cat $W/d32.st)" = 0 ] && ok "2: hd1, booted alone as hd0, is its root (found by its uuid), with its hostname" || bad "2: a step's answer never came ($(tail -2 $W/d32-qser.out))"
dfs "cat /etc/pkg.conf" > $W/pkgconf2.txt
pubconf $W/pkgconf2.txt http://pkgs.jaithe.dev/ && grep -aqx "repo http://pkgs.jaithe.dev/   (the public repository, plain http)" $W/d32.lf \
  && grep -qx '# the public repository, plain http: chosen for speed (pkg repo --https: back to https)' $W/pkgconf2.txt && ! grep -q ': off' $W/pkgconf2.txt \
  && ok "2: pkg repo --off, --https, --http: the public line out, back, then plain http (after the CD's)" || bad "2: pkg repo: '$(tr '\n' '|' < $W/pkgconf2.txt)'"

# ---- 2u: hd1 alone by UEFI (OVMF): partition 4, GRUB's EFI build ----
t4=$(python3 -c 'import sys,struct; b=open(sys.argv[1],"rb").read(512); e=b[494:510]; print("%02x %d %d" % (e[4], struct.unpack("<I", e[8:12])[0], struct.unpack("<I", e[12:16])[0]))' $B)
read t4type t4at t4len <<< "$t4"
if [ "$t4type" = ef ] && [ -f .c4pc/efi/efiboot.img ]; then
  n=$(stat -c %s .c4pc/efi/efiboot.img)
  cmp -s -n $n .c4pc/efi/efiboot.img <(tail -c +$(( t4at * 512 + 1 )) $B) && ok "2u: partition 4 the EFI system partition (0xEF, $(( t4len / 2048 )) MB at sector $t4at): the disc's efi.img in it" || bad "2u: partition 4 is not the disc's efi.img"
else bad "2u: partition 4 not an EFI system partition ('$t4')"; fi
dfs "cat /boot/grub/grub-efi.cfg" > $W/grub-efi.cfg
grep -q "^ *multiboot2 " $W/grub-efi.cfg && ! grep -q "^ *multiboot " $W/grub-efi.cfg && grep -q "^ *module2 " $W/grub-efi.cfg && ok "2u: /boot/grub/grub-efi.cfg: grub.cfg with multiboot2 and module2" || bad "2u: grub-efi.cfg: $(grep -c . $W/grub-efi.cfg) lines, multiboot2 $(grep -c 'multiboot2 ' $W/grub-efi.cfg)"
OVMF_CODE_=${OVMF_CODE:-/usr/share/OVMF/OVMF_CODE_4M.fd} OVMF_VARS_=${OVMF_VARS:-/usr/share/OVMF/OVMF_VARS_4M.fd}
if [ -f "$OVMF_CODE_" ] && [ -f "$OVMF_VARS_" ]; then
  boot e32 diskefi "expect:c4ix-sh" "sleep:5" \
    "send:cat /etc/hostname\\n" "expect:instone" "sleep:1" \
    "send:cat /proc/mounts\\n" "expect:hd0p1 / ext2" "sleep:1" "send:shutdown\\n" "sleep:15"
  [ "$(cat $W/e32.st)" = 0 ] && ok "2u: hd1 alone by UEFI: its root by its uuid, its hostname" || bad "2u: the UEFI boot: ($(tail -2 $W/e32-qser.out); $(grep -a '^c4pc:' $W/e32.lf | head -2 | tr '\n' ' '))"
  grep -aq "^c4pc: started by multiboot2, on UEFI" $W/e32.lf && ok "2u: ... started by multiboot2, on UEFI" || bad "2u: not started by multiboot2 on UEFI"
  rm -f $W/vars.fd
else
  bad "2u: no OVMF ($OVMF_CODE_, $OVMF_VARS_): the UEFI boot not tried"
fi

# ---- 2b: the recovery entry's boot: init --single ----
boot r32 rec "expect:init: recovery (--single)" "expect:c4ix-sh" "sleep:5" \
  "send:ps\\n" "sleep:2" "send:cat /etc/shadow\\n" "expect:root:" "sleep:1" \
  "send:shutdown\\n" "sleep:15"
[ "$(cat $W/r32.st)" = 0 ] && ok "2b: --single: the recovery boot says so, a root shell (it reads /etc/shadow)" || bad "2b: the recovery boot: ($(tail -2 $W/r32-qser.out))"
grep -aq dropbear $W/r32.lf && bad "2b: /etc/rc ran in recovery (dropbear is running)" || ok "2b: /etc/rc not run: no SSH server"

# ---- 3: the upgrade keeps what is the person's ----
# ... and leaves partition 4 alone: made someone else's first (FAT32, 0x0c,
# a pattern in it), as on a disk from before c4si made an EFI system
# partition there; the table and the pattern must come through as they are
python3 - $B <<'PYEOF'
import sys
b = sys.argv[1]
with open(b, 'r+b') as f:
    s0 = bytearray(f.read(512))
    s0[494 + 4] = 0x0c
    f.seek(0); f.write(s0)
    at = int.from_bytes(s0[494 + 8:494 + 12], 'little')
    f.seek(at * 512); f.write(b'someone-elses-partition-4 ' * 2520)
PYEOF
tab0=$(python3 -c 'import sys,hashlib; f=open(sys.argv[1],"rb"); s=f.read(512); at=int.from_bytes(s[502:506],"little"); f.seek(at*512); print(s[446:510].hex(), hashlib.sha1(f.read(65536)).hexdigest())' $B)
boot u32 cd32 "expect:c4ix-sh" "sleep:2" "send:mount cdrom\\n" "sleep:2" \
  "send:c4si -u -y hd1\\n" "expect:c4si: upgraded" "sleep:2" \
  "send:shutdown\\n" "sleep:15"
[ "$(cat $W/u32.st)" = 0 ] && ok "3: c4si -u -y hd1 ran to its end" || bad "3: c4si -u stopped ($(tail -2 $W/u32-qser.out))"
tab1=$(python3 -c 'import sys,hashlib; f=open(sys.argv[1],"rb"); s=f.read(512); at=int.from_bytes(s[502:506],"little"); f.seek(at*512); print(s[446:510].hex(), hashlib.sha1(f.read(65536)).hexdigest())' $B)
[ "$tab0" = "$tab1" ] && ok "3: the upgrade left the partition table and someone else's partition 4 (FAT32, its first 64 KB) as they were" || bad "3: the upgrade changed the table or partition 4 (before $tab0, after $tab1)"
dfs "cat /home/mine.txt" | grep -qx mine && ok "3: /home's file kept" || bad "3: /home/mine.txt is gone"
modes="$(mode /root) $(mode /etc/shadow) $(mode /home/mine.txt)"
[ "$modes" = "0700 0600 0600" ] && ok "3: /root and /etc/shadow closed again, /home's file's mode kept" || bad "3: /root, /etc/shadow, /home/mine.txt are $modes"
dfs "cat /etc/hostname" | grep -qx instone && ok "3: /etc/hostname kept" || bad "3: /etc/hostname: '$(dfs 'cat /etc/hostname')'"
dfs "cat /boot/grub/grub.cfg" > $W/menu3.cfg
head -1 $W/menu3.cfg | grep -qxF 'set default="C4IX on c4pc, text (MMU)"' && ok "3: the menu's default kept" || bad "3: the upgraded menu starts '$(head -1 $W/menu3.cfg)'"
[ "$(entries $W/menu3.cfg)" = "$TEXT32
$DESK32" ] && ok "3: the menu's entries kept (text, desktop: install.conf's)" || bad "3: the upgraded menu's entries: '$(entries $W/menu3.cfg | tr '\n' '|')'"
dfs "cat /etc/passwd" | grep -q '^ann:x:1000' && dfs "cat /etc/passwd" | grep -q '^root:' && has /etc/shadow && has /etc/dropbear/dropbear_ed25519_host_key \
  && ok "3: the account added kept, /etc/shadow and the host key there" || bad "3: /etc/passwd: '$(dfs 'cat /etc/passwd' | tr '\n' ' ')', or /etc/shadow or the host key is gone"
has /usr/games/doom/mine.wad && has /vm/mine && ok "3: a person's files among the system's kept, though the old records list them (as an upgrade by copying left them)" || bad "3: /usr/games/doom/mine.wad or /vm/mine is gone"
dfs "cat /usr/lib/pkg/records/doom-32.files" | grep -qE '^/usr/games/doom/doom.c4r [0-9]+ [0-9a-f]{64}$' && has /usr/lib/pkg/records/doom-shareware.pkg && has /usr/games/doom/doom1.wad &&
  ! dfs "cat /usr/lib/pkg/records/base-32.pkg" | grep -q installed-by && ok "3: the packages' own records now (base-32, doom-32, doom-shareware)" || bad "3: /usr/lib/pkg/records: doom-32, doom-shareware or base-32 is not from the packages"
[ "$(mode /bin/sh) $(mode /usr/games/doom/doom.c4r)" = "0755 0755" ] && ok "3: the packages' programs are 0755" || bad "3: /bin/sh, doom.c4r are $(mode /bin/sh) $(mode /usr/games/doom/doom.c4r)"
has /usr/games/quake && bad "3: the upgrade added Quake, left out before" || ok "3: nothing left out before was added"
doomlink /usr/games/bin/doom && doomlink /usr/games/bin/tdoom && ok "3: /usr/games/bin/doom and tdoom are still links to doom.c4r (not copies)" \
  || bad "3: /usr/games/bin/doom, tdoom: $(dfs 'stat /usr/games/bin/doom' | head -2 | tr '\n' ' ') / doom.c4r inode $(ino /usr/games/doom/doom.c4r)"
dfs "cat /etc/pkg.conf" > $W/pkgconf3.txt
cmp -s $W/pkgconf2.txt $W/pkgconf3.txt && ok "3: /etc/pkg.conf kept: the plain http pkg repo --http chose" || bad "3: /etc/pkg.conf: '$(tr '\n' '|' < $W/pkgconf3.txt)'"
[ "$(md5sum < $A)" = "$sum0" ] && ok "3: hd0 is as it was" || bad "3: hd0 was written to"

# ---- 4: the 64-bit system over it ----
mapfile -t ANS64 < <(answers /tmp/a "mode=reinstall" "disk=hd1" "components=all" "menu=all" "default=text64" "swap=0")
boot i64 cd64 "expect:c4ix-sh" "sleep:2" "send:mount cdrom\\n" "sleep:2" \
  "${ANS64[@]}" "send:c4si -a /tmp/a --progress\\n" "expect:@done" "sleep:2" \
  "send:shutdown\\n" "sleep:15"
[ "$(cat $W/i64.st)" = 0 ] && ok "4: the 64-bit install ran to its end" || bad "4: a step's answer never came ($(tail -2 $W/i64-qser.out))"
dfs "cat /boot/grub/grub.cfg" > $W/menu4.cfg
[ "$(entries $W/menu4.cfg)" = "$(vers title 64 offer install)" ] && head -1 $W/menu4.cfg | grep -qxF 'set default="C4IX 64-bit, text (MMU)"' \
  && ok "4: menu=all: every 64-bit entry offered ($(entries $W/menu4.cfg | wc -l)), the text one first" || bad "4: menu=all's menu: '$(head -1 $W/menu4.cfg)', '$(entries $W/menu4.cfg | tr '\n' '|')'"
grep -qxF 'menuentry "C4IX 64-bit: C4PC hypervisor, the control on the LAN (bridged): the machines in /vm" {' $W/menu4.cfg &&
  grep -qE '^  multiboot /boot/c4pcw64.elf --gui \$c4pc_gui --hv --mmu --control-bridge -- --root UUID=[0-9a-f-]{36} --desktop --no-top -e vmd$' $W/menu4.cfg \
  && ok "4: ... the 64-bit bridged hypervisor among them (c4pcw64.elf --control-bridge)" || bad "4: no 64-bit bridged hypervisor entry"
boot d64 disk "expect:c4ix-sh" "sleep:5" "send:cat /proc/cpuinfo\\n" "expect:word size" "sleep:1" "send:shutdown\\n" "sleep:15"
grep -aqE "word size[^:]*: 64" $W/d64.lf && ok "4: hd1 boots the 64-bit system" || bad "4: '$(grep -a 'word size' $W/d64.lf | head -1)'"
dfs "cat /usr/lib/pkg/records/base-64.files" | grep -qE '^/bin/sh [0-9]+ [0-9a-f]{64}$' && ok "4: from the 64-bit packages" || bad "4: /usr/lib/pkg/records/base-64.files is not a package's"
has /home/mine.txt && bad "4: the reinstall kept /home (it erases)" || ok "4: the reinstall erased what was there"
dfs "cat /etc/pkg.conf" > $W/pkgconf4.txt
pubconf $W/pkgconf4.txt https://pkgs.jaithe.dev/ && grep -aqx "@repo-after https://pkgs.jaithe.dev/" $W/i64.lf \
  && ok "4: /etc/pkg.conf: the CD's line, then the public repository over https" || bad "4: /etc/pkg.conf's repo lines: '$(grep '^repo ' $W/pkgconf4.txt | tr '\n' '|')', c4si: '$(grep -a '^@repo' $W/i64.lf)'"
[ "$(md5sum < $A)" = "$sum0" ] && ok "4: hd0 is as it was" || bad "4: hd0 was written to"

# ---- 4b: an upgrade keeps a 64-bit hypervisor default ----
# hd1 reinstalled with the 64-bit bridged hypervisor its default, then
# c4si -u from the CD's plain 64-bit system: the disk's default is the
# hypervisor's by its version (hv: yes), not by its title's start
HV64B=$(vers title 64 bridged yes)
mapfile -t ANSHV < <(answers /tmp/h "mode=reinstall" "disk=hd1" "components=all" "services=hvweb" "versions=hv64-bridged recovery64" "default=hv64-bridged" "swap=0" "repo=http://pkgs.jaithe.dev/")
boot u64hv cd64 "expect:c4ix-sh" "sleep:2" "send:mount cdrom\\n" "sleep:2" \
  "${ANSHV[@]}" "send:c4si -a /tmp/h --progress\\n" "expect:@done" "sleep:2" \
  "send:c4si -u -y -m short hd1\\n" "expect:c4si: upgraded" "sleep:2" \
  "send:shutdown\\n" "sleep:15"
[ "$(cat $W/u64hv.st)" = 0 ] && ok "4b: the install and its upgrade ran to their ends" || bad "4b: a step's answer never came ($(tail -2 $W/u64hv-qser.out))"
grep -aqF "It boots the C4PC hypervisor first" $W/u64hv.lf && ok "4b: the upgrade knows the disk starts the 64-bit hypervisor" || bad "4b: the upgrade did not take the disk for the hypervisor's"
dfs "cat /boot/grub/grub.cfg" > $W/menu4b.cfg
[ "$(head -1 $W/menu4b.cfg)|$(entries $W/menu4b.cfg | tr '\n' '|')" = "set default=\"$HV64B\"|$HV64B|$REC64|" ] \
  && ok "4b: the 64-bit bridged hypervisor kept first, and recovery" || bad "4b: the menu: '$(head -1 $W/menu4b.cfg)', '$(entries $W/menu4b.cfg | tr '\n' '|')'"
# the web interface on at boot (plan-hvweb W6): c4si's line, hvweb -d, which makes its password at its first start
has /bin/hvweb && dfs "cat /etc/rc" | grep -qx "hvweb -d" && ok "4b: services=hvweb: /bin/hvweb, and hvweb -d in /etc/rc" || bad "4b: hvweb on at boot: '$(dfs "cat /etc/rc" | grep hvweb)'"
dfs "cat /etc/pkg.conf" > $W/pkgconf4b.txt
pubconf $W/pkgconf4b.txt http://pkgs.jaithe.dev/ && grep -aqx "@repo-after http://pkgs.jaithe.dev/" $W/u64hv.lf \
  && ok "4b: repo=http://pkgs.jaithe.dev/: the public line plain http, and the upgrade kept it" || bad "4b: /etc/pkg.conf's repo lines: '$(grep '^repo ' $W/pkgconf4b.txt | tr '\n' '|')', c4si: '$(grep -a '^@repo' $W/u64hv.lf | tr '\n' '|')'"

# ---- 5: setup, the keys typed over COM1 (c4tui's raw keys) ----
# The keys go ahead of the screens: setup reads them as each one asks
# (Welcome; Down to hd1, Reinstall; - none, then SSH and its "on at boot",
# vi and Doom by their letters; the versions as they are but the wait,
# 3 s; the account (plan-nonroot NR6): pat, Pat Test, a password twice,
# logging in by itself, the administrator by its password; the hostname,
# hd1 typed; Install; Esc at the end)
BS=$'\x7f'; TAB=$'\t'
boot s32 cd32 "expect:c4ix-sh" "sleep:2" "send:mount cdrom\\n" "sleep:2" \
  "send:setup\\n" "expect:Looking at this PC" \
  "send:\\r" "send:\\e[B\\r" "send:\\r" \
  "send:-ss \\e[B v dd \\r" \
  "send:${TAB}${TAB}\\e[D\\r" \
  "send:pat${TAB}Pat Test${TAB}Secret1${TAB}Secret1${TAB} ${TAB}${TAB}\\r" \
  "send:$BS$BS$BS$BS$BS$BS$BS$BS$BS$BS$BS${BS}setupone${TAB}${TAB}${TAB}hd1${TAB}\\r" \
  "send:\\e" "expect:setup: C4IX installed on hd1" "sleep:2" \
  "send:cat /tmp/setup.answers\\n" "sleep:2" \
  "send:shutdown\\n" "sleep:15"
[ "$(cat $W/s32.st)" = 0 ] && ok "5: setup ran to its end, the keys typed" || bad "5: setup did not finish ($(tail -2 $W/s32-qser.out))"
grep -aqx "components=base ssh vi doom" $W/s32.lf && ok "5: setup's answers: SSH, vi, Doom" || bad "5: setup's components: '$(grep -a '^components=' $W/s32.lf | tail -1)'"
grep -aqx "services=sshd" $W/s32.lf && grep -aqx "mode=reinstall" $W/s32.lf && ok "5: ... SSH on at boot, a reinstall" || bad "5: setup's services or mode"
[ "$(md5sum < $A)" = "$sum0" ] && ok "5: hd0 is as it was" || bad "5: hd0 was written to"
has /usr/games/doom/doom.c4r && has /bin/vi && has /bin/dropbear && ok "5: hd1 has Doom, vi, Dropbear" || bad "5: hd1 lacks Doom, vi or Dropbear"
# the account (plan-nonroot NR6): in the answers by its hash alone; on the disk
grep -aqx "user=pat" $W/s32.lf && grep -aqx "autologin=yes" $W/s32.lf && grep -aqx "admin=password" $W/s32.lf && grep -aq '^pwhash=\$5\$' $W/s32.lf \
  && ! grep -aq "Secret1" $W/s32.lf && ok "5: setup's answers: the account, its password's hash and not the password" || bad "5: setup's account answers"
dfs "cat /etc/passwd" | grep -qx "pat:x:1000:1000:Pat Test:/home/pat:/bin/sh" && ok "5: /etc/passwd: pat, 1000, her home and shell" || bad "5: /etc/passwd: '$(dfs 'cat /etc/passwd' | tr '\n' ' ')'"
dfs "cat /etc/shadow" | grep -qx 'root:\*:::::::' && dfs "cat /etc/shadow" | grep -q '^pat:\$5\$' && ok "5: /etc/shadow: root locked, pat's hash" || bad "5: /etc/shadow"
dfs "cat /etc/group" | grep -q '^wheel:x:10:.*pat' && dfs "cat /etc/group" | grep -qx 'pat:x:1000:' && ok "5: /etc/group: pat's own, and in wheel" || bad "5: /etc/group: '$(dfs 'cat /etc/group' | tr '\n' ' ')'"
dfs "cat /etc/doas.conf" | grep -qx 'permit persist :wheel' && [ "$(mode /etc/doas.conf)" = 0600 ] && ok "5: /etc/doas.conf: the wheel group by its password, 0600" || bad "5: /etc/doas.conf"
dfs "cat /etc/c4ix.conf" | grep -qx 'login on' && dfs "cat /etc/c4ix.conf" | grep -qx 'autologin pat' && ok "5: /etc/c4ix.conf: login on, autologin pat" || bad "5: /etc/c4ix.conf: '$(dfs 'cat /etc/c4ix.conf' | tr '\n' ' ')'"
[ "$(mode /home/pat)" = 0700 ] && dfs "stat /home/pat" | grep -q 'User:  1000' && ok "5: /home/pat: hers, 0700" || bad "5: /home/pat: $(mode /home/pat)"
has /bin/desktop || has /usr/games/quake || has /usr/src && bad "5: hd1 has what was left out (the desktop, Quake, the sources)" || ok "5: hd1 has not the desktop, Quake, the sources"
dfs "cat /boot/grub/grub.cfg" > $W/menu5.cfg
[ "$(entries $W/menu5.cfg)" = "$TEXT32
$REC32" ] && head -1 $W/menu5.cfg | grep -qxF 'set default="C4IX on c4pc, text (MMU)"' && ok "5: the short menu: the text entry (no desktop ticked) and recovery, exactly" || bad "5: the menu: '$(head -1 $W/menu5.cfg)', '$(entries $W/menu5.cfg | tr '\n' '|')'"
grep -aqx "versions=text recovery" $W/s32.lf && ok "5: setup's answers: versions=text recovery" || bad "5: setup's versions: '$(grep -a '^versions=' $W/s32.lf | tail -1)'"
grep -qE 'multiboot /boot/c4pc.elf --mmu -- --root UUID=[0-9a-f-]+ --single$' $W/menu5.cfg && ok "5: the recovery entry boots --single" || bad "5: the recovery entry: '$(grep -a single $W/menu5.cfg)'"
grep -qx 'set timeout=3' $W/menu5.cfg && ok "5: the menu waits 3 s" || bad "5: the menu's timeout: '$(grep timeout $W/menu5.cfg)'"
dfs "cat /etc/hostname" | grep -qx setupone && ok "5: the hostname typed" || bad "5: /etc/hostname: '$(dfs 'cat /etc/hostname')'"
modes="$(mode /root) $(mode /etc/shadow) $(mode /tmp) $(mode /bin/sh) $(mode /etc/passwd)"
[ "$modes" = "0700 0600 01777 0755 0644" ] && ok "5: the modes, from the packages (/root, /etc/shadow, /tmp, a program)" || bad "5: /root, /etc/shadow, /tmp, /bin/sh, /etc/passwd are $modes"
[ "$(mode /bin/su) $(mode /bin/passwd)" = "04755 04755" ] && ok "5: su and passwd are setuid, from the packages" || bad "5: /bin/su, /bin/passwd are $(mode /bin/su) $(mode /bin/passwd)"
has /usr/lib/pkg/records/doom-shareware.pkg && has /usr/games/doom/doom1.wad && ! has /usr/lib/pkg/records/quake-32.pkg && ok "5: Doom's data came with it; no record of what was left out" || bad "5: doom-shareware, doom1.wad or a quake-32 record"
dfs "cat /etc/rc" | grep -qx 'dropbear -p 22' && ok "5: SSH on at boot" || bad "5: /etc/rc has not SSH"

# ---- 6: setup -u: the Upgrade, every screen as it comes ----
boot u6 cd32 "expect:c4ix-sh" "sleep:2" "send:mount cdrom\\n" "sleep:2" \
  "send:setup -u\\n" "expect:Looking at this PC" \
  "send:\\r\\r\\r" "send:ss dd \\r\\r\\r" "send:\\e" "expect:setup: C4IX upgraded on hd1" "sleep:2" \
  "send:cat /tmp/setup.answers\\n" "sleep:2" \
  "send:shutdown\\n" "sleep:15"
[ "$(cat $W/u6.st)" = 0 ] && ok "6: setup -u upgraded hd1" || bad "6: setup -u did not finish ($(tail -2 $W/u6-qser.out))"
dfs "cat /etc/hostname" | grep -qx setupone && ok "6: the hostname kept" || bad "6: /etc/hostname: '$(dfs 'cat /etc/hostname')'"
dfs "cat /boot/grub/grub.cfg" > $W/menu6.cfg
head -1 $W/menu6.cfg | grep -qxF 'set default="C4IX on c4pc, text (MMU)"' && grep -qx 'set timeout=3' $W/menu6.cfg && ok "6: the menu's default and wait kept" || bad "6: the menu: '$(head -2 $W/menu6.cfg | tr '\n' ' ')'"
[ "$(entries $W/menu6.cfg)" = "$TEXT32
$REC32" ] && ok "6: the menu's entries kept (text, recovery)" || bad "6: the upgraded menu's entries: '$(entries $W/menu6.cfg | tr '\n' '|')'"
dfs "cat /etc/install.conf" | grep -qx 'mode=upgrade' && ok "6: /etc/install.conf says upgrade" || bad "6: /etc/install.conf"
grep -aqx "remove=ssh doom" $W/u6.lf && ok "6: setup's answers take SSH and Doom off" || bad "6: setup's remove: '$(grep -a '^remove=' $W/u6.lf | tail -1)'"
has /usr/games/doom/doom.c4r || has /usr/games/doom/doom1.wad || has /usr/games/bin/doom || has /usr/games/bin/tdoom || has /bin/dropbear || has /usr/lib/pkg/records/doom-32.pkg || has /usr/lib/pkg/records/doom-shareware.pkg && bad "6: Doom or Dropbear is on hd1 still" || ok "6: Doom, its data and Dropbear are off hd1"
has /bin/vi && has /bin/sh && ok "6: what stayed ticked stayed (vi)" || bad "6: /bin/vi or /bin/sh is gone"
dfs "cat /etc/rc" | grep -q dropbear && bad "6: /etc/rc starts the SSH server that is gone" || ok "6: /etc/rc no longer starts it"
has /usr/games/quake && bad "6: the upgrade added Quake" || ok "6: nothing added that was not ticked"
[ "$(md5sum < $A)" = "$sum0" ] && ok "6: hd0 is as it was" || bad "6: hd0 was written to"

# ---- 7: the desktop's installer, its keys typed (desktop --install -k) ----
# The pages' keys: Welcome; Down to hd1, R(einstall); - none, Desktop (its
# second D: the first is its group's), Sources unticked by hand (three Ss),
# Up to the compilers unticked, D to Doom; the boot menu as it is but the
# wait, 3 s (Tab Tab Left); the hostname over the CD's; then the dry run's
# Plan it, or Tab to "I understand" ticked, Tab on to the account (plan-
# nonroot NR6b: kim, a password twice) and Install; Esc closes it
# and, as -k asks, the desktop
# The dry run's boot page also Tabs on to the menu's entries, Right: Every entry.
K7='|}r|-dd sss{ d |~~<|############deskone'
K7A='|}r|-dd sss{ d |~~<~>|############deskone'
# A dry run first with the components as they come (the hypervisor's tools
# not ticked: no hypervisor here), the wheel turned down past the end of
# both lists, each notch saying where its list is then
K7D='|}r|______________________________|_______|############deskdef'
boot g7 cd32g "expect:c4ix-sh" "sleep:2" "send:privtest as desktop --install\\n" "expect:screen is another user" "sleep:2" "send:mount cdrom\\n" "sleep:2" \
  "send:desktop --install -n -k '$K7D|^'\\n" "expect:installer: planned on hd1" "expect:desktop: shut down" "sleep:2" \
  "send:echo ==def; cat /tmp/installer.answers; echo ==end\\n" "expect:==end" "sleep:1" \
  "send:desktop --install -n -k '$K7A|^'\\n" "expect:installer: planned on hd1" "expect:desktop: shut down" "sleep:2" \
  "send:cat /tmp/installer.answers\\n" "sleep:2" \
  "send:desktop --install -k '$K7~~~ ~kim~pass12~pass12|^'\\n" "expect:installer: C4IX installed on hd1" "expect:desktop: shut down" "sleep:2" \
  "send:shutdown\\n" "sleep:15"
[ "$(cat $W/g7.st)" = 0 ] && ok "7: the desktop's installer ran to its end, a dry run and an install" || bad "7: the desktop's installer did not finish ($(tail -2 $W/g7-qser.out))"
grep -aqx "mode=reinstall" $W/g7.lf && grep -aqx "components=base desktop doom" $W/g7.lf && grep -aqx "default=desktop" $W/g7.lf && grep -aqx "timeout=3" $W/g7.lf \
  && ok "7: the dry run's answers: a reinstall, the desktop and Doom, the desktop first, 3 s" || bad "7: the answers: '$(grep -a '^mode=\|^components=\|^default=\|^timeout=' $W/g7.lf | tr '\n' ' ')'"
# the wheel: never further than the last row at the list's bottom
awk '/^installer: wheel: rows/ { n++; if ($6 > $8 || $4 < 1) bad++ } END { exit !(n >= 30 && !bad) }' $W/g7.lf \
  && grep -a '^installer: wheel: rows' $W/g7.lf | sed -n 30p | awk '{ exit !($6 == $8) }' \
  && grep -a '^installer: wheel: rows' $W/g7.lf | tail -1 | awk '{ exit !($6 == $8) }' \
  && ok "7: the wheel stops with the lists' last rows at their bottoms ($(grep -a '^installer: wheel: rows' $W/g7.lf | sed -n 30p | cut -d' ' -f3-), $(grep -a '^installer: wheel: rows' $W/g7.lf | tail -1 | cut -d' ' -f3-))" \
  || bad "7: the wheel scrolled past a list's end: '$(grep -a '^installer: wheel: rows' $W/g7.lf | sed -n '1p;30p;$p' | tr '\n' '|')'"
sed -n '/^==def/,/^==end/p' $W/g7.lf > $W/def7.txt
grep -qa '^components=.*desktop' $W/def7.txt && ! grep -qa '^components=.*hypervisor' $W/def7.txt \
  && ok "7: by default the desktop, without the hypervisor's tools ($(grep -a '^components=' $W/def7.txt))" \
  || bad "7: the default components: '$(grep -a '^components=' $W/def7.txt)'"
ALL7="versions=$(vers id 32 offer install hv | tr '\n' ' ' | sed 's/ $//')"
grep -aqxF "$ALL7" $W/g7.lf && ok "7: Every entry: $ALL7 (not the hypervisor's: its tools not ticked)" || bad "7: Every entry's answers: '$(grep -a '^versions=' $W/g7.lf | head -1)', not '$ALL7'"
[ "$(md5sum < $A)" = "$sum0" ] && ok "7: hd0 is as it was" || bad "7: hd0 was written to"
has /bin/desktop && has /usr/games/doom/doom.c4r && has /usr/lib/pkg/records/desktop-32.pkg && ok "7: hd1 has the desktop and Doom" || bad "7: hd1 lacks the desktop or Doom"
has /bin/vi || has /bin/dropbear || has /usr/src || has /usr/games/quake && bad "7: hd1 has what was left out (vi, Dropbear, the sources, Quake)" || ok "7: hd1 has not vi, Dropbear, the sources, Quake"
dfs "cat /etc/install.conf" > $W/conf7.txt
grep -qx "components=base desktop doom" $W/conf7.txt && grep -qx "default=desktop" $W/conf7.txt && grep -qx "timeout=3" $W/conf7.txt \
  && ok "7: /etc/install.conf: the desktop and Doom, the desktop first, 3 s" || bad "7: /etc/install.conf: '$(tr '\n' ' ' < $W/conf7.txt)'"
dfs "cat /boot/grub/grub.cfg" > $W/menu7.cfg
[ "$(entries $W/menu7.cfg)" = "$DESK32
$REC32" ] && head -1 $W/menu7.cfg | grep -qxF "set default=\"$DESK32\"" && ok "7: the short menu: the desktop entry and recovery, exactly" || bad "7: the menu: '$(head -1 $W/menu7.cfg)', '$(entries $W/menu7.cfg | tr '\n' '|')'"
dfs "cat /etc/hostname" | grep -qx deskone && ok "7: the hostname typed" || bad "7: /etc/hostname: '$(dfs 'cat /etc/hostname')'"
# the account typed on the Confirm page (NR6b)
dfs "cat /etc/passwd" | grep -q "^kim:x:1000:1000:" && dfs "cat /etc/shadow" | grep -q '^kim:\$5\$' && dfs "cat /etc/group" | grep -q '^wheel:x:10:.*kim' \
  && dfs "cat /etc/c4ix.conf" | grep -qx 'login on' && ! dfs "cat /etc/c4ix.conf" | grep -q autologin && [ "$(mode /home/kim)" = 0700 ] \
  && ok "7: the account typed: kim, her hash, in wheel, login on (no autologin), her home 0700" || bad "7: the account: '$(dfs 'cat /etc/passwd' | grep kim)', '$(dfs 'cat /etc/c4ix.conf' | tr '\n' ' ')'"

# ---- 8: two systems on one disk (I6) ----
# The 32-bit CD's c4si: --probe offers the 64-bit system beside (@other,
# its versions); the answers tick a version of each word, the 64-bit text
# entry first. The dry run plans partition 3; the install puts the 64-bit
# system there from its packages, with the hostname and the users. Booted
# alone, GRUB's default is the 64-bit system from partition 3; the 32-bit
# one boots from partition 1 too (QEMU -kernel, --root hd0p1). Then the
# 32-bit CD's c4si -u: both upgraded, the menu as it was
p3 () { python3 -c 'import sys,struct; b=open(sys.argv[1],"rb").read(512); print(struct.unpack("<I", b[478+8:478+12])[0])' $B; }
dfs3 () { debugfs -R "$1" "$B?offset=$(( $(p3) * 512 ))" 2> /dev/null; }
TEXT64=$(vers title 64 id text64); DESK64=$(vers title 64 id desktop64)
mapfile -t ANS2 < <(answers /tmp/t "mode=reinstall" "disk=hd1" "components=vi ssh" "services=sshd" \
  "versions=text recovery text64 recovery64 desktop desktop64" "default=text64" "hostname=twosys" "swap=256" "timeout=0")
boot two cd32 "expect:c4ix-sh" "sleep:2" "send:mount cdrom\\n" "sleep:2" \
  "send:c4si --probe\\n" "expect:@other" "sleep:2" \
  "${ANS2[@]}" "send:c4si -a /tmp/t --dry-run\\n" "expect:@plan install hd1" "sleep:1" \
  "send:c4si -a /tmp/t --progress\\n" "expect:@done" "sleep:2" \
  "send:shutdown\\n" "sleep:15"
[ "$(cat $W/two.st)" = 0 ] && ok "8: the install of two systems ran to its end" || bad "8: a step's answer never came ($(tail -2 $W/two-qser.out))"
grep -aqE "^@other 64 [0-9]+$" $W/two.lf && grep -aqx "@version text64 1" $W/two.lf && ok "8: --probe: the 64-bit system can go beside (@other 64, its versions)" || bad "8: --probe: '$(grep -a '^@other\|^@version text64' $W/two.lf | tr '\n' '|')'"
grep -aqE "^@plan install hd1 .* p3 [0-9]+ kb3 [0-9]+ word3 64$" $W/two.lf && ok "8: the dry run plans partition 3 ($(grep -ao 'p3 [0-9]* kb3 [0-9]*' $W/two.lf | head -1))" || bad "8: the plan: '$(grep -a '^@plan' $W/two.lf | head -1)'"
grep -aq "^@step copy the 64-bit system beside it, " $W/two.lf && grep -aqE "^@done [0-9]+ [0-9]+ hd1$" $W/two.lf && ! grep -aq "^@error" $W/two.lf \
  && ok "8: c4si put the 64-bit system beside it" || bad "8: the install: '$(grep -a '^@step copy\|^@error' $W/two.lf | tr '\n' '|')'"
awk '/^@progress/ { if ($2 < last) bad = 1; last = $2 } END { exit bad }' $W/two.lf && ok "8: the progress never goes back across the two systems" || bad "8: the progress went back"
python3 -c 'import sys; b=open(sys.argv[1],"rb").read(512); t=b[478+4]; print("ok" if t == 0x83 else "type %x" % t)' $B | grep -qx ok \
  && ok "8: partition 3, ext2, after the swap" || bad "8: partition 3's type"
dfs "cat /boot/grub/grub.cfg" > $W/menu8.cfg
[ "$(entries $W/menu8.cfg)" = "$TEXT32
$REC32
$TEXT64
$REC64
$DESK32
$DESK64" ] && head -1 $W/menu8.cfg | grep -qxF "set default=\"$TEXT64\"" && ok "8: one menu, both systems' entries, the 64-bit text one first" || bad "8: the menu: '$(head -1 $W/menu8.cfg)', '$(entries $W/menu8.cfg | tr '\n' '|')'"
u3=$(dfs3 "stats" | sed -n 's/^Filesystem UUID: *//p')
# fonts N TITLE LINE: entry TITLE of menu N has LINE
fonts () { sed -n "/^menuentry \"$2\" {\$/,/^}/p" $1 | grep -qxF "$3"; }
fonts $W/menu8.cfg "$DESK32" "  module /boot/c4fonts.tar c4fonts.tar fonts" && fonts $W/menu8.cfg "$DESK64" "  module (hd0,msdos3)/boot/c4fonts.tar c4fonts.tar fonts" &&
  [ "$(grep -c c4fonts.tar $W/menu8.cfg)" = 2 ] && dfs "stat /boot/c4fonts.tar" | grep -q "^Inode:" && dfs3 "stat /boot/c4fonts.tar" | grep -q "^Inode:" &&
  ok "8: the faces in both systems' /boot, both desktop entries loading their own (the text ones none)" || bad "8: the faces: '$(grep -n 'c4fonts\|^menuentry' $W/menu8.cfg | tr '\n' '|')'"
dfs "cat /boot/grub/grub-efi.cfg" > $W/menu8e.cfg
[ "$(grep -c '^  module2 .*/boot/c4fonts.tar c4fonts.tar fonts$' $W/menu8e.cfg)" = 2 ] && ok "8: UEFI's menu loads them in both too" || bad "8: grub-efi.cfg: '$(grep -n c4fonts $W/menu8e.cfg | tr '\n' '|')'"
grep -qE "^  multiboot \(hd0,msdos3\)/boot/c4pcw64.elf .*--root UUID=$u3( |$)" $W/menu8.cfg && grep -qE "^  module \(hd0,msdos3\)/boot/" $W/menu8.cfg \
  && ok "8: the 64-bit entries boot partition 3's /boot, / its uuid" || bad "8: the 64-bit entries: '$(grep -a 'msdos3' $W/menu8.cfg | head -2 | tr '\n' '|')' (p3's uuid $u3)"
dfs "cat /etc/install.conf" | grep -qx "other=64 UUID=$u3" && ok "8: /etc/install.conf says the 64-bit system is beside it" || bad "8: /etc/install.conf: '$(dfs 'cat /etc/install.conf' | grep '^other')'"
dfs3 "cat /usr/lib/pkg/records/base-64.files" | grep -qE '^/bin/sh [0-9]+ [0-9a-f]{64}$' && dfs3 "stat /bin/vi" | grep -q "^Inode:" && dfs3 "stat /bin/dropbear" | grep -q "^Inode:" \
  && ok "8: partition 3: the 64-bit packages of what was chosen (vi, Dropbear)" || bad "8: partition 3's records or programs"
dfs3 "stat /boot/c4pcw64.elf" | grep -q "^Inode:" && dfs3 "cat /etc/hostname" | grep -qx twosys && dfs3 "cat /etc/rc" | grep -qx 'dropbear -p 22' \
  && ok "8: partition 3: its c4pc, the hostname, SSH on at boot" || bad "8: partition 3's /boot or /etc"
has /usr/lib/pkg/records/base-32.pkg && ! has /usr/lib/pkg/records/base-64.pkg && ok "8: partition 1 the 32-bit system's alone" || bad "8: partition 1's records"
for p in 1 3; do
  o=$(( $([ $p = 1 ] && p1 || p3) * 512 ))
  dd if=$B of=$W/p$p.img bs=512 skip=$((o / 512)) count=$(python3 -c 'import sys,struct; b=open(sys.argv[1],"rb").read(512); print(struct.unpack("<I", b[446+16*('$p'-1)+12:446+16*('$p'-1)+16])[0])' $B) status=none
  e2fsck -fn $W/p$p.img > $W/fsck8-$p.txt 2>&1 && ok "8: e2fsck: partition $p clean" || bad "8: e2fsck partition $p: $(tail -2 $W/fsck8-$p.txt | tr '\n' ' ')"
  rm -f $W/p$p.img
done
boot d8 disk "expect:c4ix-sh" "sleep:5" "send:cat /proc/cpuinfo\\n" "expect:word size" "sleep:1" "send:ls /usr/lib/pkg/records\\n" "sleep:2" "send:shutdown\\n" "sleep:15"
grep -aqE "word size[^:]*: 64" $W/d8.lf && grep -aq "base-64.pkg" $W/d8.lf && ok "8: booted alone, GRUB's default: the 64-bit system, from partition 3" || bad "8: the disk's boot: '$(grep -a 'word size' $W/d8.lf | head -1)'"
boot r8 rec "expect:c4ix-sh" "sleep:5" "send:ls /usr/lib/pkg/records\\n" "sleep:2" "send:cat /etc/hostname\\n" "sleep:1" "send:shutdown\\n" "sleep:15"
grep -aq "base-32.pkg" $W/r8.lf && grep -aqx "twosys" $W/r8.lf && ok "8: the 32-bit system boots from partition 1 beside it" || bad "8: partition 1's boot ($(tail -2 $W/r8-qser.out))"
boot u8 cd32 "expect:c4ix-sh" "sleep:2" "send:mount cdrom\\n" "sleep:2" \
  "send:c4si -u -y hd1\\n" "expect:c4si: upgraded" "sleep:2" "send:shutdown\\n" "sleep:15"
grep -aq "c4si: the 64-bit system beside it, " $W/u8.lf && grep -aq "c4si: upgraded" $W/u8.lf && ok "8: c4si -u: both systems upgraded" || bad "8: the upgrade: '$(grep -a '^c4si: ' $W/u8.lf | tail -4 | tr '\n' '|')'"
# decision 11 (plan-nonroot): hd1 has root alone now; an upgrade given an
# account adds it, root's password as it was
mapfile -t ANS11 < <(answers /tmp/u "mode=upgrade" "disk=hd1" "components=vi ssh" "user=ivy" \
  "'pwhash=\$5\$abcdefgh\$hY.91LYqgq8O04jXKc4WJcPTdpnpXWBlLdraEmLs3g5'" "autologin=no" "admin=nopass")
root8=$(dfs "cat /etc/shadow" | grep '^root:')
boot u11 cd32 "expect:c4ix-sh" "sleep:2" "send:mount cdrom\\n" "sleep:2" \
  "send:c4si --probe\\n" "expect:@people hd1 0" "sleep:2" \
  "${ANS11[@]}" "send:c4si -a /tmp/u --progress\\n" "expect:@done" "sleep:2" "send:shutdown\\n" "sleep:15"
grep -aqx "@people hd1 0" $W/u11.lf && ok "8: --probe: hd1 has nobody but root and the system's users (@people hd1 0)" || bad "8: --probe's people: '$(grep -a '^@people' $W/u11.lf | tr '\n' '|')'"
dfs "cat /etc/passwd" | grep -q '^ivy:x:1000:1000:' && dfs "cat /etc/shadow" | grep -q '^ivy:\$5\$abcdefgh\$' && dfs "cat /etc/group" | grep -q '^wheel:x:10:.*ivy' \
  && dfs "cat /etc/doas.conf" | grep -qx 'permit nopass :wheel' && dfs "cat /etc/c4ix.conf" | grep -qx 'login on' && [ "$(mode /home/ivy)" = 0700 ] \
  && ok "8: an upgrade of a root-only disk adds the account given (ivy, in wheel, nopass, login on, her home)" || bad "8: the upgrade's account: '$(dfs 'cat /etc/passwd' | grep ivy)', '$(dfs 'cat /etc/doas.conf' | tr '\n' ' ')'"
[ "$(dfs "cat /etc/shadow" | grep '^root:')" = "$root8" ] && ok "8: ... root's password as it was" || bad "8: root's shadow line changed by the upgrade"
dfs "cat /boot/grub/grub.cfg" > $W/menu8u.cfg
[ "$(head -1 $W/menu8u.cfg)|$(entries $W/menu8u.cfg | tr '\n' '|')" = "$(head -1 $W/menu8.cfg)|$(entries $W/menu8.cfg | tr '\n' '|')" ] && grep -qE "^  multiboot \(hd0,msdos3\)/boot/c4pcw64.elf .*--root UUID=$u3( |$)" $W/menu8u.cfg \
  && ok "8: the upgraded menu as it was: both systems, the 64-bit one first" || bad "8: the upgraded menu: '$(head -1 $W/menu8u.cfg)', '$(entries $W/menu8u.cfg | tr '\n' '|')'"
[ "$(grep -c c4fonts.tar $W/menu8u.cfg)" = 2 ] && fonts $W/menu8u.cfg "$DESK64" "  module (hd0,msdos3)/boot/c4fonts.tar c4fonts.tar fonts" && ok "8: the upgraded menu's desktop entries still load the faces" || bad "8: the upgraded menu's faces: '$(grep -n c4fonts $W/menu8u.cfg | tr '\n' '|')'"
dfs3 "cat /etc/hostname" | grep -qx twosys && ok "8: partition 3's files kept through the upgrade" || bad "8: partition 3's /etc/hostname after the upgrade"
[ "$(md5sum < $A)" = "$sum0" ] && ok "8: hd0 is as it was" || bad "8: hd0 was written to"

rm -f $A $B
[ $fail = 0 ] && echo "test-c4pc-install: passed" || { echo "test-c4pc-install: FAILED (logs in $W)"; exit 1; }
