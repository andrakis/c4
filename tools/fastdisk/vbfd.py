#!/usr/bin/env python3
# vbfd.py -- plan-fastdisk's VirtualBox runs: a VM of its own ("fastdisk"),
# hd0 the ext2 image (fsv.img converted fresh each time), hd1 a blank 1 GB
# dynamic VDI, the CD c4pc.iso, COM1 a TCP server on 2325; then
# vbox-big.py's steps; then everything deleted.
#
#   vbfd.py CTRL WORD LOG STEPSFILE      CTRL PIIX3 | PIIX4 | ICH6 | AHCI
#   (AHCI: the disks on an IntelAhci SATA controller's ports 0 and 1, the CD alone on IDE;
#   its host I/O cache off, as VirtualBox makes a SATA controller, FASTDISK_HOSTIOCACHE=on as its IDE)
import os, subprocess, sys, time

VBM = r"C:\Program Files\Oracle\VirtualBox\VBoxManage.exe"
BASE = os.environ.get("FASTDISK_DIR", r"G:\c4pc-fastdisk")
NAME = "fastdisk"
HERE = os.path.dirname(os.path.abspath(__file__))

def vbm(*a, check=True):
    r = subprocess.run([VBM] + [str(x) for x in a], capture_output=True, text=True)
    if check and r.returncode:
        sys.exit("VBoxManage %s: %s" % (" ".join(map(str, a)), r.stderr.strip()))
    return r.stdout

def drop():
    if ('"%s"' % NAME) not in vbm("list", "vms"): return
    if ('"%s"' % NAME) in vbm("list", "runningvms"):
        vbm("controlvm", NAME, "poweroff", check=False)
        for _ in range(60):
            if ('"%s"' % NAME) not in vbm("list", "runningvms"): break
            time.sleep(1)
    time.sleep(2)
    # the CD out first: --delete-all would delete the ISO too
    vbm("storageattach", NAME, "--storagectl", "IDE", "--port", 1, "--device", 0, "--type", "dvddrive",
        "--medium", "emptydrive", check=False)
    vbm("unregistervm", NAME, "--delete", check=False)

def main():
    ctrl, word, log, stepsf = sys.argv[1], sys.argv[2], sys.argv[3], sys.argv[4]
    others = [l for l in vbm("list", "runningvms").splitlines() if l.strip()]
    if others: sys.exit("other VMs are running: %s" % others)
    drop()
    d = os.path.join(BASE, NAME)
    os.makedirs(d, exist_ok=True)
    for f in ("fs.vdi", "raw.vdi"):
        p = os.path.join(d, f)
        if os.path.exists(p): os.remove(p)
    vbm("createvm", "--name", NAME, "--ostype", "Linux26_64", "--basefolder", BASE, "--register")
    vbm("modifyvm", NAME, "--memory", 1024, "--cpus", 2, "--paravirt-provider", "none",
        "--x86-long-mode", "on", "--graphicscontroller", "vmsvga", "--vram", 32,
        "--nic1", "none", "--audio-enabled", "off", "--usb", "off",
        "--boot1", "dvd", "--boot2", "none", "--boot3", "none", "--boot4", "none",
        "--uart1", "0x3F8", 4, "--uart-mode1", "tcpserver", 2325)
    sata = ctrl == "AHCI"
    vbm("storagectl", NAME, "--name", "IDE", "--add", "ide", "--controller", "PIIX4" if sata else ctrl)
    if sata:
        vbm("storagectl", NAME, "--name", "SATA", "--add", "sata", "--controller", "IntelAhci", "--portcount", 2,
            "--hostiocache", os.environ.get("FASTDISK_HOSTIOCACHE", "off"))
    dc, d0, d1 = ("SATA", (0, 0), (1, 0)) if sata else ("IDE", (0, 0), (0, 1))
    fs = os.path.join(d, "fs.vdi"); raw = os.path.join(d, "raw.vdi")
    vbm("convertfromraw", os.path.join(BASE, "fsv.img"), fs, "--format", "VDI")
    vbm("createmedium", "disk", "--filename", raw, "--size", 1024, "--variant", "Standard")
    vbm("storageattach", NAME, "--storagectl", dc, "--port", d0[0], "--device", d0[1], "--type", "hdd", "--medium", fs)
    vbm("storageattach", NAME, "--storagectl", dc, "--port", d1[0], "--device", d1[1], "--type", "hdd", "--medium", raw)
    vbm("storageattach", NAME, "--storagectl", "IDE", "--port", 1, "--device", 0, "--type", "dvddrive",
        "--medium", os.path.join(BASE, "c4pc.iso"))
    menu = "menu:3:2" if word == "64" else "menu:3:3"
    steps = ["expect:automatically", "sleep:1", menu] + [l.rstrip("\n") for l in open(stepsf) if l.strip()] + ["off"]
    env = dict(os.environ, VBIG_PORT="2325", VBIG_DIR=BASE, VBIG_T="3000")
    t0 = time.time()
    r = subprocess.run([sys.executable, os.path.join(HERE, "..", "vbox-big", "vbox-big.py"), "run", NAME, log] + steps, env=env)
    print("run exit %d after %.0f s" % (r.returncode, time.time() - t0))
    with open(log + ".vboxlog", "w") as o:
        for ln in open(os.path.join(d, "Logs", "VBox.log"), errors="replace"):
            if any(k in ln for k in ("TSC", "PIIX", "ATA", "BM-DMA", "IDE", "AHCI", "HM:", "NEM", "VT-x", "AMD-V", "Execution")):
                o.write(ln)
    drop()

main()
