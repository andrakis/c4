# c4pc/pi: C4IX on a Raspberry Pi

C4IX runs headless on a Raspberry Pi 1 or Zero (ARMv6, Raspbian), on
`c4pc-host-pi`. That is c4pc-host cross-built for the Pi, with the MMU and a
network card bridged onto the LAN through a raw socket. It has its own MAC and
its own address from the LAN's DHCP server, and you reach it with `ssh`.
[docs/c4ix-pi.md](../../../docs/c4ix-pi.md) has the whole of it.

| File | What it is |
|---|---|
| [c4ix-pi](c4ix-pi) | The Pi's command: `init` (the name, the keys, sshd), `setup` (the raw socket, and the service at boot), `start`, `stop`, `console`, `status`, `update` |
| [c4ix.service](c4ix.service) | The systemd unit `c4ix-pi setup` installs |
| [README.txt](README.txt) | The kit's own short notes, shipped in it |
| [mkroot.sh](mkroot.sh) | The Pi's root disk: C4IX's own installer run in c4pc-host onto a blank image |
| [trim.py](trim.py) | The 32-bit boot disk less the games and what only a screen shows |
| [con-edit.py](con-edit.py) | The console's line editor, checked on a pty as the service runs it |
| [test-pi.sh](test-pi.sh) | `make test-pi`: the kit's checks here, and on a Pi when one is named |

```
make c4pc-host-pi                # needs PI_CC, a gcc for armv6 hard float
make .c4pc/c4ix-pi.tgz           # the kit: c4pc-host-pi, the kernel, root.img, c4ix-pi
make test-pi
```

README.txt stays a text file: it goes in the kit, where it is read on the Pi.
