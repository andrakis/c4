// libjs/hostlock.mjs -- on a host that asks for it, builds, tests and
// measurements run only while holding a build slot.
//
// A host asks by having ~/.c4-require-lock. A shared build host does: it runs its jobs
// each on processors of its own, so that a test's timings and a
// benchmark's numbers are its own and not whatever else runs beside it.
// Holding a slot is running inside a job that has one of the slot's lock
// files open: a job under a lock wrapper, or `flock /tmp/c4-build.lock CMD`.
// The process that has it open is this one or one it runs under, so it is
// looked for up the chain of parents: a shell may give the lock's
// descriptor to something else for what it starts (test-libjs.sh's
// `{ ...; } 3>&1`, where Argus's flock left the lock on 3), and node
// passes its children only their stdin, stdout and stderr. A program that
// leaves the chain (one started detached, whose parent is gone) is told by
// C4_SLOT_HELD, the pid of the holder, which requireSlot sets for what it
// starts. C4_NO_LOCK_CHECK=1 skips the check, for a run that times nothing
// and is over in seconds.
import { existsSync, readdirSync, readFileSync, readlinkSync } from 'node:fs';
import { homedir } from 'node:os';
import { join } from 'node:path';

function hasLock(pid) {   // pid's open files include a slot's lock file
  let fds;
  try { fds = readdirSync(`/proc/${pid}/fd`); } catch { return false; }
  for (const fd of fds) {
    try { if (/\/c4-build\.lock(\.\d+)?$/.test(readlinkSync(`/proc/${pid}/fd/${fd}`))) return true; } catch {}
  }
  return false;
}

function parentOf(pid) {  // from /proc/PID/stat: "pid (comm) state ppid ...", comm may hold spaces
  try {
    const s = readFileSync(`/proc/${pid}/stat`, 'utf8');
    return Number(s.slice(s.lastIndexOf(')') + 2).split(' ')[1]) || 0;
  } catch { return 0; }
}

function holder() {       // the pid of this process or a parent with the lock open, else 0
  for (let pid = process.pid, n = 0; pid > 1 && n < 64; pid = parentOf(pid), n++)
    if (hasLock(pid)) return pid;
  const held = process.env.C4_SLOT_HELD;            // started by a holder, off the chain since
  return held && /^\d+$/.test(held) && hasLock(held) ? Number(held) : 0;
}

export function holdsSlot() {
  if (!existsSync('/proc/self/fd')) return true;    // no /proc: nothing to check
  return holder() > 0;
}

export function requireSlot(what) {
  if (process.env.C4_NO_LOCK_CHECK) return;
  let asks = false;
  try { asks = existsSync(join(homedir(), '.c4-require-lock')); } catch {}
  if (!asks || !existsSync('/proc/self/fd')) return;
  const pid = holder();
  if (pid) { process.env.C4_SLOT_HELD = String(pid); return; }   // for what this process starts
  console.error(`${what}: this host runs builds, tests and measurements in build slots: run it under ` +
    `the build lock, flock /tmp/c4-build.lock CMD, or a wrapper that takes it (the host asks: ~/.c4-require-lock; C4_NO_LOCK_CHECK=1 for a run that times nothing)`);
  process.exit(2);
}
