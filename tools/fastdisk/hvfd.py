#!/usr/bin/env python3
# hvfd.py -- plan-fastdisk D7: c4pc in a throwaway Hyper-V Gen 1 VM ("c4fastdisk"):
# 1 GB of RAM (static), 2 CPUs, no network, hd0 the ext2 image (a copy of fsv.vhdx),
# hd1 a blank 1 GB dynamic VHDX, the CD c4pc.iso on IDE 1:0, COM1 a named pipe;
# then vbox-big.py's steps; then the VM and its disks removed. Touches no other VM.
#
#   hvfd.py WORD LOG STEPSFILE        WORD 32 | 64; files in FASTDISK_DIR (E:\c4fastdisk)
import ctypes, msvcrt, os, shutil, subprocess, sys, time
from ctypes import wintypes

BASE = os.environ.get("FASTDISK_DIR", r"E:\c4fastdisk")
NAME = "c4fastdisk"
PIPE = r"\\.\pipe\c4fastdisk"
LIMIT = float(os.environ.get("VBIG_T", "3000"))
PROMPT = b"c4ix@"

def ps(cmd, check=True):
    r = subprocess.run(["powershell", "-NoProfile", "-NonInteractive", "-Command",
                        "$ErrorActionPreference='Stop'; " + cmd], capture_output=True, text=True)
    if check and r.returncode:
        sys.exit("powershell %s: %s" % (cmd, (r.stderr or r.stdout).strip()))
    return r.stdout

def exists():
    return ps("[bool](Get-VM -Name '%s' -ErrorAction SilentlyContinue)" % NAME).strip() == "True"

def drop():
    if exists():
        ps("Stop-VM -Name '%s' -TurnOff -Force -ErrorAction SilentlyContinue" % NAME, check=False)
        time.sleep(2)
        ps("Remove-VM -Name '%s' -Force" % NAME)
    d = os.path.join(BASE, NAME)
    if os.path.isdir(d): shutil.rmtree(d)

k32 = ctypes.WinDLL("kernel32", use_last_error=True)
k32.PeekNamedPipe.argtypes = [wintypes.HANDLE, ctypes.c_void_p, wintypes.DWORD, ctypes.c_void_p,
                              ctypes.POINTER(wintypes.DWORD), ctypes.c_void_p]

def run(log, steps):
    f = None
    for _ in range(300):
        try:
            f = open(PIPE, "r+b", buffering=0); break
        except OSError:
            time.sleep(0.2)
    if not f: sys.exit("no COM1 pipe")
    h = msvcrt.get_osfhandle(f.fileno())
    out = open(log, "wb"); seen = [b""]
    def pump():
        n = wintypes.DWORD(0)
        if not k32.PeekNamedPipe(h, None, 0, None, ctypes.byref(n), None): return False
        if n.value == 0:
            time.sleep(0.02); return True
        d = f.read(n.value)
        out.write(d); out.flush(); seen[0] += d
        return True
    def expect(t):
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
            f.write(bytes([c])); pump(); time.sleep(0.01)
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
                for _ in range(path): f.write(b"\x0e"); time.sleep(0.3)
                f.write(b"\r"); time.sleep(1.5)
        elif k == "off": pass
        else: sys.exit("no such step: " + st)
    t0 = time.time()
    while time.time() - t0 < 3: pump()
    return 0

def main():
    word, log, stepsf = sys.argv[1], sys.argv[2], sys.argv[3]
    drop()
    d = os.path.join(BASE, NAME); os.makedirs(d)
    fs = os.path.join(d, "fs.vhdx"); raw = os.path.join(d, "raw.vhdx")
    shutil.copyfile(os.path.join(BASE, "fsv.vhdx"), fs)
    iso = os.path.join(BASE, "c4pc.iso")
    ps("New-VHD -Path '%s' -SizeBytes 1GB -Dynamic | Out-Null" % raw)
    ps("New-VM -Name '%s' -Generation 1 -MemoryStartupBytes 1GB -NoVHD -Path '%s' | Out-Null" % (NAME, BASE))
    ps("Set-VMMemory -VMName '%s' -DynamicMemoryEnabled $false -StartupBytes 1GB" % NAME)
    ps("Set-VMProcessor -VMName '%s' -Count 2" % NAME)
    ps("Get-VMNetworkAdapter -VMName '%s' | Remove-VMNetworkAdapter" % NAME)
    ps("Set-VM -Name '%s' -AutomaticCheckpointsEnabled $false -CheckpointType Disabled" % NAME)
    ps("Get-VMDvdDrive -VMName '%s' | Remove-VMDvdDrive" % NAME, check=False)
    ps("Add-VMHardDiskDrive -VMName '%s' -ControllerType IDE -ControllerNumber 0 -ControllerLocation 0 -Path '%s'" % (NAME, fs))
    ps("Add-VMHardDiskDrive -VMName '%s' -ControllerType IDE -ControllerNumber 0 -ControllerLocation 1 -Path '%s'" % (NAME, raw))
    ps("Add-VMDvdDrive -VMName '%s' -ControllerNumber 1 -ControllerLocation 0 -Path '%s'" % (NAME, iso))
    ps("Set-VMComPort -VMName '%s' -Number 1 -Path '%s'" % (NAME, PIPE))
    ps("Set-VMBios -VMName '%s' -StartupOrder @('CD','IDE','LegacyNetworkAdapter','Floppy')" % NAME)
    ps("Start-VM -Name '%s'" % NAME)
    menu = "menu:3:2" if word == "64" else "menu:3:3"
    steps = ["expect:automatically", "sleep:1", menu] + [l.rstrip("\r\n") for l in open(stepsf) if l.strip()]
    t0 = time.time()
    try:
        rc = run(log, steps)
    finally:
        print("run exit after %.0f s" % (time.time() - t0))
        drop()
    print("RUN-EXIT %d" % rc)
    sys.exit(rc)

if __name__ == "__main__":
    if sys.argv[1:] == ["drop"]: drop()
    else: main()
