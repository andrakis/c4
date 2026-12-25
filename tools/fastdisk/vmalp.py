#!/usr/bin/env python3
# vmalp.py BUS LOG STEPS -- VMware Workstation's ceiling per controller:
# Alpine's virt ISO, a blank 1 GB VMDK on BUS (ide | sata | nvme | pvscsi),
# COM1 TCP 2326, the steps (prompt ":~# "); then the VM's folder deleted.
import os, shutil, socket, subprocess, sys, time

VMRUN = r"C:\Program Files (x86)\VMware\VMware Workstation\vmrun.exe"
VDM = r"C:\Program Files (x86)\VMware\VMware Workstation\vmware-vdiskmanager.exe"
VBM = r"C:\Program Files\Oracle\VirtualBox\VBoxManage.exe"
ISO = os.environ.get("FASTDISK_ALPINE", r"G:\c4pc-big\alpine\alpine-virt-3.25.0-x86_64.iso")
D = os.path.join(os.environ.get("FASTDISK_DIR", r"G:\c4pc-fastdisk"), "vmalp")
VMX = os.path.join(D, "fdalp.vmx")
PORT = 2326
PROMPT = b":~# "

def run(*a, check=True):
    r = subprocess.run([str(x) for x in a], capture_output=True, text=True)
    if check and r.returncode: sys.exit("%s: %s %s" % (a[0], r.stdout.strip(), r.stderr.strip()))
    return r.stdout

def running(): return VMX.lower() in run(VMRUN, "-T", "ws", "list", check=False).lower()

bus, logp, stepsf = sys.argv[1], sys.argv[2], sys.argv[3]
if run(VBM, "list", "runningvms").strip(): sys.exit("VirtualBox VMs are running")
if os.path.isdir(D): shutil.rmtree(D)
os.makedirs(D)
run(VDM, "-c", "-s", "1GB", "-a", "ide" if bus == "ide" else "lsilogic", "-t", "0", os.path.join(D, "raw.vmdk"))
disk = {"ide": ['ide0:0.present = "TRUE"', 'ide0:0.fileName = "raw.vmdk"'],
        "sata": ['sata0.present = "TRUE"', 'sata0:0.present = "TRUE"', 'sata0:0.fileName = "raw.vmdk"'],
        "nvme": ['nvme0.present = "TRUE"', 'nvme0:0.present = "TRUE"', 'nvme0:0.fileName = "raw.vmdk"'],
        "pvscsi": ['scsi0.present = "TRUE"', 'scsi0.virtualDev = "pvscsi"', 'scsi0:0.present = "TRUE"', 'scsi0:0.fileName = "raw.vmdk"']}[bus]
lines = ['.encoding = "UTF-8"', 'config.version = "8"', 'virtualHW.version = "22"', 'displayName = "fdalp"',
         'guestOS = "other5xlinux-64"', 'memsize = "1024"', 'numvcpus = "2"', 'pciBridge0.present = "TRUE"',
         'pciBridge4.present = "TRUE"', 'pciBridge4.virtualDev = "pcieRootPort"', 'pciBridge4.functions = "8"',
         'floppy0.present = "FALSE"', 'sound.present = "FALSE"', 'ethernet0.present = "FALSE"', 'usb.present = "FALSE"',
         'ide1:0.present = "TRUE"', 'ide1:0.deviceType = "cdrom-image"', 'ide1:0.fileName = "%s"' % ISO,
         'ide1:0.startConnected = "TRUE"', 'bios.bootOrder = "cdrom"',
         'serial0.present = "TRUE"', 'serial0.fileType = "network"', 'serial0.fileName = "tcp://127.0.0.1:%d"' % PORT,
         'serial0.network.endPoint = "server"', 'serial0.startConnected = "TRUE"'] + disk
open(VMX, "w").write("\n".join(lines) + "\n")
run(VMRUN, "-T", "ws", "start", VMX, "nogui")
s = None
for _ in range(300):
    try: s = socket.create_connection(("127.0.0.1", PORT), timeout=1); break
    except OSError: time.sleep(0.2)
if not s: sys.exit("no COM1")
s.settimeout(0.2)
log = open(logp, "wb"); seen = [b""]
def pump():
    try: d = s.recv(65536)
    except socket.timeout: return True
    except OSError: return False
    if not d: return False
    log.write(d); log.flush(); seen[0] += d; return True
def expect(t):
    t0 = time.time()
    while t not in seen[0]:
        if time.time() - t0 > 900: print("timeout", t); return False
        if not pump(): print("closed", t); return False
    seen[0] = seen[0][seen[0].index(t) + len(t):]; return True
def send(b):
    for c in b: s.send(bytes([c])); pump(); time.sleep(0.01)
ok = 0
for st in [l.rstrip("\n") for l in open(stepsf) if l.strip()]:
    k, _, v = st.partition(":")
    v = v.replace("\\n", "\n").encode()
    if k == "expect" and not expect(v): ok = 1; break
    elif k == "send": send(v)
    elif k == "cmd":
        seen[0] = b""; send(v + b"\n")
        if not expect(PROMPT): ok = 1; break
print("run exit", ok)
run(VMRUN, "-T", "ws", "stop", VMX, "hard", check=False)
for _ in range(60):
    if not running(): break
    time.sleep(1)
time.sleep(2)
shutil.rmtree(D, ignore_errors=True)
