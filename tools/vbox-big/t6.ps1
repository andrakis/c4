# plan-2gb T6 (A5): a sparse guest of 200 GB on an 8 GB VM 0, in VirtualBox on a Windows host.
#   1 install VM 0 from the CD (busybox, hypervisor; the text entry), boot from its disk after
#   2 first disk boot: the text entry gets --hv (its grub.cfg), then off
#   3 the hypervisor: vm create sp 128 200000 c4ix-text (sparse: VM 0's df barely moves); a
#     ballast leaves VM 0 600 MB free; the guest installs C4IX on its disk (c4si) and boots
#     from it; it writes random until VM 0 is full (paused, the line), the ballast deleted,
#     vm resume, the write ends; VM 0's df and vm info at each step
#   4 e2fsck of VM 0's disk and of the guest's image (a loop device) in the Alpine checker,
#     the guest's 384 MB file six times its 64 MB, the image's blocks against its size
# t6.ps1 -Iso ISO [-Phase 1..4]
param([string]$Iso, [int]$Phase = 1, [int]$Mb = 8000, [string]$Name = "vbt6")
$D = (Join-Path $PSScriptRoot "vbox-big.py")
$V = "C:\Program Files\Oracle\VirtualBox\VBoxManage.exe"
$L = "G:\c4pc-big\logs"
New-Item -ItemType Directory -Force $L | Out-Null
$env:VBIG_PORT = "2329"; $env:VBIG_T = "3600"; $env:VBIG_PROMPT = "c4ix@"
$Vdi = "G:\c4pc-big\$Name\d0.vdi"
function Fail($m) { "T6: $m"; exit 1 }
if ($Phase -le 1) {
  python $D drop $Name
  python $D make $Name $Iso $Mb
  $ans = @("mode=install", "disk=hd0", "components=busybox hypervisor", "versions=text", "default=text",
           "hostname=t6", "eject=0", "source=copy")
  $steps = @("expect:automatically", "sleep:1", "menu:3:3", "expect:c4ix@", "sleep:3", "cmd:rm -f /tmp/a")
  foreach ($a in $ans) { $steps += "cmd:echo $a >> /tmp/a" }
  $steps += @("send:c4si -a /tmp/a --progress\n", "expect:@done", "sleep:3", "send:shutdown\n", "sleep:20", "off")
  python $D run $Name "$L\$Name-1.txt" @steps
  if ($LASTEXITCODE) { Fail "VM 0's install did not finish" }
  Start-Sleep 5
  & $V modifyvm $Name --boot1 disk --boot2 dvd
}
if ($Phase -le 2) {
  $steps = @("expect:c4ix@", "sleep:3",
             "cmd:busybox-mmu sed 's#c4pc.elf --mmu -- --root#c4pc.elf --hv --mmu -- --root#' /boot/grub/grub.cfg > /tmp/g",
             "cmd:cp /tmp/g /boot/grub/grub.cfg", "cmd:busybox-mmu grep -n multiboot /boot/grub/grub.cfg", "cmd:sync",
             "send:shutdown\n", "sleep:20", "off")
  python $D run $Name "$L\$Name-2.txt" @steps
  if ($LASTEXITCODE) { Fail "the first disk boot did not finish" }
  Start-Sleep 5
}
if ($Phase -le 3) {
  $env:VBIG_PROMPT = "c4ix@t6"     # VM 0's alone: the guest's prompt is c4ix@sp
  $g = @("mode=install", "disk=hd0", "components=busybox", "hostname=sp", "source=copy")
  # (no double quotes in a step: PowerShell 5.1 drops them on the way to python)
  $steps = @("expect:c4ix@", "sleep:3", "cmd:busybox-mmu grep -c -- --hv /boot/grub/grub.cfg",
             "cmd:vm delete sp -y", "cmd:rm -f /vm/ballast", "cmd:df",
             "cmd:vm create sp 128 200000 c4ix-text", "cmd:busybox-mmu ls -l /vm/sp", "cmd:df", "cmd:vm info sp",
             'cmd:echo ''f=$(df | busybox-mmu awk /hd0p1/{print\$5})'' > /tmp/b.sh',
             'cmd:echo ''vm mkdisk /vm/ballast $((f / 1024 - 600))'' >> /tmp/b.sh', "cmd:cat /tmp/b.sh", "cmd:ash /tmp/b.sh", "cmd:df",
             "send:vm up sp\n", "expect:vm1 sp:", "sleep:40",
             "send:vm send sp cat /proc/disks\n", "expect:vm1 sp: hd0 409600000 rw", "sleep:2",
             "send:vm send sp rm -f /tmp/a\n", "sleep:2")
  foreach ($a in $g) { $steps += @("send:vm send sp 'echo $a >> /tmp/a'\n", "sleep:2") }
  $steps += @("send:vm send sp c4si -a /tmp/a --progress\n", "expect:vm1 sp: @done", "sleep:10",
              "send:vm send sp sync\n", "sleep:10", "cmd:df", "cmd:vm info sp", "cmd:vm boots",
              "send:vm send sp reboot\n", "sleep:60", "send:vm send sp cat /proc/mounts\n", "sleep:3",
              "send:vm send sp echo t6-''booted\n", "expect:vm1 sp: t6-booted",
              "send:vm send sp 'busybox-mmu head -c 1048576 /dev/urandom > /home/r'\n", "sleep:5",
              "send:vm send sp 'busybox-mmu cat /home/r /home/r /home/r /home/r /home/r /home/r /home/r /home/r > /home/r8'\n",
              "send:vm send sp 'busybox-mmu cat /home/r8 /home/r8 /home/r8 /home/r8 /home/r8 /home/r8 /home/r8 /home/r8 > /home/r64'\n",
              "send:vm send sp echo t6-''r64\n", "expect:vm1 sp: t6-r64", "cmd:df",
              "send:vm send sp 'busybox-mmu cat /home/r64 /home/r64 /home/r64 /home/r64 /home/r64 /home/r64 > /home/fill'\n",
              "expect:paused, VM 0's disk is full", "sleep:5", "cmd:df", "cmd:vm info sp",
              "cmd:rm /vm/ballast", "cmd:sync", "sleep:3", "cmd:vm resume sp", "sleep:30",
              "send:vm send sp sync\n", "send:vm send sp busybox-mmu ls -l /home\n", "send:vm send sp echo t6-''done\n",
              "expect:vm1 sp: t6-done", "sleep:5", "cmd:df", "cmd:vm info sp",
              "cmd:vm stop sp", "sleep:60", "cmd:busybox-mmu ls -l /vm/sp", "cmd:df", "cmd:sync",
              "send:shutdown\n", "sleep:40", "off")
  python $D run $Name "$L\$Name-3.txt" @steps
  if ($LASTEXITCODE) { Fail "the guest's steps did not finish" }
  Start-Sleep 5
}
if ($Phase -le 4) {
  $env:VBIG_PORT = "2327"; $env:VBIG_T = "3600"; $env:VBIG_PROMPT = ":~# "
  & $V storageattach $Name --storagectl IDE --port 0 --device 0 --medium none
  python $D checker vbchk G:\c4pc-big\alpine\alpine-virt-3.25.0-x86_64.iso $Vdi
  $img = "/mnt/v/vm/sp/disk0.img"
  $steps = @("expect:login:", "send:root\n", "expect::~# ", "cmd:apk add --no-network --quiet e2fsprogs e2fsprogs-extra",
             "cmd:modprobe ext4; modprobe loop; cat /proc/partitions",
             "cmd:e2fsck -fn /dev/sda1; echo FSCK-EXIT vm0 `$?",
             "cmd:mkdir -p /mnt/v /mnt/g; mount -t ext4 -o ro /dev/sda1 /mnt/v && ls -l /mnt/v/vm/sp && du -k $img",
             "cmd:losetup -r -o 1048576 /dev/loop5 $img; losetup -a",
             "cmd:e2fsck -fn /dev/loop5; echo FSCK-EXIT sp `$?",
             "cmd:dumpe2fs -h /dev/loop5 2>/dev/null | grep -E 'Block count|Block size|Inode count'",
             "cmd:mount -t ext4 -o ro /dev/loop5 /mnt/g && ls -l /mnt/g/home",
             "cmd:(cd /mnt/g/home && cat r64 r64 r64 r64 r64 r64 | cmp - fill && echo FILL-SAME)",
             "cmd:umount /mnt/g; losetup -d /dev/loop5; umount /mnt/v; echo CHECK-DONE", "off")
  python $D run vbchk "$L\fsck-$Name.txt" @steps
  python $D unhook vbchk
  & $V storageattach $Name --storagectl IDE --port 0 --device 0 --type hdd --medium $Vdi
}
"T6: done"
