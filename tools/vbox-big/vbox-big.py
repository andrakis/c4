#!/usr/bin/env python3
# vbox-big.py -- plan-2gb's big-disk tests in VirtualBox (helios has no room
# for them: ~/gate/plans/plan-2gb.md, "Tests"). A VM of its own, never the
# user's C4PC VM, its disks dynamic VDIs (sparse: they cost what is written),
# driven over COM1 as a TCP server, as qser.py drives QEMU's.
#
#   vbox-big.py make NAME ISO DISK_MB [DISK_MB...]   the VM, its disks blank
#   vbox-big.py run NAME LOG STEP...                 boot it, then the steps
#   vbox-big.py cd NAME ISO|none                     the CD in the drive, or none
#   vbox-big.py drop NAME                            off, its disks deleted
#
# STEPs as qser.py's: expect:TEXT, send:TEXT (\n \r \e understood; \d a down
# arrow), sleep:S, cmd:TEXT (typed, a newline, then the shell's prompt),
# plus menu:N:M (GRUB: down N times (Ctrl+N), Enter, then down M times, Enter; M -1:
# no submenu) and off (power off, without waiting for C4IX).
# Exit 1 on a timeout (VBIG_T seconds, 600 if not said).
import os, socket, subprocess, sys, time

VBM = os.environ.get("VBOXMANAGE", r"C:\Program Files\Oracle\VirtualBox\VBoxManage.exe")
BASE = os.environ.get("VBIG_DIR", r"G:\c4pc-big")
PORT = int(os.environ.get("VBIG_PORT", "2324"))
LIMIT = float(os.environ.get("VBIG_T", "600"))
PROMPT = os.environ.get("VBIG_PROMPT", "c4ix@").encode()

def vbm(*a, check=True):
    r = subprocess.run([VBM] + [str(x) for x in a], capture_output=True, text=True)
    if check and r.returncode:
        sys.exit("VBoxManage %s: %s" % (" ".join(map(str, a)), r.stderr.strip()))
    return r.stdout

def exists(name):
    return ('"%s"' % name) in vbm("list", "vms")

def running(name):
    return ('"%s"' % name) in vbm("list", "runningvms")

def make(name, iso, sizes):
    if exists(name): sys.exit("%s exists: drop it first" % name)
    d = os.path.join(BASE, name)
    os.makedirs(d, exist_ok=True)
    vbm("createvm", "--name", name, "--ostype", "Linux26_64", "--basefolder", BASE, "--register")
    vbm("modifyvm", name, "--memory", 2048, "--cpus", 2, "--paravirt-provider", "none",
        "--x86-long-mode", "on", "--graphicscontroller", "vmsvga", "--vram", 32,
        "--nic1", "none", "--audio-enabled", "off", "--usb", "off",
        "--boot1", "dvd", "--boot2", "disk", "--boot3", "none", "--boot4", "none",
        "--uart1", "0x3F8", 4, "--uart-mode1", "tcpserver", PORT)
    vbm("storagectl", name, "--name", "IDE", "--add", "ide", "--controller", "PIIX4")
    slots = [(0, 0), (0, 1), (1, 1)]
    for i, mb in enumerate(sizes):
        f = os.path.join(d, "d%d.vdi" % i)
        vbm("createmedium", "disk", "--filename", f, "--size", mb, "--variant", "Standard")
        p, dv = slots[i]
        vbm("storageattach", name, "--storagectl", "IDE", "--port", p, "--device", dv, "--type", "hdd", "--medium", f)
    cd(name, iso)

def cd(name, iso):
    vbm("storageattach", name, "--storagectl", "IDE", "--port", 1, "--device", 0, "--type", "dvddrive",
        "--medium", "emptydrive" if iso == "none" else iso, "--forceunmount")

def drop(name, keep_disks=False):
    if not exists(name): return
    if keep_disks:
        if running(name): vbm("controlvm", name, "poweroff", check=False); time.sleep(3)
        for p, dv in [(0, 0), (0, 1), (1, 1)]:
            vbm("storageattach", name, "--storagectl", "IDE", "--port", p, "--device", dv, "--medium", "none", check=False)
    if running(name):
        vbm("controlvm", name, "poweroff", check=False)
        for _ in range(60):
            if not running(name): break
            time.sleep(1)
    time.sleep(2)
    vbm("unregistervm", name, "--delete-all", check=False)
    d = os.path.join(BASE, name)
    if os.path.isdir(d):
        for f in os.listdir(d):
            if f.endswith(".vdi"):
                try: os.remove(os.path.join(d, f))
                except OSError: pass

# checker NAME ISO VDI...: an Alpine VM (e2fsprogs on its CD) with the test
# VM's disks attached (the test VM off), on COM1 as the others
def checker(name, iso, vdis):
    if not exists(name):
        vbm("createvm", "--name", name, "--ostype", "Linux26_64", "--basefolder", BASE, "--register")
        vbm("modifyvm", name, "--memory", 1024, "--cpus", 2, "--nic1", "none", "--audio-enabled", "off",
            "--usb", "off", "--boot1", "dvd", "--uart1", "0x3F8", 4, "--uart-mode1", "tcpserver", PORT)
        vbm("storagectl", name, "--name", "IDE", "--add", "ide", "--controller", "PIIX4")
    for p, dv in [(0, 0), (0, 1), (1, 1)]:
        vbm("storageattach", name, "--storagectl", "IDE", "--port", p, "--device", dv, "--medium", "none", check=False)
    slots = [(0, 0), (0, 1), (1, 1)]
    for i, f in enumerate(vdis):
        p, dv = slots[i]
        vbm("storageattach", name, "--storagectl", "IDE", "--port", p, "--device", dv, "--type", "hdd", "--medium", f)
    cd(name, iso)

def unesc(t):
    return (t.replace("\\d", "\x1b[B").replace("\\n", "\n").replace("\\r", "\r").replace("\\e", "\x1b")).encode()

def run(name, logpath, steps):
    if not running(name):
        vbm("startvm", name, "--type", "headless")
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
    def expect(t, start=None):
        t0 = time.time()
        while t not in seen[0]:
            if time.time() - t0 > LIMIT:
                print("timeout waiting for %r" % t); return False
            if not pump():
                print("line closed waiting for %r" % t); return False
        seen[0] = seen[0][seen[0].index(t) + len(t):]
        return True
    def send(b):
        for c in b:
            s.send(bytes([c])); pump(); time.sleep(0.01)
    for st in steps:
        k, _, v = st.partition(":")
        if k == "expect":
            if not expect(unesc(v)): return 1
        elif k == "send":
            send(unesc(v))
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
        elif k == "off":
            vbm("controlvm", name, "poweroff", check=False)
        else:
            sys.exit("no such step: " + st)
    t0 = time.time()
    while running(name) and time.time() - t0 < 120: pump()
    return 0

if __name__ == "__main__":
    a = sys.argv[1:]
    if not a: sys.exit(__doc__ if False else "usage: see the file's head")
    if a[0] == "make": make(a[1], a[2], [int(x) for x in a[3:]])
    elif a[0] == "cd": cd(a[1], a[2])
    elif a[0] == "drop": drop(a[1])
    elif a[0] == "checker": checker(a[1], a[2], a[3:])
    elif a[0] == "unhook": drop(a[1], keep_disks=True)
    elif a[0] == "run": sys.exit(run(a[1], a[2], a[3:]))
    else: sys.exit("no such command: " + a[0])
