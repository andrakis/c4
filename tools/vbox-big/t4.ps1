# plan-2gb T4 (A3): a hypervisor guest with a disk past 2 GB, in VirtualBox on a Windows host.
#   1 install VM 0 from the CD (busybox, hypervisor; the text entry), boot from its disk after
#   2 first disk boot: the text entry gets --hv (its grub.cfg), then off
#   3 the hypervisor: vm create g1 128 2200 c4ix-text, the guest installs C4IX on its own
#     disk (c4si, source=copy), reboots from it, a file kept over a stop and a start
#   4 e2fsck of VM 0's disk and of the guest's image (a loop device) in the Alpine checker
# t4.ps1 -Iso ISO [-Phase 1..4] [-Mb 8000] [-GMb 2200]
param([string]$Iso, [int]$Phase = 1, [int]$Mb = 8000, [int]$GMb = 2200, [string]$Name = "vbt4")
$D = (Join-Path $PSScriptRoot "vbox-big.py")
$V = "C:\Program Files\Oracle\VirtualBox\VBoxManage.exe"
$L = "G:\c4pc-big\logs"
New-Item -ItemType Directory -Force $L | Out-Null
$env:VBIG_PORT = "2328"; $env:VBIG_T = "3600"; $env:VBIG_PROMPT = "c4ix@"
$Vdi = "G:\c4pc-big\$Name\d0.vdi"
function Fail($m) { "T4: $m"; exit 1 }
if ($Phase -le 1) {
  python $D drop $Name
  python $D make $Name $Iso $Mb
  $ans = @("mode=install", "disk=hd0", "components=busybox hypervisor", "versions=text", "default=text",
           "hostname=t4", "eject=0", "source=copy")
  $steps = @("expect:automatically", "sleep:1", "menu:3:3", "expect:c4ix@", "sleep:3", "cmd:rm -f /tmp/a")
  foreach ($a in $ans) { $steps += "cmd:echo $a >> /tmp/a" }
  $steps += @("cmd:cat /proc/disks", "send:c4si -a /tmp/a --progress\n", "expect:@done", "sleep:3",
              "send:shutdown\n", "sleep:20", "off")
  python $D run $Name "$L\$Name-1.txt" @steps
  if ($LASTEXITCODE) { Fail "VM 0's install did not finish" }
  Start-Sleep 5
  & $V modifyvm $Name --boot1 disk --boot2 dvd
}
if ($Phase -le 2) {
  $steps = @("expect:c4ix@", "sleep:3", "cmd:busybox-mmu grep -n multiboot /boot/grub/grub.cfg",
             "cmd:busybox-mmu sed 's#c4pc.elf --mmu -- --root#c4pc.elf --hv --mmu -- --root#' /boot/grub/grub.cfg > /tmp/g",
             "cmd:cp /tmp/g /boot/grub/grub.cfg",
             "cmd:busybox-mmu grep -n multiboot /boot/grub/grub.cfg", "cmd:sync", "send:shutdown\n", "sleep:20", "off")
  python $D run $Name "$L\$Name-2.txt" @steps
  if ($LASTEXITCODE) { Fail "the first disk boot did not finish" }
  Start-Sleep 5
}
if ($Phase -le 3) {
  $sec = $GMb * 2048
  $g = @("mode=install", "disk=hd0", "components=busybox", "hostname=g1", "source=copy")
  $steps = @("expect:c4ix@", "sleep:3", "cmd:cat /proc/disks", "cmd:df", "cmd:dmesg | busybox-mmu grep -E 'hv|blk:'",
             "cmd:vm create g1 128 $GMb c4ix-text", "cmd:busybox-mmu ls -l /vm/g1 /vm/images", "cmd:df",
             "send:vm up g1\n", "expect:vm1 g1:", "sleep:40",
             "send:vm send g1 cat /proc/disks\n", "expect:vm1 g1: hd0 $sec rw", "sleep:2",
             "send:vm send g1 rm -f /tmp/a\n", "sleep:2")
  foreach ($a in $g) { $steps += @("send:vm send g1 'echo $a >> /tmp/a'\n", "sleep:2") }
  $steps += @("send:vm send g1 cat /tmp/a\n", "sleep:3",
              "send:vm send g1 c4si -a /tmp/a --progress\n", "expect:vm1 g1: @done", "sleep:10",
              "send:vm send g1 sync\n", "sleep:10", "cmd:vm boots", "cmd:busybox-mmu cat /vm/g1/vm.cfg",
              "send:vm send g1 reboot\n", "sleep:60",
              "send:vm send g1 cat /proc/mounts\n", "sleep:3", "send:vm send g1 df\n", "sleep:3",
              "send:vm send g1 echo T4-''booted\n", "expect:vm1 g1: T4-booted",
              "send:vm send g1 'echo t4-kept > /home/k'\n", "sleep:3", "send:vm send g1 sync\n", "sleep:10",
              "cmd:vm stop g1", "sleep:30", "cmd:vm info g1", "send:vm up g1\n", "sleep:60",
              "send:vm send g1 cat /proc/mounts\n", "sleep:3",
              "send:vm send g1 cat /home/k\n", "expect:vm1 g1: t4-kept",
              "cmd:vm stop g1", "sleep:30", "cmd:busybox-mmu ls -l /vm/g1", "cmd:df", "cmd:sync",
              "send:shutdown\n", "sleep:30", "off")
  python $D run $Name "$L\$Name-3.txt" @steps
  if ($LASTEXITCODE) { Fail "the guest's steps did not finish" }
  Start-Sleep 5
}
if ($Phase -le 4) {
  $env:VBIG_PORT = "2327"; $env:VBIG_T = "1800"; $env:VBIG_PROMPT = ":~# "
  & $V storageattach $Name --storagectl IDE --port 0 --device 0 --medium none
  python $D checker vbchk G:\c4pc-big\alpine\alpine-virt-3.25.0-x86_64.iso $Vdi
  $steps = @("expect:login:", "send:root\n", "expect::~# ", "cmd:apk add --no-network --quiet e2fsprogs e2fsprogs-extra",
             "cmd:cat /proc/partitions", "cmd:e2fsck -fn /dev/sda1; echo FSCK-EXIT vm0 `$?",
             "cmd:mkdir -p /mnt/v; mount -o ro /dev/sda1 /mnt/v && ls -l /mnt/v/vm/g1",
             "cmd:losetup -r -P -f --show /mnt/v/vm/g1/disk0.img; sleep 2; cat /proc/partitions",
             "cmd:e2fsck -fn /dev/loop0p1; echo FSCK-EXIT g1 `$?",
             "cmd:dumpe2fs -h /dev/loop0p1 2>/dev/null | grep -E 'features|Block count|Block size'",
             "cmd:mkdir -p /mnt/g; mount -o ro /dev/loop0p1 /mnt/g && cat /mnt/g/home/k; ls /mnt/g",
             "cmd:umount /mnt/g; losetup -D; umount /mnt/v", "off")
  python $D run vbchk "$L\fsck-$Name.txt" @steps
  python $D unhook vbchk
  & $V storageattach $Name --storagectl IDE --port 0 --device 0 --type hdd --medium $Vdi
  $t = Get-Content "$L\fsck-$Name.txt" -Raw; $i = $t.IndexOf("cat /proc/partitions"); if ($i -ge 0) { $t.Substring($i) }
}
"T4: done"
