// app.js - the c4m.js page: pick a system, boot it, wire the panes.
//
// URL parameters:
//   ?system=NAME                 which machine to boot (default c4ix): c4ix, c4ke,
//                                c4dos, c4dos-ladder, wolf3d, wolf3d6, wolf3d-c4ix, doom, doom-full,
//                                doom1-full, doom2-full, tnt-full, plutonia-full, tyrian, tyrian-full, rott,
//                                rottreg, quake, quake-full, duke3d, duke3d-full, sw, sw-full, gui-demo, fb-demo,
//                                snd-demo, raycast, linux-openrisc1000 -- SYSTEMS below
//   ?image=URL&disk=URL          any other image and disk instead
//   ?args=A+B                    more arguments for the system's program, after its
//                                own: ?system=wolf3d&args=--secrets+--nodeath
//   ?mhz=N                       how fast the machine runs, paced (default 200)
//   ?snd=0                       no sound card
//   ?music=gm | midi             the games' music in General MIDI rather than on the
//                                AdLib: gm plays it with a SoundFont from the Uploads
//                                (?soundfont=NAME picks one; the first by default),
//                                midi sends it to the computer's own synth by Web
//                                MIDI (?midiout=NAME picks an output) -- page.js
//   ?cpus=N                      N processors, simulated (smp.js, docs/c4ix-smp.md)
//   ?parallel                    ... each on a worker of its own (par.js), when the
//                                page is cross-origin isolated (serve.mjs --isolate)
//   ?mmu=1 | 0                   fit an MMU (mmu.js, docs/c4ix-mmu.md), or not: C4IX
//                                turns it on, and its user tasks each get an address
//                                space of their own; nothing else uses it. On by
//                                default for C4IX's systems (since 2026-12-03);
//                                ?mmu=0 or the Configuration dialog leaves it out
//   ?persist=0 | reset           the system's saved files (its store, SYSTEMS' `persist`) are
//                                not kept between visits / are forgotten first
//   ?uploads=0                   the Uploads (your own files) are not put on the disk
//   ?fast                        run as fast as the host can, unpaced
//   ?realtime=0                  when the host cannot keep up, the machine's clock
//                                slows with it, rather than keeping the wall's
//                                (worker.js: a game then plays in slow motion)
//   ?fpu=0                       no FPU opcode: floats in software (F3, docs/c4-float.md)
//   ?mem=MB                      arena size (default 64)
//   ?shared=0                    use the message display path even when the page
//                                is cross-origin isolated (serve.mjs --isolate)
//   ?coi=0                       no service worker to isolate the page (../coi.js)
//   ?debug | ?debug=wait         the debugger (docs/debugger.md): its panel below the
//                                terminal (debug.js), its server in the worker; wait: the
//                                machine stopped before its first instruction
//   ?debug=ws [&dbgport=N]       ... with no panel: the page's server (serve.mjs, wsdbg.mjs)
//                                gives it a port on its host, N or any, that c4dbg or VS
//                                Code attaches to as to cli.js's --debug PORT; the bar says it
//
// The Configuration button shows them all as a form (CONFIG below).
//
// The running machine is window.c4m (page.js's C4M), so the console or a
// test can drive it: c4m.write('ps\n'), c4m.status, await c4m.peek(a, n).

import { C4M } from '../page.js';
import { SITE } from './site.js';
import { MediaStore, indexedDbBackend } from '../../src/c4bb/web/store.js';
import { FOLDERS, uploadParts, needsStatus, unpackUpload } from '../uploads.js';
import { keptFiles, keptFolders, folderTar } from '../kept.js';

// On a host that cannot isolate the page, coi.js reloads it once with a
// service worker that does: nothing boots before that
await globalThis.c4coi?.ready;

const IMAGES = '../../src/c4bb/images';
// its directories, the disks and the games' (build-images.sh), and the
// page's own disks: here, unless the site keeps them elsewhere (site.js)
const DISKS = (SITE.images || IMAGES).replace(/\/+$/, '');
const LJIMAGES = (SITE.ljimages || '../images').replace(/\/+$/, '');
// C4IX's and C4KE's kernels: on a site whose disks are elsewhere (GitHub
// Pages, c4-disks), the boot disk's own copies, disk/c4ix.c4r and
// disk/c4ke.c4r (build-images.sh copies them there), so that one push of
// the disks brings the kernel and the programs it runs together: a new
// disk's programs under the old site's kernel stopped at vfsload (an
// opcode it did not have, plan-pgup). Here, the tree's, as they are built.
const KERNEL = (tree, onDisk) => SITE.images ? `${DISKS}/disk/${onDisk}` : `${IMAGES}/${tree}`;
// the network's relay, by default: the site's (site.js), else c4's own,
// relay.jaithe.dev (websockproxy on a home server, behind Cloudflare); '/relay'
// is the page's own server's (serve.mjs passes it to a websockproxy)
const RELAY_DEFAULT = SITE.relay || 'wss://relay.jaithe.dev/';
// `persist` names the system's store: drive 1 (B:), kept in this browser's
// IndexedDB under that name and given back at the next boot (page.js).
// Every system has its own -- C4DOS's saves are not the bare games', and
// the ladder system has `ladder` -- so Reset Files and
// ?persist= touch the current system's alone (docs/grin-plan.md 3.8).
const SYSTEMS = {
  c4ix: { label: 'C4IX', image: KERNEL('c4ix32.c4r', 'c4ix.c4r'), disk: `${DISKS}/disk`, argv: ['c4ix32.c4r', '--desktop', '--live'], persist: 'c4ix', mmu: true },
  c4ke: { label: 'C4KE', image: KERNEL('c4ke32.c4r', 'c4ke.c4r'), disk: `${DISKS}/disk`, argv: ['c4ke32.c4r'] },
  // C4DOS on the page's own disk (build-images.sh, libjs/images/dos):
  // its AUTOEXEC.BAT starts grin, the graphical shell (docs/grin-plan.md),
  // whose File > Exit grin comes back to the prompt. The games are on it
  // too, each in its directory (\GAMES\DOOM: CD there, then DOOM). Its CONFIG.SYS
  // says DRIVES.SYS HOME=B:, so what is saved goes to B:, the store.
  // 256 MB, as the bare machine's biggest games have: the bare libc reads a
  // file into memory whole, in a buffer that doubles as it fills, so Quake's
  // 18 MB pak0 wants 48 MB free while it is read (64 MB, less the RAM disk's
  // 16 and grin's, found no pak at all), and the person's own files, from
  // the Uploads, more: Duke's 44 MB GRP, Quake's 34 MB pak1.
  // The Uploads are on B:, the home drive, not on A: with the system
  // (uploadsHome: uploads.js HomeFiles): B:\DUKE3D\DUKE3D.GRP.
  c4dos: { label: 'C4DOS', image: `${LJIMAGES}/dos/c4dos32.c4r`, disk: `${LJIMAGES}/dos`, argv: ['c4dos32.c4r'], mhz: 400,
           mem: 256, persist: 'c4dos', uploadsHome: true },
  // The Build Ladder (build-images.sh, libjs/images/ladder;
  // docs/c4dos-ladder.md): C4DOS with the games, and what it takes to
  // climb in one sitting -- BUILD compiles C4KE, dosload boots it, C4KE
  // builds C4IX with b4ke and kboot boots that. 128 MB, because C4KE
  // keeps what its tasks allocate until it stops. Drive 1 is a store of
  // its own, `ladder` (docs/grin-plan.md 3.8): bbsave, save and C4IX's
  // persist write there.
  'c4dos-ladder': { label: 'C4DOS Build Ladder', image: `${LJIMAGES}/ladder/c4dos32.c4r`, disk: `${LJIMAGES}/ladder`,
                    argv: ['c4dos32.c4r'], mhz: 400, mem: 128, persist: 'ladder' },
  // The games with no operating system under them, from the games disk
  // (build-images.sh, src/c4bb/images/games), which stays flat: a bare
  // game opens its files from the root, where the page's C4DOS disk has
  // directories. libc's bare.c writes their saves and settings to drive
  // 1, each game's own store, and reads it before the disk.
  // Wolfenstein 3D with no operating system under it (games/wolf3d/plat-bare.c),
  // and on C4IX drawing on the display itself rather than in a window
  // (wolf3d --direct, like raycast -G). The game times itself against the
  // machine's clock, so these are paced, at a clock it can keep up with.
  wolf3d: { label: 'Wolfenstein 3D (bare machine)', image: `${DISKS}/games/wolf3d.c4r`, disk: `${DISKS}/games`,
            argv: ['wolf3d.c4r'], mhz: 400, persist: 'wolf3d' },
  // ... and the registered game (games/wolf3d, wolf3d6), whose files are
  // the person's own: Uploads put them on the disk. Its saves (.WL6) sit
  // beside the shareware's (.WL1) in the one Wolfenstein store.
  wolf3d6: { label: 'Wolfenstein 3D, registered (bare machine)', image: `${DISKS}/games/wolf3d6.c4r`,
             disk: `${DISKS}/games`, argv: ['wolf3d6.c4r'], mhz: 400, persist: 'wolf3d' },
  doom: { label: 'Doom (bare machine)', image: `${DISKS}/games/doom.c4r`, disk: `${DISKS}/games`,
          argv: ['doom.c4r'], mhz: 400, persist: 'doom' },
  // ... and the person's own IWAD (doom.wad, doom2.wad, plutonia.wad,
  // tnt.wad), which the Uploads put in doom/ or at the root (doom -home,
  // games/doom/README.md): read whole when it opens, Doom II's 14 MB
  'doom-full': { label: 'Doom, your files (bare machine)', image: `${DISKS}/games/doom.c4r`, disk: `${DISKS}/games`,
                 argv: ['doom.c4r', '-home'], mhz: 400, mem: 128, persist: 'doom' },
  // ... or one of them by name (-iwad), when there are several
  ...Object.fromEntries([['doom1', 'The Ultimate Doom', 'doom.wad'], ['doom2', 'Doom II', 'doom2.wad'],
                         ['tnt', 'Final Doom: TNT', 'tnt.wad'], ['plutonia', 'Final Doom: Plutonia', 'plutonia.wad']]
    .map(([k, what, wad]) => [`${k}-full`, { label: `Doom, your files: ${what} (bare machine)`, image: `${DISKS}/games/doom.c4r`,
      disk: `${DISKS}/games`, argv: ['doom.c4r', '-home', '-iwad', wad], mhz: 400, mem: 128, persist: 'doom' }])),
  // OpenTyrian (games/tyrian), where Tyrian's data was there to put on
  // the disk (games/tyrian/data/README.md; left off the menu below where
  // it was not)
  tyrian: { label: 'Tyrian (bare machine)', image: `${DISKS}/games/tyrian.c4r`, disk: `${DISKS}/games`,
            argv: ['tyrian.c4r'], mhz: 400, persist: 'tyrian' },
  // ... and from the person's own tyrian21.zip, which the Uploads take
  // apart into tyrian/ (tyrian --home, uploads.js): the page never has
  // Tyrian's data, whose licence lets nobody pass it on
  'tyrian-full': { label: 'Tyrian, your files (bare machine)', image: `${DISKS}/games/tyrian.c4r`, disk: `${DISKS}/games`,
                   argv: ['tyrian.c4r', '--home'], mhz: 400, persist: 'tyrian' },
  // Rise of the Triad (games/rott), the shareware episode
  rott: { label: 'Rise of the Triad (bare machine)', image: `${DISKS}/games/rott.c4r`, disk: `${DISKS}/games`,
          argv: ['rott.c4r'], mhz: 400, persist: 'rott' },
  // ... and the registered game, rottreg, from the person's own DARKWAR
  // files, which the Uploads put in rott/ or at the root (games/rott/README.md).
  // A store of its own: its saved games are not the shareware's.
  rottreg: { label: 'Rise of the Triad, your files (bare machine)', image: `${DISKS}/games/rottreg.c4r`,
             disk: `${DISKS}/games`, argv: ['rottreg.c4r'], mhz: 400, persist: 'rottreg' },
  // Quake (games/quake), the shareware episode. The bare libc holds a file in
  // memory whole, and its pak is 18 MB.
  quake: { label: 'Quake (bare machine)', image: `${DISKS}/games/quake.c4r`, disk: `${DISKS}/games`,
           argv: ['quake.c4r'], mhz: 400, mem: 128, persist: 'quake' },
  // ... and the registered game from the person's own pak1.pak (and
  // pak0.pak), which the Uploads put in quake/ or at the root (quake -home,
  // games/quake/README.c4.md): 18 and 34 MB, each read whole when it opens
  'quake-full': { label: 'Quake, your files (bare machine)', image: `${DISKS}/games/quake.c4r`, disk: `${DISKS}/games`,
                  argv: ['quake.c4r', '-home'], mhz: 400, mem: 256, persist: 'quake' },
  // Duke Nukem 3D (games/duke3d), the shareware episode; and the full game
  // from the person's own DUKE3D.GRP, which the Uploads put on the disk
  // (duke3d -home). The bare libc holds a file in memory whole, and the
  // Atomic Edition's GRP is 44 MB: read into a buffer that doubles as it
  // fills, 32 MB and 64 MB at once, which 128 MB did not have room for
  // (160 MB did; more for the bigger screen sizes).
  duke3d: { label: 'Duke Nukem 3D (bare machine)', image: `${DISKS}/games/duke3d.c4r`, disk: `${DISKS}/games`,
            argv: ['duke3d.c4r'], mhz: 400, mem: 64, persist: 'duke3d' },
  'duke3d-full': { label: 'Duke Nukem 3D, your files (bare machine)', image: `${DISKS}/games/duke3d.c4r`,
                   disk: `${DISKS}/games`, argv: ['duke3d.c4r', '-home'], mhz: 400, mem: 192, persist: 'duke3d' },
  // Shadow Warrior (games/sw), the shareware episode; and the full game
  // from the person's own SW.GRP, which the Uploads put on the disk (sw
  // -home). Read whole, as Duke's: the shareware's GRP is 26 MB, the
  // registered game's 47 MB.
  sw: { label: 'Shadow Warrior (bare machine)', image: `${DISKS}/games/sw.c4r`, disk: `${DISKS}/games`,
        argv: ['sw.c4r'], mhz: 400, mem: 128, persist: 'sw' },
  'sw-full': { label: 'Shadow Warrior, your files (bare machine)', image: `${DISKS}/games/sw.c4r`,
               disk: `${DISKS}/games`, argv: ['sw.c4r', '-home'], mhz: 400, mem: 192, persist: 'sw' },
  'wolf3d-c4ix': { label: 'Wolfenstein 3D (C4IX, direct)', image: KERNEL('c4ix32.c4r', 'c4ix.c4r'), disk: `${DISKS}/disk`,
                   argv: ['c4ix32.c4r', '-e', 'persist -d 60 &', '-e', 'wolf3d --direct'], persist: 'c4ix', mhz: 400, mmu: true },
  // Linux on OpenRISC 1000: jor1k's machine, not c4m's (../or1k.js), beside
  // C4IX for comparison; its sysroot (kernel and files) is served beside
  // the page: ../or1k/sysroot, or the site's (site.js `or1k`)
  'linux-openrisc1000': { label: 'Linux on OpenRISC 1000 (jor1k)', or1k: true, mem: 64, argv: [] },
  'gui-demo': { label: 'GUI demo (bare machine)', image: `${IMAGES}/gui-demo.c4r`, disk: null, argv: ['gui-demo.c4r'] },
  // Computes every pixel itself, so it claims a faster clock than c4bb's 20 MHz.
  'fb-demo': { label: 'Framebuffer demo (bare machine)', image: `${IMAGES}/fb-demo.c4r`, disk: null, argv: ['fb-demo.c4r'], mhz: 100 },
  'snd-demo': { label: 'Sound card demo (bare machine)', image: `${IMAGES}/snd-demo.c4r`, disk: null, argv: ['snd-demo.c4r'] },
  // The raycaster drawing 640x480 on the display, as fast as the host can:
  // unpaced, so the frame rate is the machine's and the display path's.
  raycast: { label: 'Raycast 640x480 (bare machine)', image: `${DISKS}/disk/raycast.c4r`, disk: null,
             argv: ['raycast.c4r', '31x31', '-G', '640x480'], unpaced: true },
};

// The games are optional (games/README.md): one not built here is not on
// the games disk, and its system is left off the menu
const onDisk = async d => {
  try {
    const r = await fetch(`${d}/index.json`);
    return r.ok ? new Set((await r.json()).map(e => e[0])) : new Set();
  } catch { return new Set(); }
};
const GAMES = await onDisk(`${DISKS}/games`);
for (const [k, s] of Object.entries(SYSTEMS))
  if (s.disk === `${DISKS}/games` && !GAMES.has(s.image.split('/').pop())) delete SYSTEMS[k];
// ... nor is Tyrian, where its data was not there to put on the disk (the
// site's): tyrian-full plays the person's own
if (!GAMES.has('tyrian/data/tyrian1.lvl')) delete SYSTEMS.tyrian;
// The C4PC hypervisor (docs/c4pc-hypervisor.md, "In the browser"): C4IX as
// VM 0, the control, its desktop Machines and `vm`; its guests machines of
// their own on threads of their own (hv.js, hvhub.js), their systems the
// page's: C4IX, C4KE and C4DOS -- and Linux on OpenRISC 1000, jor1k's machine
// (../or1k.js), its sysroot beside the page. It needs threads: a cross-origin isolated page
const OR1K_SYSROOT = new URL(SITE.or1k || '../or1k/sysroot/', location.href).href;
const HV_SYSTEMS = {
  c4ix: { image: SYSTEMS.c4ix.image, disk: SYSTEMS.c4ix.disk },
  'linux-openrisc1000': { arch: 'or1k', sysroot: OR1K_SYSROOT, image: OR1K_SYSROOT + 'or1k/vmlinux.bin.bz2', disk: OR1K_SYSROOT },
  c4ke: { image: SYSTEMS.c4ke.image, disk: SYSTEMS.c4ke.disk },
  ...(SYSTEMS.c4dos ? { c4dos: { image: SYSTEMS.c4dos.image, disk: SYSTEMS.c4dos.disk, mhz: SYSTEMS.c4dos.mhz } } : {}),
};
SYSTEMS.hv = {
  label: 'C4PC hypervisor', image: SYSTEMS.c4ix.image, disk: SYSTEMS.c4ix.disk,
  argv: ['c4ix32.c4r', '--desktop', '--no-top'], persist: 'c4pc-hv', mmu: true, mem: 256, hv: true,
};

const $ = id => document.getElementById(id);
const UPLOADS = 'uploads';   // the IndexedDB medium the Uploads are kept in (page.js)
const params = new URLSearchParams(location.search);
const which = params.get('system') || 'c4ix';

const sel = $('system');
for (const [k, s] of Object.entries(SYSTEMS)) sel.add(new Option(s.label, k, false, k === which));
if (params.get('image')) sel.add(new Option(params.get('image').split('/').pop(), 'custom', true, true));
sel.addEventListener('change', () => {
  const p = new URLSearchParams(location.search);
  p.delete('image'); p.delete('disk');
  p.set('system', sel.value);
  location.search = p.toString();
});

const sys = params.get('image')
  ? { image: params.get('image'), disk: params.get('disk'), argv: [params.get('image').split('/').pop()] }
  : SYSTEMS[which] || SYSTEMS.c4ix;

// The MMU: fitted by default on a system that has one (C4IX's), since
// 2026-12-03; ?mmu=0 leaves it out, and a site may (site.js `mmu: false`).
// Until then it was off for its cost (docs/c4ix-mmu.md 12).
const mmuDefault = !!sys.mmu && SITE.mmu !== false;

// The network card (net.js), ?net:
//   (none)  on C4IX's systems and C4DOS (?system=c4dos: NET.SYS,
//           plan-c4dos-net.md D3), a card on the relay (?relay, else the
//           site's, else relay.jaithe.dev): jor1k's network, the internet
//           through the relay's NAT, an address leased by DHCP; other
//           systems none
//   relay   ... on any system
//   0       no card: loopback alone
//   N       a card on a hub that is the tabs of this page (a
//           BroadcastChannel): this tab machine N, 10.4.0.N+1
// The relay's URL may be relative, or http(s): it is made ws(s) here.
function relayUrl() {
  const u = new URL(params.get('relay') || RELAY_DEFAULT, location.href);
  if (u.protocol === 'http:') u.protocol = 'ws:';
  else if (u.protocol === 'https:') u.protocol = 'wss:';
  return u.href;
}
function netOpt() {
  const n = params.get('net') || '';
  if (n === '0' || n === 'off') return null;
  if (n === 'relay' || (n === '' && (/c4ix\d*\.c4r$/.test(sys.image || '') || sys.or1k || sys === SYSTEMS.c4dos))) {
    try { return { relay: relayUrl() }; } catch { return null; }
  }
  if (!n) return null;
  return { channel: 'c4net', id: Math.max(1, Math.min(253, Number(n) || 1)) };
}

const status = $('status');
const kbd = $('kbd');
const term = $('terminal');
const canvas = $('display');
const info = $('display-info');

function fmtRate(ips) {
  return ips >= 1e6 ? (ips / 1e6).toFixed(1) + 'M' : ips >= 1e3 ? (ips / 1e3).toFixed(0) + 'k' : String(ips);
}
// shorter, for a figure per CPU: 390M, 98M, 9.8M, 1.2G, 640k
function fmtShort(ips) {
  const u = ips >= 1e9 ? [1e9, 'G'] : ips >= 1e6 ? [1e6, 'M'] : ips >= 1e3 ? [1e3, 'k'] : [1, ''];
  const x = ips / u[0];
  return (x >= 10 || u[0] === 1 ? Math.round(x) : x.toFixed(1)) + u[1];
}
// the status line's speed: with one CPU its figure; with more, each CPU's
// and their sum, as "inst/s 98M 97M 99M 96M = 390M" (worker.js cpuIps)
function fmtSpeed(s) {
  const c = s.cpuIps;
  if (!c || c.length < 2) return `${fmtRate(c ? c[0] : s.ips)} inst/s`;
  return `inst/s ${c.map(fmtShort).join(' ')} = ${fmtShort(c.reduce((a, b) => a + b, 0))}`;
}

const extraArgs = (params.get('args') || '').split(/\s+/).filter(Boolean);
const opts = {
  ...sys,
  argv: sys.argv.concat(extraArgs),
  terminal: term,
  display: canvas,
  // 200 MHz (100 until 2026-12-03): the interpreter manages well over that
  // on a desktop, an idle machine sleeps whatever the figure, and at c4bb's
  // 20 a full-screen program in the C4IX desktop managed a few frames a second.
  mhz: Number(params.get('mhz')) || sys.mhz || 200,
  unpaced: params.has('fast') || !!sys.unpaced,
  realtime: params.get('realtime') !== '0',
  fpu: params.get('fpu') !== '0',
  accel: params.get('accel') !== '0',  // the accelerators (accel.js, docs/accel.md)
  osAccel: params.get('osaccel') !== '0',  // ... C4IX's own among them, which its Settings may turn
  arenaMb: Number(params.get('mem')) || sys.mem || 64,
  shared: params.get('shared') !== '0',
  snd: params.get('snd') !== '0',
  music: params.get('music') || 'opl',
  soundfont: params.get('soundfont') || '',
  midiOut: params.get('midiout') || '',
  cpus: Number(params.get('cpus')) || 0,
  parallel: params.has('parallel'),
  mmu: (params.get('mmu') ?? (mmuDefault ? '1' : '0')) === '1',
  persist: params.get('persist') === '0' ? null : sys.persist || null,
  persistReset: params.get('persist') === 'reset',
  uploads: params.get('uploads') === '0' ? null : UPLOADS,
  uploadsHome: !!sys.uploadsHome,
  // the network card (net.js): netOpt below
  net: netOpt(),
};
// the hypervisor's control, VM 0: two CPUs of its own on threads (as c4pc
// gives VM 0 two of four or more processors), the rest the guests'
const PROCESSORS = Math.max(4, navigator.hardwareConcurrency || 4);
if (sys.hv) {
  if (!params.get('cpus')) opts.cpus = 2;
  if (!params.has('parallel')) opts.parallel = true;
  // the machines' switch (hvnet.js): a channel of this page's alone; VM 0
  // on it as 10.4.0.1, the router 10.4.0.254 its way out, through the relay
  // (?relay=URL, the site's, else this server's /relay)
  const { newChannel, ROUTE } = await import('../hvnet.js');
  const channel = newChannel();
  // (the relay as the page's own card would have it: relayUrl; ?relay=0 or ?net=0 none)
  let relay = '';
  try { if (params.get('relay') !== '0' && params.get('net') !== '0') relay = relayUrl(); } catch { relay = ''; }
  opts.net = { channel, id: 0, hv: true, name: 'control', route: ROUTE };
  opts.hv = {
    control: true, systems: HV_SYSTEMS, net: { channel, relay },
    memMb: Number(params.get('hvmem')) || 3072,
    hostInfo: [
      `processor ${(navigator.userAgentData?.brands || []).filter(x => !/Not/.test(x.brand)).map(x => `${x.brand} ${x.version}`).pop() || navigator.userAgent.split(' ').pop()} on ${navigator.userAgentData?.platform || navigator.platform || 'this computer'}`,
      `processors ${PROCESSORS} (VM 0 on ${opts.cpus || 1}, a thread each guest's CPU)`,
      'host browser (libjs, the page\'s C4PC hypervisor)', 'images host',
      `memory ${Number(params.get('hvmem')) || 3072} MB`,
      globalThis.crossOriginIsolated ? 'threads yes' : 'threads no (the page is not cross-origin isolated)',
    ],
  };
}
// Configuration: the URL's parameters (above) as a form. OK writes the ones
// that differ from their defaults into the URL, keeps any it does not know,
// and so boots the machine again with them. A text box takes any value and
// suggests the usual ones. Two tabs: Machine (what it is) and Other
// (everything else: the ones an entry has no tab for).
const CONFIG = [
  { key: 'system', label: 'System', kind: 'select', def: 'c4ix', tab: 'machine',
    options: Object.entries(SYSTEMS).map(([k, s]) => [k, s.label]) },
  { key: 'mhz', label: 'Speed (MHz)', kind: 'text', tab: 'machine', options: ['20', '50', '100', '200', '400', '800'],
    help: `paced to this clock; empty is the system's own (${sys.mhz || 200})` },
  { key: 'cpus', label: 'Processors', kind: 'text', tab: 'machine', options: ['1', '2', '4', '8'],
    help: 'empty or 1 is one; more are simulated, taking turns' },
  { key: 'parallel', label: 'A thread each', kind: 'flag', tab: 'machine',
    help: 'several processors at once, each on a worker (needs the page cross-origin isolated)' },
  { key: 'net', label: 'Network', kind: 'text', tab: 'machine', options: ['', '0', 'relay', '1', '2', '3'],
    help: "empty: C4IX's systems on the relay below, the internet (relay: any system); 0: no network card, loopback alone; " +
      "N: this tab machine N (10.4.0.N+1) on a network of this page's tabs -- ping vm2 from the tab that is 1" },
  { key: 'relay', label: 'Relay', kind: 'text', tab: 'machine', options: [RELAY_DEFAULT, '/relay', 'wss://relay.widgetry.org/'],
    help: `a jor1k relay (websockproxy): a WebSocket whose messages are Ethernet frames, an address by DHCP, NAT to the internet; empty is ${RELAY_DEFAULT}; /relay is this page's own server's (serve.mjs)` },
  { key: 'mmu', label: 'MMU', kind: 'select', tab: 'machine', def: mmuDefault ? '1' : '0',
    options: [['0', 'off'], ['1', 'on: C4IX gives each program its own memory']],
    help: 'paged memory with protection: a program that writes where it should not is stopped, and nothing else is hurt (C4IX only)' },
  { key: 'accel', label: 'Accelerators', kind: 'onoff', def: true, tab: 'machine',
    help: "loops a program hands to the browser, one instruction however much they do: Duke Nukem 3D's and Quake's drawing, C4IX's unpacking (docs/accel.md)" },
  { key: 'osaccel', label: 'C4IX accelerators', kind: 'onoff', def: true, tab: 'machine',
    help: "C4IX's own: its gzip and CRC-32, so the root archive unpacks at boot in a fraction of the time; the desktop's Settings turns them too, and this follows" },
  { key: 'mem', label: 'Memory (MB)', kind: 'text', tab: 'machine', options: ['32', '64', '128', '256'],
    help: `the arena; empty is the system's own (${sys.mem || 64})` },
  { key: 'snd', label: 'Sound card', kind: 'onoff', def: true },
  { key: 'music', label: 'Music', kind: 'select', def: 'opl',
    options: [['opl', 'AdLib (OPL FM synthesis)'], ['gm', 'General MIDI: a SoundFont from the Uploads'],
      ['midi', "General MIDI: the computer's own synth (Web MIDI)"]],
    help: "Doom, Duke Nukem 3D and Rise of the Triad play their music in General MIDI, as on a Sound Canvas; the other games have only the AdLib's" },
  { key: 'soundfont', label: 'SoundFont', kind: 'text', options: [],
    help: 'which upload (.sf2, .sf3, .dls) General MIDI plays with; empty: the first in /home/soundfonts, else the first' },
  { key: 'fpu', label: 'FPU', kind: 'onoff', def: true, help: 'off: floats in software' },
  { key: 'realtime', label: 'Keep the wall clock', kind: 'onoff', def: true,
    help: 'off: when the host cannot keep up, the machine slows down instead of dropping frames' },
  { key: 'fast', label: 'Unpaced', kind: 'flag', help: 'as fast as the host can, whatever the MHz' },
  { key: 'debug', label: 'Debugger', kind: 'select', def: '0',
    options: [['0', 'off'], ['1', 'on: its panel, below'], ['wait', 'on, the machine stopped before its first instruction'],
      ['ws', 'on, for c4dbg or VS Code: a port on the page\'s server (serve.mjs)']],
    help: 'breakpoints in the source, stepping, the backtrace, registers, C4IX\'s tasks (docs/debugger.md)' },
  { key: 'shared', label: 'Shared display path', kind: 'onoff', def: true,
    help: 'off: the message path even when the page is cross-origin isolated' },
  { key: 'persist', label: 'Saved files', kind: 'select', def: '',
    options: [['', 'kept between visits'], ['0', 'not kept'], ['reset', 'forgotten, then kept']] },
  { key: 'args', label: 'Arguments', kind: 'text', options: [],
    help: "more for the system's program, after its own (wolf3d: --secrets --nodeath)" },
  { key: 'image', label: 'Image URL', kind: 'text', options: [], help: 'any other image instead of the system' },
  { key: 'disk', label: 'Disk URL', kind: 'text', options: [], help: 'its disk (a directory with an index.json)' },
];

// Presets on the Machine tab: the processors and how they run. Each
// fills those two fields in, and OK boots with them as with any other.
const PRESETS = [
  { label: 'Single Core', cpus: '', parallel: false, help: 'one processor' },
  { label: 'Dual CPU', cpus: '2', parallel: true, help: 'two processors, a thread each' },
  { label: 'Quad CPU', cpus: '4', parallel: true, help: 'four processors, a thread each' },
  { label: 'Octo CPU', cpus: '8', parallel: true, help: 'eight processors, a thread each' },
];
const TABS = [['machine', 'Machine'], ['other', 'Other']];

const cfgDialog = $('config');
const cfgFields = $('config-fields');
const cfgInputs = {};
const cfgTabs = document.createElement('div');
cfgTabs.className = 'cfg-tabs';
cfgTabs.setAttribute('role', 'tablist');
const cfgPanels = {};
for (const [t, name] of TABS) {
  const b = document.createElement('button');
  b.type = 'button';
  b.textContent = name;
  b.setAttribute('role', 'tab');
  b.dataset.tab = t;
  b.addEventListener('click', () => cfgTab(t));
  cfgTabs.append(b);
  const panel = document.createElement('div');
  panel.className = 'cfg-panel';
  panel.setAttribute('role', 'tabpanel');
  cfgPanels[t] = panel;
}
cfgFields.append(cfgTabs);
// the presets, first on the Machine tab
const cfgPresets = document.createElement('div');
cfgPresets.className = 'cfg-presets';
for (const pr of PRESETS) {
  const b = document.createElement('button');
  b.type = 'button';
  b.textContent = pr.label;
  b.title = pr.help;
  b.addEventListener('click', () => {
    cfgInputs.cpus.value = pr.cpus;
    cfgInputs.parallel.checked = pr.parallel;
    cfgPresetShow();
  });
  pr.button = b;
  cfgPresets.append(b);
}
const presetLabel = document.createElement('label');
presetLabel.textContent = 'Preset';
cfgPanels.machine.append(presetLabel, cfgPresets);
for (const t of Object.keys(cfgPanels)) cfgFields.append(cfgPanels[t]);
function cfgTab(t) {
  for (const b of cfgTabs.children) b.setAttribute('aria-selected', String(b.dataset.tab === t));
  for (const [k, panel] of Object.entries(cfgPanels)) panel.hidden = k !== t;
}
// the preset the two fields now say, marked
function cfgPresetShow() {
  const cpus = cfgInputs.cpus.value.trim() === '1' ? '' : cfgInputs.cpus.value.trim();
  for (const pr of PRESETS)
    pr.button.classList.toggle('on', pr.cpus === cpus && (pr.parallel === cfgInputs.parallel.checked || !pr.cpus));
}
for (const c of CONFIG) {
  const panel = cfgPanels[c.tab || 'other'];
  const id = `cfg-${c.key}`;
  const label = document.createElement('label');
  label.htmlFor = id;
  label.textContent = c.label;
  let input;
  if (c.kind === 'select') {
    input = document.createElement('select');
    for (const [v, t] of c.options) input.add(new Option(t, v));
  } else if (c.kind === 'flag' || c.kind === 'onoff') {
    input = document.createElement('input');
    input.type = 'checkbox';
  } else {
    input = document.createElement('input');
    input.type = 'text';
    input.autocomplete = 'off';
    input.spellcheck = false;
    if (c.options.length) {
      const list = document.createElement('datalist');
      list.id = `${id}-list`;
      for (const v of c.options) list.append(new Option(v));
      panel.append(list);
      input.setAttribute('list', list.id);
    }
  }
  input.id = id;
  cfgInputs[c.key] = input;
  panel.append(label, input);
  if (c.help) {
    const help = document.createElement('div');
    help.className = 'help';
    help.textContent = c.help;
    panel.append(help);
  }
}
cfgInputs.cpus.addEventListener('input', cfgPresetShow);
cfgInputs.parallel.addEventListener('change', cfgPresetShow);

// the form from a URL's parameters
function cfgLoad(p) {
  for (const c of CONFIG) {
    const input = cfgInputs[c.key];
    if (c.kind === 'flag') input.checked = p.has(c.key);
    else if (c.kind === 'onoff') input.checked = p.get(c.key) !== '0';
    else if (c.kind === 'select') input.value = p.get(c.key) ?? c.def;
    else input.value = p.get(c.key) ?? '';
  }
  if (p.get('image')) cfgInputs.system.value = which;
  if (p.has('debug') && !p.get('debug')) cfgInputs.debug.value = '1';   // ?debug, as ?debug=1
  cfgPresetShow();
}

// the URL's parameters from the form: the defaults left out, others kept
function cfgParams() {
  const p = new URLSearchParams(location.search);
  for (const c of CONFIG) {
    const input = cfgInputs[c.key];
    p.delete(c.key);
    if (c.kind === 'flag') { if (input.checked) p.set(c.key, ''); }
    else if (c.kind === 'onoff') { if (!input.checked) p.set(c.key, '0'); }
    else if (c.kind === 'select') { if (input.value !== c.def) p.set(c.key, input.value); }
    else if (input.value.trim() !== '') p.set(c.key, input.value.trim());
  }
  // a flag is there or not: ?fast, not ?fast=
  return p.toString().replace(/=(&|$)/g, '$1');
}

$('configure').addEventListener('click', () => {
  cfgLoad(new URLSearchParams(location.search));
  cfgTab('machine');
  cfgDialog.showModal();
});
$('config-cancel').addEventListener('click', () => cfgDialog.close());
$('config-defaults').addEventListener('click', () => cfgLoad(new URLSearchParams()));
$('config-form').addEventListener('submit', e => {
  e.preventDefault();
  const q = cfgParams();
  cfgDialog.close();
  if (q !== location.search.replace(/^\?/, '')) location.search = q;
});

// the debugger (?debug): its server in the worker, its panel (debug.js)
// below the terminal and the display; not jor1k's machine
const debugOn = params.has('debug') && params.get('debug') !== '0' && !sys.or1k;
// ?debug=ws: the client is not the panel but c4dbg or VS Code, through the
// page's server (its /dbg: serve.mjs, wsdbg.mjs)
const debugWs = debugOn && params.get('debug') === 'ws';
const panelOn = debugOn && !debugWs;
if (debugOn) opts.debug = { image: new URL(sys.image, location.href).href, wait: params.get('debug') === 'wait' };

// Linux on OpenRISC 1000 is jor1k's machine (or1k.js), with C4M's events and calls
if (sys.or1k) opts.sysroot = OR1K_SYSROOT;
const vm = sys.or1k ? new (await import('../or1k.js')).Or1kMachine(opts) : new C4M(opts);
window.c4m = vm;
// ... its panel listening before the machine boots, which says the server is there
if (panelOn) {
  const { DebugPanel } = await import('./debug.js');
  $('debug-pane').hidden = false;
  document.body.classList.add('debugging');
  new DebugPanel(vm, { el: $('debug-pane'), image: sys.image, disk: sys.disk });
}

// ?debug=ws: the debugger's wire on a WebSocket to the page's server,
// which says the port it gave it; its client coming and going told to the
// worker (a client that goes leaves the machine running, nothing set)
if (debugWs) {
  const pill = document.createElement('span');
  pill.id = 'dbg-ws';
  pill.className = 'pill';
  pill.textContent = 'debugger: connecting';
  status.before(pill);
  const u = new URL(`/dbg${params.get('dbgport') ? `?port=${Number(params.get('dbgport'))}` : ''}`, location.href);
  u.protocol = u.protocol === 'https:' ? 'wss:' : 'ws:';
  const ws = new WebSocket(u);
  let client = false, port = 0;
  const say = () => {
    pill.textContent = port ? `debugger: port ${port}${client ? ', attached' : ''}` : pill.textContent;
    pill.title = port ? `on the page's server's host: node tools/c4dbg.mjs --port ${port}, or VS Code's attach to port ${port}` : '';
    pill.classList.toggle('live', client);
  };
  vm.on('dbg', d => { if (client && ws.readyState === 1) ws.send(JSON.stringify({ t: 'd', d })); });
  ws.onmessage = e => {
    let m;
    try { m = JSON.parse(e.data); } catch { return; }
    if (m.t === 'd') vm.dbgSend(m.d);
    else if (m.t === 'port') { port = m.port; say(); }
    else if (m.t === 'come') { client = true; vm.dbgClient(true); say(); }
    else if (m.t === 'gone') { client = false; vm.dbgClient(false); say(); }
    else if (m.t === 'error') pill.textContent = `debugger: ${m.message}`;
  };
  ws.onerror = () => { pill.textContent = 'debugger: the page\'s server has no /dbg (serve.mjs)'; };
  ws.onclose = () => { if (client) vm.dbgClient(false); client = false; pill.classList.remove('live'); if (port) pill.textContent = 'debugger: the link to the page\'s server closed'; };
  window.c4dbgWs = { get port() { return port; }, get client() { return client; } };
}

vm.on('loading', ({ n, of }) => { status.textContent = `loading disk ${n}/${of}`; });
vm.on('status', s => {
  if (s.state === 'loading') return;
  // C4IX's Settings turned its accelerators: the URL follows, so the next
  // boot (and the Configuration dialog) keeps what it chose
  if (opts.accel && typeof s.osAccel === 'boolean' && s.osAccel !== opts.osAccel) {
    opts.osAccel = s.osAccel;
    const p = new URLSearchParams(location.search);
    if (s.osAccel) p.delete('osaccel'); else p.set('osaccel', '0');
    const q = p.toString();
    history.replaceState(history.state, '', location.pathname + (q ? '?' + q : '') + location.hash);
  }
  const parts = s.or1k ? [s.state, `${fmtRate(s.ips || 0)} inst/s`, `${s.mb || '-'} MB`, `t ${((s.simMs || 0) / 1000).toFixed(1)}s`]
    : [s.state, fmtSpeed(s), `cpu ${Math.round((s.busy || 0) * 100)}%`, `t ${((s.simMs || 0) / 1000).toFixed(1)}s`];
  status.textContent = parts.join(' · ');
  if (s.or1k) info.textContent = vm.fbUsed ? '640×400 framebuffer' : 'framebuffer: nothing drawn yet';
  if (s.gui && s.gui.attached)
    info.textContent = `${s.gui.w}×${s.gui.h} ×${canvas.dataset.scale || '1'} · ${s.gui.presents + s.gui.flips} frames${s.gui.shared ? ' · shared' : ''}`;
});
vm.on('kbd', ({ raw }) => updateKbd());
vm.on('exit', e => { status.textContent = `halted, status ${e.status} after ${e.cycles} cycles`; });
vm.on('error', e => { status.textContent = e.message; });
// how the music plays (page.js's musicFor), when it is not the AdLib or
// the AdLib was not what was asked for
const musicEl = document.createElement('span');
musicEl.id = 'music';
status.after(musicEl);
vm.on('music', m => {
  const what = m.music === 'gm' ? `General MIDI · ${m.name}` : m.music === 'midi' ? `General MIDI · ${m.name}` : 'AdLib';
  musicEl.textContent = m.music === 'opl' && !m.why ? '' : `music: ${what}${m.why ? ` (${m.why})` : ''}`;
  musicEl.title = m.why || '';
});

function updateKbd() {
  const focused = document.activeElement === term;
  kbd.classList.toggle('live', focused && !vm.raw);
  kbd.classList.toggle('raw', focused && vm.raw);
  kbd.textContent = !focused ? 'click to type' : vm.raw ? 'typing · raw' : 'typing';
}
term.addEventListener('focus', updateKbd);
term.addEventListener('blur', updateKbd);
term.focus();

// ---- the splitter, and the display scaled to its pane ----------------------
// The terminal's width is dragged; the display takes the rest, and the
// canvas is scaled to fit it, keeping its shape. When a whole-number scale
// (1x, 2x, ...) is within 5% of the best fit, it snaps to that and draws
// with sharp pixels; otherwise it scales smoothly. (Within 15% it was:
// 1024x768 in a pane that fits it 1.13 times was left at 1x, with a
// border of an eighth all round.)
const panes = $('panes'), splitter = $('splitter'), wrap = $('display-wrap');
const TERM_W_KEY = 'c4m.js:term-w';
const setTermW = px => {
  const max = panes.clientWidth - 260;
  const w = Math.max(240, Math.min(max, Math.round(px)));
  panes.style.setProperty('--term-w', w + 'px');
  return w;
};
try { const saved = Number(localStorage.getItem(TERM_W_KEY)); if (saved) setTermW(saved); } catch { /* no storage */ }
splitter.addEventListener('pointerdown', e => {
  splitter.setPointerCapture(e.pointerId);
  splitter.classList.add('dragging');
  const x0 = e.clientX, w0 = $('term-pane').getBoundingClientRect().width;
  const move = ev => { setTermW(w0 + ev.clientX - x0); fitDisplay(); };
  const up = () => {
    splitter.removeEventListener('pointermove', move);
    splitter.removeEventListener('pointerup', up);
    splitter.classList.remove('dragging');
    try { localStorage.setItem(TERM_W_KEY, String(Math.round($('term-pane').getBoundingClientRect().width))); } catch { /* no storage */ }
  };
  splitter.addEventListener('pointermove', move);
  splitter.addEventListener('pointerup', up);
  e.preventDefault();
});
splitter.addEventListener('dblclick', () => {
  panes.style.removeProperty('--term-w');
  try { localStorage.removeItem(TERM_W_KEY); } catch { /* no storage */ }
  fitDisplay();
});
// ... and with the debugger (?debug), the divider above its panel: its
// height dragged, kept as the terminal's width is; the display refits
// (the ResizeObserver below)
if (panelOn) {
  const ds = $('dbg-splitter'), DBG_H_KEY = 'c4m.js:dbg-h';
  ds.hidden = false;
  const setDbgH = px => {
    const h = Math.max(160, Math.min(panes.clientHeight - 120, Math.round(px)));
    panes.style.setProperty('--dbg-h', h + 'px');
    return h;
  };
  try { const saved = Number(localStorage.getItem(DBG_H_KEY)); if (saved) setDbgH(saved); } catch { /* no storage */ }
  ds.addEventListener('pointerdown', e => {
    ds.setPointerCapture(e.pointerId);
    ds.classList.add('dragging');
    const y0 = e.clientY, h0 = $('debug-pane').getBoundingClientRect().height;
    const move = ev => setDbgH(h0 - (ev.clientY - y0));
    const up = () => {
      ds.removeEventListener('pointermove', move);
      ds.removeEventListener('pointerup', up);
      ds.classList.remove('dragging');
      try { localStorage.setItem(DBG_H_KEY, String(Math.round($('debug-pane').getBoundingClientRect().height))); } catch { /* no storage */ }
    };
    ds.addEventListener('pointermove', move);
    ds.addEventListener('pointerup', up);
    e.preventDefault();
  });
  ds.addEventListener('dblclick', () => {
    panes.style.removeProperty('--dbg-h');
    try { localStorage.removeItem(DBG_H_KEY); } catch { /* no storage */ }
  });
}

function fitDisplay() {
  const r = wrap.getBoundingClientRect();
  const aw = r.width - 16, ah = r.height - 16;
  if (aw <= 0 || ah <= 0 || !canvas.width) return;
  const fit = Math.min(aw / canvas.width, ah / canvas.height);
  const whole = Math.floor(fit);
  const scale = whole >= 1 && whole >= fit * 0.95 ? whole : fit;
  canvas.style.width = Math.floor(canvas.width * scale) + 'px';
  canvas.style.height = Math.floor(canvas.height * scale) + 'px';
  canvas.classList.toggle('crisp', Number.isInteger(scale));
  canvas.dataset.scale = scale.toFixed(2);
}
new ResizeObserver(fitDisplay).observe(wrap);
vm.on('resize', () => requestAnimationFrame(fitDisplay));
// and whenever the canvas is sized at all: the worker says so ('resize')
// for the size registers, a program's attach, but a SIZE command in the
// shared ring -- the desktop's Settings, wk_screen -- sizes it in
// display.js without a word to the page, and the canvas kept the scale
// of the size before
new MutationObserver(() => requestAnimationFrame(fitDisplay))
  .observe(canvas, { attributes: true, attributeFilter: ['width', 'height'] });
fitDisplay();

// the hypervisor's guests (hvhub.js): their screens beside VM 0's, scaled as its is
if (sys.hv) {
  const { HvHub, openPcDisk, erasePcDisk } = await import('../hvhub.js');
  // its machines share memory with it (SharedArrayBuffer): a cross-origin isolated page alone
  if (!globalThis.crossOriginIsolated) {
    status.textContent = 'The C4PC hypervisor needs a cross-origin isolated page (serve.mjs --isolate, or coi.js): it is not here';
    throw new Error('the hypervisor: the page is not cross-origin isolated');
  }
  // the PC disk: VM 0's hd0, /vm on it (vm pcdisk: made and mounted, then
  // the machines that start at boot started), in this browser's storage;
  // ?pcdisk=erase starts it afresh, ?pcdisk=MB another size the first time
  // (8 GB by default; one made before keeps its own)
  let pc = null;
  try {
    if (params.get('pcdisk') === 'erase') {
      await erasePcDisk(null);
      const p = new URLSearchParams(location.search); p.delete('pcdisk');
      history.replaceState(history.state, '', location.pathname + (p.toString() ? '?' + p : '') + location.hash);
    }
    pc = await openPcDisk(Number(params.get('pcdisk')) || 8192);
    window.c4pcdisk = { kind: pc.kind, usage: pc.usage, sectors: pc.sectors };
    console.log(`the PC disk: ${pc.kind}, ${(pc.usage.bytes / 1048576).toFixed(1)} MB kept`);
    if (pc.kind !== 'opfs') status.textContent = `The PC disk is in ${pc.kind}: nothing on it is kept after this visit`;
    opts.hv.pcdisk = { sab: pc.sab, sectors: pc.sectors };
    opts.argv = opts.argv.concat(['-e', 'vm pcdisk']);
  } catch (e) { console.error('the PC disk:', e); }
  window.c4hv = new HvHub(vm, {
    pcdisk: pc,
    canvas, terminal: term, stage: wrap, termStage: $('term-pane'),
    systems: HV_SYSTEMS, parallel: !!globalThis.crossOriginIsolated,
    onShow: (id, name) => { info.textContent = id ? `vm${id} ${name} on the screen · Ctrl+Alt+Home: back to VM 0` : ''; },
    onNotice: text => { status.textContent = text; },
  });
}

try {
  await vm.start(opts);
} catch (e) {
  status.textContent = `could not boot: ${e.message}`;
  throw e;
}

$('reset').addEventListener('click', () => { vm.reset(); term.focus(); });
$('ctrlc').addEventListener('click', () => { vm.signal(2); term.focus(); });
$('pastebtn').addEventListener('click', () => vm.pasteClipboard());
// Reset Files: only where the page keeps the system's files (?persist=0
// has none), and only this system's store
const filesBtn = $('resetfiles');
const keptBy = sys.label || 'this system';
if (vm.persistName) {
  filesBtn.style.display = '';
  filesBtn.title = `forget every file ${keptBy} saved in this browser, and boot again from the disk as it ships`;
}
// A machine that has stopped (vm.exited) may be one that never booted: a
// page and disks of two publishes, as while one is going up (libjs/README.md,
// "Publishing"). Its saved files are untouched then, and a reload later
// boots them, so Reset Files says so before it forgets them (plan-pgup).
filesBtn.addEventListener('click', async () => {
  if (vm.exited && !confirm(`${keptBy} has stopped, and may never have booted (a new version of this page may be ` +
      'arriving: reload it in ten minutes). Your saved files are still kept. Reset Files erases them for good: ' +
      'download them first with Saved Files. Go on?')) return;
  if (!confirm(`Forget every change kept to ${keptBy}'s files -- what was saved, made and deleted -- ` +
               'and boot again from the disk as it ships?')) return;
  await vm.resetFiles();
  term.focus();
});

// ---- Uploads: the person's own files, on drive 0 (page.js, opts.uploads) ----
// Kept in IndexedDB, and given to the machine when it boots: adding or
// forgetting one changes nothing until Boot with them, which reloads the
// page (the system's saved files then are as the page's Reload leaves them).
//
// One medium, `uploads`, for every system, unlike the saved files: these
// are what the person brings (Wolfenstein's registered data, a WAD),
// read-only on drive 0 where every system reads -- the bare games, which
// look on drive 1 and then drive 0; C4DOS, which finds them on A: and
// lists them there (uploads.js adds them to A:'s c4dos.dir); C4IX, which
// lists them in /home (uploads.js again, and the manifest's hostdir) -- so
// one upload serves wolf3d6 on the bare machine and WOLF3D under C4DOS.
// Nothing a system writes goes here, and Reset Files leaves them alone:
// Uploads' own Forget and Forget all do that.
//
// Each upload goes in a folder, picked before the files are (FOLDERS,
// uploads.js): /home, or a game's own, /home/doom and the like, where
// that game looks first. Its name in the store is the folder's and the
// file's, "doom/doom2.wad"; one in /home is the file's alone, as before.
const upDialog = $('uploads'), upList = $('uploads-list'), upInput = $('uploads-input');
const upFolder = $('uploads-folder');
const upStore = () => vm.store || (vm.store = new MediaStore(indexedDbBackend()));
const fmtSize = n => n >= 1048576 ? (n / 1048576).toFixed(1) + ' MB' : n >= 1024 ? Math.round(n / 1024) + ' KB' : n + ' bytes';
for (const [f, label, what] of FOLDERS) {
  const o = document.createElement('option');
  o.value = f; o.textContent = label; if (what) o.title = what;
  upFolder.append(o);
}
// the folder last picked, for this browser (a convenience: /home without it)
try { const f = localStorage.getItem('c4m.uploadFolder'); if (FOLDERS.some(([k]) => k === f)) upFolder.value = f; } catch { /* no storage */ }
const folderHint = () => { $('uploads-folder-what').textContent = (FOLDERS.find(([f]) => f === upFolder.value) || [])[2] || ''; };
upFolder.addEventListener('change', () => {
  folderHint();
  try { localStorage.setItem('c4m.uploadFolder', upFolder.value); } catch { /* no storage */ }
});
folderHint();
async function upFiles() {
  // by folder, /home's first, then by name
  const key = n => { const [f, file] = uploadParts(n); return [f, file]; };
  try {
    return [...(await upStore().load(UPLOADS))].sort(([a], [b]) => {
      const [fa, na] = key(a), [fb, nb] = key(b);
      return fa !== fb ? (fa < fb ? -1 : 1) : na < nb ? -1 : na > nb ? 1 : 0;
    });
  } catch { return []; }
}
async function upShow() {
  const files = await upFiles();
  upList.replaceChildren();
  for (const [name, data] of files) {
    const [folder, file] = uploadParts(name);
    const li = document.createElement('li');
    const n = document.createElement('span'); n.className = 'name';
    const d = document.createElement('span'); d.className = 'dim'; d.textContent = `/home/${folder ? folder + '/' : ''}`;
    n.append(d, file);
    const z = document.createElement('span'); z.className = 'dim'; z.textContent = fmtSize(data.length);
    const x = document.createElement('button'); x.type = 'button'; x.className = 'small'; x.textContent = 'Forget';
    x.title = `forget ${file}, in /home/${folder ? folder + '/' : ''}`;
    x.addEventListener('click', () => upForget(name));
    li.append(n, z, x);
    upList.append(li);
  }
  if (!files.length) {
    const li = document.createElement('li'); li.className = 'none'; li.textContent = 'none yet';
    upList.append(li);
  }
  $('uploadsbtn').textContent = files.length ? `Uploads (${files.length})` : 'Uploads';
  upNeeds(files.map(([n]) => n));
}
// What the games that play your own files want (uploads.js NEEDS), each
// file found or not among the uploads, and where to start the game: so the
// list says what is still to add, and in which folder.
function upNeeds(names) {
  const el = $('uploads-needs');
  el.replaceChildren();
  const span = (cls, text) => { const s = document.createElement('span'); if (cls) s.className = cls; s.textContent = text; return s; };
  for (const { need, have, missing, anyMissing, ready } of needsStatus(names)) {
    const li = document.createElement('li');
    if (ready) li.className = 'ready';
    const head = document.createElement('div');
    head.append(span('mark', ready ? '✓' : '·'), span('game', need.game), span('dim', ` in /home/${need.folder}`));
    const files = document.createElement('div'); files.className = 'files';
    const file = (f, how) => {
      const got = have.includes(f);
      files.append(span(got ? 'got' : how === 'opt' ? 'dim' : 'want', (got ? '✓ ' : '') + f + (how === 'opt' ? ' (if you have it)' : '')), ' ');
    };
    // a game whose zip the Uploads take apart (Tyrian's): the zip, and how
    // many of its files are here, rather than every one of them
    if (need.zip) {
      const n = (need.all || []).length;
      files.append(span(ready ? 'got' : 'want', (ready ? '✓ ' : '') + need.zip), ' ',
                   span('dim', ready ? `its ${n} files` : have.length ? `${have.length} of its ${n} files are here` : 'as you downloaded it'));
      if (need.url && !ready) {
        const a = document.createElement('a');
        a.href = need.url; a.target = '_blank'; a.rel = 'noopener'; a.textContent = need.url;
        files.append(' ', span('dim', 'from '), a);
      }
    } else for (const f of need.all || []) file(f, 'all');
    if (need.any) { files.append(span('dim', need.all ? 'and one of: ' : 'one of: ')); for (const f of need.any) file(f, 'any'); }
    for (const f of need.opt || []) file(f, 'opt');
    const left = missing.length ? `${missing.length} to add` : anyMissing.length ? 'one of them to add' : 'ready';
    const run = document.createElement('div'); run.className = 'run dim';
    run.textContent = `${left} — ` + [need.dos && `C4DOS: on ${need.dos}, grin's ${need.c4dos}`, `C4IX: ${need.c4ix}`,
                                     need.bare && `bare machine: system ${need.bare}`].filter(Boolean).join('; ');
    li.append(head, files, run);
    el.append(li);
  }
}
async function upAdd(list) {
  try {
    // (a game's zip, tyrian21.zip, is kept as the files of it the game reads: unpackUpload)
    for (const f of list)
      for (const [name, b] of await unpackUpload(upFolder.value, f.name, new Uint8Array(await f.arrayBuffer())))
        await upStore().backend.putFile(UPLOADS, name, b);
  } catch (e) { alert(`Could not keep the files in this browser: ${e.message || e}`); }
  await upShow();
}
async function upForget(name) {
  try { await upStore().backend.deleteFile(UPLOADS, name); } catch { /* not kept */ }
  await upShow();
}
$('uploadsbtn').addEventListener('click', async () => { await upShow(); upDialog.showModal(); });
$('uploads-add').addEventListener('click', () => upInput.click());
upInput.addEventListener('change', async () => { await upAdd([...upInput.files]); upInput.value = ''; });
$('uploads-clear').addEventListener('click', async () => {
  if (!confirm('Forget every uploaded file?')) return;
  try { await upStore().erase(UPLOADS); } catch { /* nothing kept */ }
  await upShow();
});
$('uploads-boot').addEventListener('click', () => location.reload());
// files dropped anywhere on the page are uploads too
addEventListener('dragover', e => {
  if (!e.dataTransfer.types.includes('Files')) return;
  e.preventDefault();
  document.body.classList.add('dropping');
});
addEventListener('dragleave', e => { if (!e.relatedTarget) document.body.classList.remove('dropping'); });
addEventListener('drop', async e => {
  document.body.classList.remove('dropping');
  if (!e.dataTransfer.files.length) return;
  e.preventDefault();
  await upAdd([...e.dataTransfer.files]);
  if (!upDialog.open) upDialog.showModal();
});
upShow();

// ---- Downloads: files of the machine's, saved where the browser keeps them ----
// Two ways, for two needs (libjs/README.md, "Downloads"):
// - C4IX hands a file over as it is now: `download PATH` in a shell, or
//   Files' File > Download, a folder as a tar (src/c4ix/user/persist.c).
//   It reaches the page as the worker's `download` (devices.js
//   "download:NAME"), saved here at once.
// - Saved Files lists what the system keeps in this browser, its store
//   (drive 1, SYSTEMS' `persist`), read from IndexedDB without the
//   machine: every system's -- the bare games' saves, C4DOS's B:, C4IX's
//   changes as its last save kept them (kept.js) -- with a file, a
//   folder or the lot to download.
function saveAs(name, bytes) {
  const url = URL.createObjectURL(new Blob([bytes], { type: 'application/octet-stream' }));
  const a = document.createElement('a');
  a.href = url; a.download = name.split('/').pop() || 'download';
  document.body.append(a); a.click(); a.remove();
  setTimeout(() => URL.revokeObjectURL(url), 60000);
}
vm.on('download', ({ name, bytes }) => saveAs(name, bytes));

const svDialog = $('saved'), svList = $('saved-list');
async function svFiles() {
  try { return keptFiles(await upStore().load(vm.persistName)); } catch { return []; }
}
async function svShow() {
  const files = await svFiles();
  const isC4ix = files.some(([p]) => p.startsWith('/'));
  $('saved-what').textContent = `What ${keptBy} keeps in this browser (its drive 1, the store "${vm.persistName}"), ` +
    (isC4ix ? 'as its last save kept it: the desktop saves a minute after a change, and at Shut Down. ' +
              'In C4IX, Files\' File > Download (or download in a shell) hands over a file as it is now.'
            : 'as the system last wrote it.');
  svList.replaceChildren();
  const row = (cls, label, size, button, title, onclick) => {
    const li = document.createElement('li'); li.className = cls;
    const n = document.createElement('span'); n.className = 'name'; n.textContent = label;
    const z = document.createElement('span'); z.className = 'dim'; z.textContent = size;
    const x = document.createElement('button'); x.type = 'button'; x.className = 'small'; x.textContent = button; x.title = title;
    x.addEventListener('click', onclick);
    li.append(n, z, x);
    svList.append(li);
  };
  const dirOf = p => p.slice(0, Math.max(0, p.lastIndexOf('/')));
  for (const [folder, all] of keptFolders(files)) {
    const here = files.filter(([p]) => dirOf(p) === folder);
    if (!here.length && folder) continue;   // a folder with only folders in it: its own row is noise
    const shown = isC4ix ? (folder || '/') : (folder ? folder + '/' : '(the top)');
    row('folder', shown, `${all.length} file${all.length === 1 ? '' : 's'}`, '.tar', `download ${shown} and all in it, as a tar`,
        () => { const t = folderTar(files, folder, vm.persistName); saveAs(t.name, t.bytes); });
    for (const [p, b] of here)
      row('file', p.slice(folder ? folder.length + 1 : 0), fmtSize(b.length), 'Download', `download ${p}`, () => saveAs(p, b));
  }
  if (!files.length) {
    const li = document.createElement('li'); li.className = 'none'; li.textContent = 'nothing kept yet';
    svList.append(li);
  }
  $('saved-all').disabled = !files.length;
}
if (vm.persistName) $('savedbtn').style.display = '';
// Linux on OpenRISC keeps its files in memory, gone at Reset: as on
// jor1k's page, /home/user downloads as a tar instead
if (sys.or1k) {
  const b = $('savedbtn');
  b.style.display = ''; b.textContent = 'Download home';
  b.title = 'download /home/user as a tar: this machine keeps its files in memory, and Reset or a reload loses them';
}
$('savedbtn').addEventListener('click', async () => {
  if (sys.or1k) { vm.downloadHome(); return; }
  await svShow(); svDialog.showModal();
});
$('saved-refresh').addEventListener('click', svShow);
$('saved-all').addEventListener('click', async () => {
  const t = folderTar(await svFiles(), '', vm.persistName);
  saveAs(t.name, t.bytes);
});
// what the machine keeps while the list is open
vm.on('persist', () => { if (svDialog.open) svShow(); });
// C4IX's upgrade notice (persist.c, plan-pgup): the saved files were laid
// over a new system, and some of them replace its own. persist says so
// on the console, which a desktop boot's top has taken over by then, and
// writes the same words to drive 1, c4ix-upgrade.txt, once per new system:
// shown here at the head of Saved Files, which downloads them, beside
// Reset Files
vm.on('persist', async ({ name, data }) => {
  if (name !== 'c4ix-upgrade.txt' || !data || !data.length) return;
  const note = $('saved-upgrade');
  note.textContent = new TextDecoder().decode(data);
  note.hidden = false;
  await svShow();
  if (!svDialog.open) svDialog.showModal();
});

const pauseBtn = $('pause');
let paused = false;
pauseBtn.addEventListener('click', () => {
  paused = !paused;
  if (paused) vm.pause(); else vm.resume();
  pauseBtn.textContent = paused ? 'Resume' : 'Pause';
  pauseBtn.classList.toggle('active', paused);
});
