#!/usr/bin/env python3
# vbalp.py BUS LOG STEPS -- the host's ceiling per controller: Alpine's virt
# ISO (Linux, its own drivers) in a VM of its own ("fdalp"), a blank 1 GB
# dynamic VDI on controller BUS (ide | sata | nvme | virtio | lsi), COM1 TCP
# 2325; vbox-big.py's steps (prompt ":~# "); then all deleted but the ISO.
import os, subprocess, sys, time

VBM = r"C:\Program Files\Oracle\VirtualBox\VBoxManage.exe"
BASE = os.environ.get("FASTDISK_DIR", r"G:\c4pc-fastdisk")
ISO = os.environ.get("FASTDISK_ALPINE", r"G:\c4pc-big\alpine\alpine-virt-3.25.0-x86_64.iso")
NAME = "fdalp"
HERE = os.path.dirname(os.path.abspath(__file__))
CTL = {"ide": None, "sata": ("sata", "IntelAhci"), "nvme": ("pcie", "NVMe"),
       "virtio": ("virtio", "VirtIO"), "lsi": ("scsi", "LSILogic")}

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
    vbm("storageattach", NAME, "--storagectl", "IDE", "--port", 1, "--device", 0, "--type", "dvddrive",
        "--medium", "emptydrive", check=False)
    vbm("unregistervm", NAME, "--delete", check=False)

bus, log, stepsf = sys.argv[1], sys.argv[2], sys.argv[3]
if vbm("list", "runningvms").strip(): sys.exit("other VMs are running")
drop()
d = os.path.join(BASE, NAME); os.makedirs(d, exist_ok=True)
raw = os.path.join(d, "raw.vdi")
vbm("closemedium", "disk", raw, "--delete", check=False)
if os.path.exists(raw): os.remove(raw)
vbm("createvm", "--name", NAME, "--ostype", "Linux26_64", "--basefolder", BASE, "--register")
vbm("modifyvm", NAME, "--memory", 1024, "--cpus", 2, "--nic1", "none", "--audio-enabled", "off", "--usb", "off",
    "--boot1", "dvd", "--boot2", "none", "--uart1", "0x3F8", 4, "--uart-mode1", "tcpserver", 2325)
vbm("storagectl", NAME, "--name", "IDE", "--add", "ide", "--controller", "PIIX4")
vbm("createmedium", "disk", "--filename", raw, "--size", 1024, "--variant", "Standard")
if CTL[bus] is None:
    vbm("storageattach", NAME, "--storagectl", "IDE", "--port", 0, "--device", 0, "--type", "hdd", "--medium", raw)
else:
    b, c = CTL[bus]
    vbm("storagectl", NAME, "--name", "T", "--add", b, "--controller", c)
    vbm("storageattach", NAME, "--storagectl", "T", "--port", 0, "--device", 0, "--type", "hdd", "--medium", raw)
vbm("storageattach", NAME, "--storagectl", "IDE", "--port", 1, "--device", 0, "--type", "dvddrive", "--medium", ISO)
steps = [l.rstrip("\n") for l in open(stepsf) if l.strip()] + ["off"]
env = dict(os.environ, VBIG_PORT="2325", VBIG_DIR=BASE, VBIG_T="900", VBIG_PROMPT=":~# ")
r = subprocess.run([sys.executable, os.path.join(HERE, "..", "vbox-big", "vbox-big.py"), "run", NAME, log] + steps, env=env)
print("run exit", r.returncode)
drop()
