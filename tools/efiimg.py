#!/usr/bin/env python3
# efiimg.py BOOTX64.EFI OUT -- the UEFI boot image c4pc.iso's El Torito EFI
# entry points at (plan-hvweb W10.1, make c4pc-efi): a FAT12 filesystem with
# one file, /EFI/BOOT/BOOTX64.EFI, the path a UEFI machine starts from a CD.
# Written here, byte by byte, so making it needs no mtools or mkfs.fat
# (Microsoft's FAT specification: a boot sector with its BPB, two FATs, the
# root directory, then the clusters: EFI, BOOT, the file).
import struct, sys

efi = open(sys.argv[1], "rb").read()
SPC, RESERVED, NFATS, ROOTENT = 1, 1, 2, 224
ROOTSEC = ROOTENT * 32 // 512
fclus = (len(efi) + 512 * SPC - 1) // (512 * SPC)
need = 2 + fclus                                   # EFI, BOOT, the file's clusters
total = RESERVED + ROOTSEC + need * SPC + 64       # a little room past it
fatsec = 1
while True:
    nclus = (total - RESERVED - NFATS * fatsec - ROOTSEC) // SPC
    want = ((nclus + 2) * 3 // 2 + 511) // 512
    if want <= fatsec: break
    fatsec = want
if nclus >= 4085: sys.exit("efiimg: too big for FAT12 (%d clusters)" % nclus)
if nclus < need: total += (need - nclus) * SPC + 16

img = bytearray(total * 512)
# the boot sector: a jump, the BPB, no code (a CD's EFI image is not booted
# from its sector), the signature
bs = struct.pack("<3s8sHBHBHHBHHHII", b"\xeb\x3c\x90", b"C4PC    ", 512, SPC, RESERVED, NFATS, ROOTENT,
                 total if total < 65536 else 0, 0xF8, fatsec, 32, 2, 0, total if total >= 65536 else 0)
bs += struct.pack("<BBBI11s8s", 0x80, 0, 0x29, 0xC4C4EF10, b"C4PC EFI   ", b"FAT12   ")
img[0:len(bs)] = bs
img[510:512] = b"\x55\xaa"

fat = bytearray(fatsec * 512)
def setfat(n, v):
    o = n * 3 // 2
    if n & 1: fat[o] = (fat[o] & 0x0F) | ((v << 4) & 0xF0); fat[o + 1] = (v >> 4) & 0xFF
    else: fat[o] = v & 0xFF; fat[o + 1] = (fat[o + 1] & 0xF0) | ((v >> 8) & 0x0F)
setfat(0, 0xFF8); setfat(1, 0xFFF)
setfat(2, 0xFFF); setfat(3, 0xFFF)                 # EFI's and BOOT's directories: a cluster each
for k in range(fclus):
    setfat(4 + k, 0xFFF if k == fclus - 1 else 5 + k)
for f in range(NFATS):
    o = (RESERVED + f * fatsec) * 512
    img[o:o + len(fat)] = fat

def entry(name, attr, clus, size=0):
    # 8.3 name, attributes, the times and dates of 2026-01-01, the cluster, the size
    d = (46 << 9) | (1 << 5) | 1
    return struct.pack("<11sBBBHHHHHHHI", name, attr, 0, 0, 0, d, d, 0, 0, d, clus, size)
rootoff = (RESERVED + NFATS * fatsec) * 512
dataoff = rootoff + ROOTSEC * 512
def clusoff(c): return dataoff + (c - 2) * SPC * 512
img[rootoff:rootoff + 32] = entry(b"EFI        ", 0x10, 2)
img[clusoff(2):clusoff(2) + 96] = entry(b".          ", 0x10, 2) + entry(b"..         ", 0x10, 0) + entry(b"BOOT       ", 0x10, 3)
img[clusoff(3):clusoff(3) + 96] = entry(b".          ", 0x10, 3) + entry(b"..         ", 0x10, 2) + entry(b"BOOTX64 EFI", 0x20, 4, len(efi))
img[clusoff(4):clusoff(4) + len(efi)] = efi
open(sys.argv[2], "wb").write(img)
print("efiimg: %s, %d KB: /EFI/BOOT/BOOTX64.EFI (%d KB), FAT12, %d clusters" % (sys.argv[2], len(img) // 1024, len(efi) // 1024, nclus))
