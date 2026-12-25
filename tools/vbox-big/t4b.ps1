# plan-2gb T4, the rest: a fresh guest made under the hypervisor (vm create g2 128 2500,
# timed), up, its disk seen whole, deleted; then e2fsck of VM 0's disk and of g1's image
# (VM 0's ext2 mounted read-only in the Alpine checker, the image's partition 1 on a loop)
param([string]$Name = "vbt4", [int]$GMb = 2500, [switch]$FsckOnly)
$D = (Join-Path $PSScriptRoot "vbox-big.py")
$V = "C:\Program Files\Oracle\VirtualBox\VBoxManage.exe"
$L = "G:\c4pc-big\logs"
$Vdi = "G:\c4pc-big\$Name\d0.vdi"
if (-not $FsckOnly) {
  $env:VBIG_PORT = "2328"; $env:VBIG_T = "3600"; $env:VBIG_PROMPT = "c4ix@"
  $sec = $GMb * 2048
  $steps = @("expect:c4ix@", "sleep:3", "cmd:df", "cmd:cat /proc/uptime",
             "cmd:vm create g2 128 $GMb c4ix-text", "cmd:cat /proc/uptime", "cmd:busybox-mmu ls -l /vm/g2", "cmd:df",
             "send:vm up g2\n", "expect:vm1 g2:", "sleep:40",
             "send:vm send g2 cat /proc/disks\n", "expect:vm1 g2: hd0 $sec rw", "sleep:2",
             "cmd:vm info g2", "cmd:vm stop g2", "sleep:30", "cmd:vm delete g2 -y", "cmd:df", "cmd:sync",
             "send:shutdown\n", "sleep:30", "off")
  python $D run $Name "$L\$Name-4.txt" @steps
  if ($LASTEXITCODE) { "T4b: the g2 steps did not finish"; exit 1 }
  Start-Sleep 5
}
$env:VBIG_PORT = "2327"; $env:VBIG_T = "1800"; $env:VBIG_PROMPT = ":~# "
& $V storageattach $Name --storagectl IDE --port 0 --device 0 --medium none
python $D checker vbchk G:\c4pc-big\alpine\alpine-virt-3.25.0-x86_64.iso $Vdi
$img = "/mnt/v/vm/g1/disk0.img"
$steps = @("expect:login:", "send:root\n", "expect::~# ", "cmd:apk add --no-network --quiet e2fsprogs e2fsprogs-extra",
           "cmd:modprobe ext4; modprobe loop; cat /proc/partitions",
           "cmd:e2fsck -fn /dev/sda1; echo FSCK-EXIT vm0 `$?",
           "cmd:mkdir -p /mnt/v /mnt/g; mount -t ext4 -o ro /dev/sda1 /mnt/v && ls -l /mnt/v/vm /mnt/v/vm/g1",
           "cmd:fdisk -l $img",
           "cmd:losetup -r -o 1048576 /dev/loop5 $img; losetup -a",
           "cmd:e2fsck -fn /dev/loop5; echo FSCK-EXIT g1 `$?",
           "cmd:dumpe2fs -h /dev/loop5 2>/dev/null | grep -E 'features|Block count|Block size|volume name'",
           "cmd:mount -t ext4 -o ro /dev/loop5 /mnt/g && cat /mnt/g/home/k && ls /mnt/g",
           "cmd:umount /mnt/g; losetup -d /dev/loop5; umount /mnt/v; echo CHECK-DONE", "off")
python $D run vbchk "$L\fsck-$Name.txt" @steps
python $D unhook vbchk
& $V storageattach $Name --storagectl IDE --port 0 --device 0 --type hdd --medium $Vdi
"T4b: done"
