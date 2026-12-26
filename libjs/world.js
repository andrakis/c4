// world.js -- the world outside the machine: the date, and the host's
// random numbers. C4IX's real-time clock and its random numbers come from
// here (docs/c4ix-tls.md, TLS0); TLS needs both: the date to check a
// certificate, and unpredictable bytes for its keys.
//
// A window of registers at 0x5A0, after the network card's, announced by
// INFO's C4I_WORLD (never probed: under native c4m those addresses are
// the program's own memory). It is the kernel's alone: the MMU's IOPM
// gives user mode none of it (mmu.js lowOk), as the network card's.
//
//   0x5A0 WALL_S   r: the host's time in whole seconds since 1970-01-01
//                     UTC, unsigned (good to 2106). 0: no clock.
//   0x5A4 WALL_MS  r: the milliseconds past the current second. Nothing
//                     is latched (several CPUs read at once): read WALL_S,
//                     WALL_MS, WALL_S, and again while the two differ
//   0x5A8 RANDOM   r: 32 bits from the host's random numbers
//   0x5AC WCAPS    r: what it has: WC_CLOCK, WC_RANDOM, and WC_STRONG
//                     when those numbers are a cryptographic source's
//                     (crypto.getRandomValues), as TLS needs
//   0x5B0 WHOST    r: the program that is the machine: its kind in bits
//                     24-31 -- 1 libjs, 2 c4pc on a PC, 3 c4pc-host
//                     (src/c4pc/version.h) -- and its version below,
//                     MAJOR, MINOR, PATCH a byte each; libjs's is 0, as it
//                     has none of its own. C4IX names it (host.c
//                     host_program): its boot's host line, /proc/cpuinfo
//
// Every CPU reads it in its own thread (ap.js), not through CPU 0: the
// clock and the numbers are the host's either way.
//
// The machine's TIME (devices.js TIME_MS) stays what it was, the
// machine's own milliseconds, repeatable; this is the world's, which is
// not. A run that must repeat passes `now` and `random` (boot.js's
// wallNow and wallRandom).

export const WORLD_BASE = 0x5a0, WORLD_END = 0x5c0;
export const WALL_S = 0x5a0, WALL_MS = 0x5a4, RANDOM = 0x5a8, WCAPS = 0x5ac, WHOST = 0x5b0;
export const WHOST_LIBJS = 1 << 24;
export const C4I_WORLD = 0x2000000;
export const WC_CLOCK = 1, WC_RANDOM = 2, WC_STRONG = 4;

export class World {
  // now: the time in ms since 1970 (Date.now); random: fills a
  // Uint32Array (crypto.getRandomValues), or null for the host's own
  constructor({ now = null, random = null } = {}) {
    this.now = now || (() => Date.now());
    const c = globalThis.crypto;
    const host = c && typeof c.getRandomValues === 'function' ? (a) => c.getRandomValues(a) : null;
    this.fill = random || host;
    this.strong = !random && !!host;
    this.pool = new Uint32Array(64);
    this.left = 0;
  }

  read32(addr) {
    switch (addr) {
      case WALL_S: {
        const t = Math.floor(this.now());
        return t > 0 ? Math.floor(t / 1000) | 0 : 0;
      }
      case WALL_MS: {
        const t = Math.floor(this.now());
        return t > 0 ? t % 1000 : 0;
      }
      case RANDOM:
        if (!this.fill) return 0;
        if (this.left === 0) { this.fill(this.pool); this.left = this.pool.length; }
        return this.pool[--this.left] | 0;
      case WCAPS: return WC_CLOCK | (this.fill ? WC_RANDOM : 0) | (this.strong ? WC_STRONG : 0);
      case WHOST: return WHOST_LIBJS;
      default: return 0;
    }
  }

  write32() { }      // nothing to write: the host's clock is not the guest's to set
}
