# plan-2gb T2: a disk past 1 TB on the CD's 32- and 64-bit systems: used to its first 1 TB, said at boot
param([string]$Iso, [int]$Mb = 1536000)
$D = (Join-Path $PSScriptRoot "vbox-big.py")
$L = "G:\c4pc-big\logs"
$env:VBIG_PORT = "2325"; $env:VBIG_T = "600"; $env:VBIG_PROMPT = "c4ix@"
python $D drop vbigtb
python $D make vbigtb $Iso $Mb
foreach ($w in @(32, 64)) {
  $menu = if ($w -eq 64) { "menu:3:2" } else { "menu:3:3" }
  python $D run vbigtb "$L\vbigtb-$w.txt" "expect:automatically" "sleep:1" $menu "expect:c4ix@" "sleep:3" `
    "cmd:dmesg | busybox grep blk:" "cmd:cat /proc/disks" "cmd:c4si --probe | busybox grep @disk" "off"
  "T2 $w exit $LASTEXITCODE"
  Start-Sleep 5
}
python $D drop vbigtb
