# plan-2gb T1/T2: install onto a big dynamic disk, files past 2 GB in all, a reboot, the sums again
# t1.ps1 NAME ISO DISK_MB WORD(32|64) FILES_GB
param([string]$Name, [string]$Iso, [int]$Mb, [int]$Word = 32, [int]$Gb = 3, [switch]$Reuse)
$ErrorActionPreference = "Stop"
$D = (Join-Path $PSScriptRoot "vbox-big.py")
$L = "G:\c4pc-big\logs"
New-Item -ItemType Directory -Force $L | Out-Null
$env:VBIG_T = "1800"; $env:VBIG_PROMPT = "c4ix@"
# the CD's text console: 32-bit "Text console (MMU)", 64-bit "64-bit C4IX, text console"
$menu = if ($Word -eq 64) { "menu:3:2" } else { "menu:3:3" }
if (-not $Reuse) {
python $D drop $Name
python $D make $Name $Iso $Mb
$ans = @("mode=install", "disk=hd0", "components=busybox", "versions=text", "default=text", "hostname=big$Word", "eject=1", "source=copy")
$steps = @("expect:automatically", "sleep:1", $menu, "expect:c4ix@", "sleep:3", "cmd:rm -f /tmp/a")
foreach ($a in $ans) { $steps += "cmd:echo $a >> /tmp/a" }
$steps += @("cmd:dmesg | busybox grep blk:", "cmd:c4si --probe | busybox grep @disk",
            "send:c4si -a /tmp/a --progress\n", "expect:@done", "sleep:3", "send:shutdown\n", "sleep:20", "off")
python $D run $Name "$L\$Name-1.txt" @steps
if ($LASTEXITCODE) { "T: install did not finish"; exit 1 }
python $D cd $Name none
}
# booted from the disk: df, then FILES_GB files of 1 GB each (a 4 MB random block 256 times), their sums
$w = "i=0; while [ `$i -lt $Gb ]; do j=0; while [ `$j -lt 256 ]; do cat /home/r; j=`$((j+1)); done > /home/f`$i; i=`$((i+1)); done"
$steps = @("expect:c4ix@", "sleep:3", "cmd:df", "cmd:dmesg | busybox grep -E 'blk:|ext2'",
           "cmd:busybox-mmu head -c 4194304 /dev/urandom > /home/r",
           "cmd:ash -c '$w'", "cmd:busybox-mmu ls -l /home", "cmd:sync", "cmd:ash -c 'crc32 /home/f* > /home/sums'",
           "cmd:busybox-mmu cat /home/sums", "cmd:df", "send:shutdown\n", "sleep:20", "off")
python $D run $Name "$L\$Name-2.txt" @steps
if ($LASTEXITCODE) { "T: the writes did not finish"; exit 1 }
$steps = @("expect:c4ix@", "sleep:3", "cmd:ash -c 'crc32 /home/f* > /home/sums2; cat /home/sums2; busybox-mmu cmp /home/sums /home/sums2 && echo SUMS-SAME'",
           "cmd:df", "send:shutdown\n", "sleep:20", "off")
python $D run $Name "$L\$Name-3.txt" @steps
if ($LASTEXITCODE) { "T: the second boot did not finish"; exit 1 }
"T: done"
