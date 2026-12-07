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
- **One CPU, the asm.js core.** jor1k's `safe` core is far slower and never
  idles; its SMP core never worked well.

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

`libjs/tests/web-or1k.mjs` drives the page over CDP. It checks:
- the boot, the console, a framebuffer write, an upload and Download home,
  and Pause;
- with the card on the relay: a DHCP lease, a ping of the relay, and curl
  reaching example.com.

```
node libjs/serve.mjs 8499 --isolate &
node libjs/tests/web-or1k.mjs http://127.0.0.1:9224 https://8499.code.home.stargazer.onl '&relay=/relay'
```
