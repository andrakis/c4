# Linux on OpenRISC 1000 (jor1k) in libjs

The page's system `linux-openrisc1000` (`libjs/web/?system=linux-openrisc1000`)
is not a c4m machine. It is [jor1k](https://github.com/s-macke/jor1k), Sebastian
Macke's OpenRISC 1000 emulator, running Linux 4.1 in a Worker of its own.
It sits beside C4IX for comparison: two operating systems in one page, one
of them on c4's own machine.

| file | what |
|---|---|
| `../or1k.js` | `Or1kMachine`: what jor1k's own page does (its `js/master`), with C4M's events and calls, so `web/app.js` drives either |
| `worker.js` | the Worker: jor1k's `js/worker` (CPU, RAM, devices, the 9p filesystem) |
| `cjs.js` | loads jor1k's CommonJS modules as they are, with no bundler and no build step |
| `jor1k/` | jor1k's sources (BSD, `jor1k/LICENSE.md`), at s-macke/jor1k 2e0f0b2, with the changes below |
| `sysroot` | **not in git**: the sysroot (kernel, `or1k/basefs.json`, `fs.json`, `fs/`), linked here: `ln -s ~/git/jorconsole/jor1k-sysroot libjs/or1k/sysroot` (andrakis/jor1k-sysroot 61ce22c). A site names its own with site.js `or1k` |

What the page gives it:
- **The console:** jor1k's terminal, on a canvas in the terminal pane. It
  understands the Linux console's escape sequences (TERM=linux) and is 80x24.
  `/etc/emulator_info` says so to init.
- **The framebuffer:** 640x400 in the display pane, 20 frames a second. While
  the screen has the focus, the keyboard goes to the keyboard device
  (programs on the framebuffer) and the mouse to the touchscreen. For Doom:
  `prboom -height 400`.
- **The network:** jor1k's way. The ethoc card's frames go on the relay
  (net.js `RelayPort`, `?relay=`), and the guest's own udhcpc leases its
  address there. `?net=0` gives it no card. The kernel has no IPv6, so
  busybox wget gives up on names with an AAAA record; `curl -4` works.
- **Files:** the Uploads go into `/home/user` at boot (`Or1kMachine.upload`).
  Download home saves `/home/user` as a tar. Everything else is in memory, as
  in jor1k: Reset or a reload loses it.
- **No sound.** The kernel on disk can't drive jor1k's sound device:
  - Its device tree's `sound@98000000` is a Renesas FSI with an AK4554 codec
    on a simple-audio-card. The kernel has the card and codec drivers but no
    FSI driver, so the card never binds.
  - ALSA's only card is the dummy, and Doom's sound goes there ("underrun").
    The 4.4 SMP kernel has no ASoC at all.
  - jor1k's worker never raises the device's period interrupt anyway: its
    `Progress` is commented out.
  - A page-side player and a wall-clock period interrupt were tried; they
    are kept on helios as `~/gate/or1k/sound-clock.patch` and
    `vendor-sound.py`, ready for a kernel built with a driver for the device.
- **One CPU, the asm.js core.** jor1k's `safe` core is far slower and never
  idles; its SMP core never worked well.

## On the Pages site

The site's sysroot is **andrakis/c4-or1k-sysroot**, a Pages site of its own
on the same host, at `/c4-or1k-sysroot/`. `pages.sh` writes site.js `or1k`
to point at it.
- `libjs/or1k/mksysroot.py DIR` makes it from jor1k-sysroot. Left out are
  Frontier: Elite II, the Monkey Island demo, the mikmod modules, and the
  kernels and images the page doesn't use. `fs.json` is rewritten to match.
- It is about 114 MB in 5779 files. Its README says what it has, what was
  left out, and the licences.
- It is published apart from the site, by hand: it changes almost never.

## In the C4PC hypervisor

On the page's C4PC hypervisor (`?system=hv`), `linux-openrisc1000` is one
more system that `vm` and Machines make machines of:

```
vm create lin 64 0 linux-openrisc1000
vm up lin
```

- **Where it's made:** `hvhub.js` `startOr1k` makes it, an `Or1kMachine`
  with its own canvas and console, hidden until attached.
- **What VM 0 reads:** the machine writes its slot of hv.js's block, as
  worker.js's guests do. It has:
  - its console, which reaches c4pc's log (`vm log`, a line at a time);
  - its instructions as cpu0;
  - its screen, a display once something draws on the framebuffer, plus the
    thumbnail;
  - its card's frames and bytes, and its address.
- **`vm create`** (vm.c): it is libjs's alone, so on a PC `vm create`
  refuses it. It gets no disk (its files are the sysroot's, in memory) and
  one CPU. It goes on nat unless `net=` says otherwise, as the other systems
  do (before 2026-12-23 vm.cfg said `net bridge`).
- **The network:**
  - **nat** (the default): its card is a port on the switch (net.js
    `SwitchPort`; docs/c4pc-network.md, "libjs's switch"), behind the
    router, at 10.4.0.ID+1 with MAC 52:54:00:c4:00:ID. The switch learns
    the MAC Linux sends from, so a frame for it reaches it alone.
    hvnet.js's router serves no DHCP, so the page writes the address,
    gateway and DNS (10.4.0.254) into its `/etc/network/interfaces` and
    `/etc/resolv.conf`, and the network's machines into `/etc/hosts` (by
    name and as vmID: `ping control`). VM 0 and the other machines reach
    it, and `vm forward` works. Its network and those names are the ones it
    starts with: `vm net` moves it at its next start.
  - **Bridged** (`net=lan`, `vm net NAME lan`, jor1k's way): its card is on
    the relay and the guest's own udhcpc leases its address. The page reads
    the lease from the DHCP ACK going in, for `vm info`'s netip.
- **`vm stop`:**
  - `vm stop` runs `poweroff` on its root console (ttyS1). Once Linux says
    "Requesting system poweroff", it halts with status 0; jor1k's CPU stops
    there with an Abort. After 30 s it halts anyway.
  - `vm stop NAME now` ends it at once.
- **Pause, resume, attach and Ctrl+Alt+Home** work as for the other guests.
- **Its memory:** the machine's MB, rounded up to a power of two (jor1k's
  rule), plus the files it has opened, held in its Worker.

`libjs/tests/web-hv-or1k.mjs` tests it:
- a bridged machine (`net=lan`): its boot in `vm log`, `vm send`, `vm
  info`, the lease, a ping, the framebuffer and thumbnail, attach;
- a second machine on nat (made with no `net=`), pinged from VM 0, pinging
  VM 0 by address and by name, and the relay through the router;
- `vm stop`.

```
node libjs/tests/web-hv-or1k.mjs http://127.0.0.1:9224 https://8499.code.home.stargazer.onl '&relay=/relay' [SHOTS]
```

`libjs/tests/test-or1k-nat.mjs` (`make test-libjs-or1k-nat`) runs Linux on
nat under node, with no browser: the page's `Or1kMachine` on hvnet.js's
switch and router, a peer and a bystander port, and a way out in the
process. It checks the `/etc` the page writes, pings each way, NAT and DNS
through the router, the MAC learnt, and that the bystander hears none of
their unicast.

## c4's changes to jor1k

Each is marked `c4:` in the source. `~/gate/or1k/vendor.py` on helios
re-vendors and re-applies them.
1. `or1k/fastcpu.js`, `or1k/smpcpu.js`: no `;` after a function declaration.
   With one there, V8 rejects the asm.js module ("Invalid asm.js: Unexpected
   token") and runs it as plain JS. Validated asm.js is about 22% faster: a
   shell loop takes 16.7 s instead of 21.4 s under node 26.
2. `system.js`: or1k alone. The RISC-V CPU (`js/worker/riscv`) is not vendored.
3. `filesystem/fsloader.js`: a JSON's `src` (upstream's `../sys/X`, relative
   to jor1k's demos/) is X in the sysroot the page names. A JSON that is in
   says so (`fsjson`), so the page boots the kernel only once `fs.json` is
   loaded, and the files it writes are there before init reads them.
4. `filesystem/filesystem.js`: a merged file (`MergeFile`) is whole. It is not
   fetched from the server after all, whatever the JSON said.
5. `system.js`: `Pause` and `Resume`. jor1k's page pauses by not answering
   `execute`, but an interrupt (a key, the idle timer) ran the CPU anyway.

## Tests

`libjs/tests/test-or1k.mjs`, in test-libjs's units, runs it under node for the
gate:
- `node-worker.cjs` runs jor1k's worker on a worker_threads thread, with
  postMessage and an XMLHttpRequest that reads the sysroot from disk.
  `jor1k/package.json` makes its files CommonJS in libjs's ES-module tree.
- It checks the boot, the shell, the framebuffer, a merged file and the tar,
  Pause, and that V8 accepts the asm.js core.
- It needs `libjs/or1k/sysroot` (or `$OR1K_SYSROOT`). Without one it says so
  and is skipped, so a gate's tree should have the link.

`libjs/tests/web-or1k.mjs` drives the page over CDP. It checks:
- the boot, the console, a framebuffer write, an upload and Download home,
  and Pause;
- Doom (`prboom -height 400`) playing its demo, and Escape typed on its
  screen bringing up its menu;
- with the card on the relay: a DHCP lease, a ping of the relay, and curl
  reaching example.com.

```
node libjs/serve.mjs 8499 --isolate &
node libjs/tests/web-or1k.mjs http://127.0.0.1:9224 https://8499.code.home.stargazer.onl '&relay=/relay'
```
