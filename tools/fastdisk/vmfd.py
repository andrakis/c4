#!/usr/bin/env python3
# vmfd.py -- plan-fastdisk's VMware Workstation runs: a VM of its own
# (G:\c4pc-fastdisk\vmw\fastdisk.vmx), IDE hd0 the ext2 image (fsv.img
# converted to a sparse VMDK fresh each time), hd1 a blank 1 GB VMDK, the CD
# c4pc.iso, COM1 a TCP server on 2326; then the steps (vbox-big.py's
# kinds); then the VM's files deleted.
#
#   vmfd.py WORD LOG STEPSFILE [extra vmx lines...]
#   FASTDISK_BUS=sata: the disks on sata0 (AHCI) ports 0 and 1, the CD still on ide1:0
import os, shutil, socket, subprocess, sys, time

VBM = r"C:\Program Files\Oracle\VirtualBox\VBoxManage.exe"
VMRUN = r"C:\Program Files (x86)\VMware\VMware Workstation\vmrun.exe"
VDM = r"C:\Program Files (x86)\VMware\VMware Workstation\vmware-vdiskmanager.exe"
BASE = os.environ.get("FASTDISK_DIR", r"G:\c4pc-fastdisk")
D = os.path.join(BASE, "vmw")
VMX = os.path.join(D, "fastdisk.vmx")
PORT = 2326
LIMIT = 3000.0
PROMPT = b"c4ix@"

def run(*a, check=True):
    r = subprocess.run([str(x) for x in a], capture_output=True, text=True)
    if check and r.returncode:
        sys.exit("%s: %s %s" % (" ".join(map(str, a)), r.stdout.strip(), r.stderr.strip()))
    return r.stdout

def running():
    return VMX.lower() in run(VMRUN, "-T", "ws", "list", check=False).lower()

SATA = os.environ.get("FASTDISK_BUS", "ide") == "sata"
DISKS = (['sata0.present = "TRUE"', 'sata0:0.present = "TRUE"', 'sata0:0.fileName = "fs.vmdk"',
          'sata0:1.present = "TRUE"', 'sata0:1.fileName = "raw.vmdk"'] if SATA else
         ['ide0:0.present = "TRUE"', 'ide0:0.fileName = "fs.vmdk"',
          'ide0:1.present = "TRUE"', 'ide0:1.fileName = "raw.vmdk"'])

def make(word, extra):
    if os.path.isdir(D): shutil.rmtree(D)
    os.makedirs(D)
    # a VMDK from the raw image, through VirtualBox (monolithic sparse)
    run(VBM, "convertfromraw", os.path.join(BASE, "fsv.img"), os.path.join(D, "fs.vmdk"), "--format", "VMDK")
    # VirtualBox registers what it converts: forget it again (the file stays)
    run(VBM, "closemedium", "disk", os.path.join(D, "fs.vmdk"), check=False)
    run(VDM, "-c", "-s", "1GB", "-a", "ide", "-t", "0", os.path.join(D, "raw.vmdk"))
    lines = [
        '.encoding = "UTF-8"', 'config.version = "8"', 'virtualHW.version = "22"',
        'displayName = "fastdisk"', 'guestOS = "other-64"', 'memsize = "1024"', 'numvcpus = "2"',
        'pciBridge0.present = "TRUE"', 'vmci0.present = "FALSE"', 'hpet0.present = "TRUE"',
        'floppy0.present = "FALSE"', 'sound.present = "FALSE"', 'ethernet0.present = "FALSE"',
        'usb.present = "FALSE"', 'tools.syncTime = "FALSE"',
    ] + DISKS + [
        'ide1:0.present = "TRUE"', 'ide1:0.deviceType = "cdrom-image"',
        'ide1:0.fileName = "%s"' % os.path.join(BASE, "c4pc.iso"), 'ide1:0.startConnected = "TRUE"',
        'bios.bootOrder = "cdrom"',
        'serial0.present = "TRUE"', 'serial0.fileType = "network"',
        'serial0.fileName = "tcp://127.0.0.1:%d"' % PORT, 'serial0.network.endPoint = "server"',
        'serial0.startConnected = "TRUE"',
    ] + extra
    open(VMX, "w").write("\n".join(lines) + "\n")

def drop():
    if running():
        run(VMRUN, "-T", "ws", "stop", VMX, "hard", check=False)
        for _ in range(60):
            if not running(): break
            time.sleep(1)
    time.sleep(2)

def steps_run(logpath, steps):
    run(VMRUN, "-T", "ws", "start", VMX, "nogui")
    s = None
    for _ in range(300):
        try:
            s = socket.create_connection(("127.0.0.1", PORT), timeout=1); break
        except OSError:
            time.sleep(0.2)
    if not s: sys.exit("no COM1 on port %d" % PORT)
    s.settimeout(0.2)
    log = open(logpath, "wb")
    seen = [b""]
    def pump():
        try:
            d = s.recv(65536)
        except socket.timeout:
            return True
        except OSError:
            return False
        if not d: return False
        log.write(d); log.flush(); seen[0] += d
        return True
    def expect(t):
        t0 = time.time()
        while t not in seen[0]:
            if time.time() - t0 > LIMIT: print("timeout waiting for %r" % t); return False
            if not pump(): print("line closed waiting for %r" % t); return False
        seen[0] = seen[0][seen[0].index(t) + len(t):]
        return True
    def send(b):
        for c in b:
            s.send(bytes([c])); pump(); time.sleep(0.01)
    def unesc(t):
        return (t.replace("\\d", "\x1b[B").replace("\\n", "\n").replace("\\r", "\r").replace("\\e", "\x1b")).encode()
    for st in steps:
        k, _, v = st.partition(":")
        if k == "expect":
            if not expect(unesc(v)): return 1
        elif k == "send": send(unesc(v))
        elif k == "cmd":
            seen[0] = b""; send(unesc(v) + b"\n")
            if not expect(PROMPT): return 1
        elif k == "sleep":
            t0 = time.time()
            while time.time() - t0 < float(v): pump()
        elif k == "menu":
            n, m = (int(x) for x in v.split(":"))
            for path in ([n] + ([m] if m >= 0 else [])):
                for _ in range(path): s.send(b"\x0e"); time.sleep(0.3)
                s.send(b"\r"); time.sleep(1.5)
    return 0

def main():
    word, logp, stepsf = sys.argv[1], sys.argv[2], sys.argv[3]
    extra = sys.argv[4:]
    if run(VBM, "list", "runningvms").strip(): sys.exit("VirtualBox VMs are running")
    make(word, extra)
    menu = "menu:3:2" if word == "64" else "menu:3:3"
    steps = ["expect:automatically", "sleep:1", menu] + [l.rstrip("\n") for l in open(stepsf) if l.strip()]
    t0 = time.time()
    r = steps_run(logp, steps)
    print("run exit %d after %.0f s" % (r, time.time() - t0))
    drop()
    try: shutil.copy(os.path.join(D, "vmware.log"), logp + ".vmwarelog")
    except OSError: pass
    shutil.rmtree(D, ignore_errors=True)

main()
