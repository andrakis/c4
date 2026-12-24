# e2fsck -fn of a test VM's disk partitions, in the Alpine checker (the test VM off)
param([string]$Vm, [string]$Vdi, [string]$Parts = "sda1")
$D = (Join-Path $PSScriptRoot "vbox-big.py")
$V = "C:\Program Files\Oracle\VirtualBox\VBoxManage.exe"
$env:VBIG_PORT = "2327"; $env:VBIG_T = "1800"; $env:VBIG_PROMPT = ":~# "
& $V storageattach $Vm --storagectl IDE --port 0 --device 0 --medium none
python $D checker vbchk G:\c4pc-big\alpine\alpine-virt-3.25.0-x86_64.iso $Vdi
$steps = @("expect:login:", "send:root\n", "expect::~# ", "cmd:apk add --no-network --quiet e2fsprogs e2fsprogs-extra",
           "cmd:cat /proc/partitions")
foreach ($p in $Parts.Split(",")) { $steps += "cmd:e2fsck -fn /dev/$p; echo FSCK-EXIT $p `$?" }
$steps += @("cmd:dumpe2fs -h /dev/sda1 2>/dev/null | grep -E 'features|Block count|Inode count|Block size'", "off")
python $D run vbchk "G:\c4pc-big\logs\fsck-$Vm.txt" @steps
python $D unhook vbchk
& $V storageattach $Vm --storagectl IDE --port 0 --device 0 --type hdd --medium $Vdi
$t = Get-Content "G:\c4pc-big\logs\fsck-$Vm.txt" -Raw; $i = $t.IndexOf("cat /proc/partitions"); $t.Substring($i)
