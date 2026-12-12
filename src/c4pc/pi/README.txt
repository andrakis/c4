C4IX for the Raspberry Pi 1 and Zero (ARMv6, Raspbian), headless, on the LAN.
docs/c4ix-pi.md in the c4 repository has the whole of it. In short, in this
directory (~/c4ix):

  1. Put the ed25519 public keys that may log in into ./authorized_keys.
  2. ./c4ix-pi init      the name, the keys, sshd on -s (the host key is made here)
  3. ./c4ix-pi setup     (sudo) the raw socket, and c4ix.service: it starts at boot
  4. ./c4ix-pi start     then ./c4ix-pi status for its address: ssh root@ADDRESS

Its MAC is 06: and the Ethernet card's bytes 2-5 and 01; its address is the
LAN's DHCP server's (reserve one there for that MAC), or ADDR in
./c4ix-pi.conf. The Pi itself cannot reach that address: use
./c4ix-pi console there (Ctrl-b d leaves it running).

  c4pc-host-pi   the machine (c4pc's engine, with an MMU and a network card)
  c4ix32.c4r     the C4IX kernel
  root.img       its disk: / (ext2), every change kept
  c4ix-pi        start, stop, console, status, init, setup, update
  c4ix.service   the systemd unit c4ix-pi setup installs
