# Remote login to C4IX: SSH

The aim is encrypted remote login into C4IX machines, from PuTTY or OpenSSH, with Dropbear as the
server. This document tracks that work. The reviewed plan, with its decisions, is helios
`~/gate/plans/plan-ssh.md` (2026-12-09).

| step | what | state |
|---|---|---|
| S0 | probe: Dropbear 2026.94 built by c4lc, `dropbearkey`, timings | its own branch |
| **S1** | pseudo-terminals: `/dev/ptmx` and `/dev/pts/N`, a line discipline in the kernel, termios, the size and `SIGWINCH`, sessions, the hang-up | this document |
| S2 | password logins: `dropbear -F -E` on a pty | to do |
| S3 | keys and `sshd on` | to do |
| S4 | reaching VMs: NAT, bridged, VM 0 | to do |
| S5 | accelerators for the crypto | to do |
| S6 | scp and forwarding | to do |
| S7 | sftp | later |
| J | job control: `fg`, `bg`, Ctrl+Z, a session keeper | later |

## S1: pseudo-terminals

Before S1 a C4IX terminal was its front end:
- **The console** edits a line in `console.c`.
- **The desktop's Terminal** edits a line in `term.c` and sends it down a pipe.
- **termios** was a copy inside each process. `tcsetattr` switched modes by writing `ESC _ T r` or
  `ESC _ T c` to its terminal.
- **Sessions and groups** were stubs, and Ctrl+C reached a job because the front end knew its pid.

An SSH server needs a terminal it can hold one end of, with the editing in the kernel. S1 adds
that, beside the console and the Terminal, which are unchanged. The desktop's Terminal stays on
pipes.

### The devices

They are Unix98's, as Linux has them:
- **`/dev/ptmx`:** opening it makes a pair. The fd is the master.
- **`/dev/pts/N`:** the pair's slave. It is made the first time N is used, and kept.
- **The lock:** the slave can't be opened until the master is unlocked (`unlockpt`).
- **Size:** 32 pairs at once.

The kernel's side is in `src/c4ix/console.c`, "terminals":
- **Vnodes:** `VN_PTMX`, `VN_PTM` (a master, with no name) and `VN_PTS`.
- **Buffers:** each side's bytes wait in its own vnode, as a pipe's do. The master's vnode holds
  what the master is to read, and the slave's what the slave is to read.
- **Waiting:** a blocked reader waits on its vnode's list and is woken at once. A read with a
  `VTIME` deadline goes on the poll queue instead, which the scheduler looks at each millisecond.
- **Full buffers:** a writer whose reader has 64 KB unread waits, a millisecond at a time.
  `O_NONBLOCK` gives `EAGAIN`.

libc (`src/c4ix/libc/posix.c`, `pty.h`) has `posix_openpt`, `grantpt`, `unlockpt`, `ptsname`,
`ptsname_r`, `openpty`, `forkpty` and `login_tty`, which is what Dropbear's `sshpty.c` uses.
`grantpt` has nothing to do, because there are no users. `forkpty` needs fork, so the MMU. Without
the MMU, use `openpty`, then `vfork` and `execve`, with the child calling `login_tty`.

### The line discipline

There is one copy, written for any terminal. A `struct tty` holds the termios words and the line
being typed. Each byte the master writes goes through `tty_in`, and each byte the slave writes
through `tty_out`. The console keeps its own (`con_ld`) for now; moving it onto this one is later
work.

| | what it does |
|---|---|
| `ICANON` | lines. `VERASE` takes a character back, `VWERASE` a word, `VKILL` the line. `VEOF` ends a line without its newline, and at a line's start it is the reader's end of file. `VLNEXT` takes the next key as it is. A read takes one line at most. Lines are 255 bytes at most. |
| raw | bytes as they come. `VMIN` and `VTIME` as POSIX has them: with `VMIN` 0, `VTIME` is a deadline from the read; otherwise it is the gap after the last byte. |
| `ECHO` | the keys back to the master. `ECHOCTL` shows a control key as `^X`. `ECHOE` and `ECHOKE` erase on screen. `ECHONL` echoes a newline alone. |
| input | `ICRNL`, `INLCR`, `IGNCR`, `ISTRIP` |
| output | `OPOST` with `ONLCR` and `OCRNL` |
| `ISIG` | `VINTR` (Ctrl+C) sends SIGINT, `VQUIT` (Ctrl+\\) SIGQUIT, and `VSUSP` (Ctrl+Z) SIGTSTP, to the foreground group. The line and the keys typed ahead are dropped, unless `NOFLSH`. |

A new pair starts as Linux's do: `ICRNL IXON`, `OPOST ONLCR`, `ISIG ICANON ECHO ECHOE ECHOK
ECHOCTL ECHOKE IEXTEN`, with Ctrl+C, Ctrl+\\, DEL, Ctrl+U, Ctrl+D, Ctrl+Z, Ctrl+W and Ctrl+V.
`VSTART` and `VSTOP` are kept and reported, but there is no flow control.

**termios** on a pty is the kernel's. `tcgetattr` and `tcsetattr` are `TCGETS` and `TCSETS`
(`SYS_TTY`, 281). On the console and the Terminal they work as before: libc's copy, and the escape.

**The console's escapes still work.** A program that writes `ESC _ T r`, `c` or `n` `ESC \` to its
terminal, as `top` does, has the pty switched:
- `r` is raw, and `ISIG` is kept, so Ctrl+C still interrupts;
- `c` is lines with echo;
- `n` is lines without echo.

The escape doesn't reach the master. When the task that asked dies, the pty goes back to lines, as
the console does.

### Sessions and the foreground

These are the kernel's now. Each task has a `sid` and a `pgid`, its parent's to start with.
- **No group:** 0 means none, and then the task's group is its own id. That is the old answer.
- **`setsid`:** a new session and group, unless the caller already leads a group.
- **The controlling terminal:** a session leader takes it by opening a slave without `O_NOCTTY`,
  or by asking with `TIOCSCTTY`. Its group becomes the foreground. `/dev/tty` is that slave then.
- **`setpgid`:** for the caller or its child, within its session.
- **`tcsetpgrp`, `tcgetpgrp`, `tcgetsid`:** on the controlling terminal.
- **`kill(-G, sig)`:** signals group G. `kill(0, sig)` signals the caller's own group.
- **Defaults:** SIGHUP and SIGQUIT now end a task that has no handler, as POSIX says. Before, only
  SIGINT, SIGTERM and SIGKILL did, and nothing sent the other two.

**Ctrl+C reaches the foreground job only (decision 6).** A job control shell puts each job in a
group of its own and makes it the foreground, and the job is all that Ctrl+C reaches.

C4IX's shells don't do that yet (J). Their jobs stay in the shell's own group, which is the
foreground, so the rule is:
- **The session leader with no handler for the signal is spared.** That is a login shell, so
  Ctrl+C ends the job it runs, and not the shell.
- **A leader with a handler gets the signal,** as Busybox's ash would want.

### The size

- **`TIOCSWINSZ`** sets the size on either side. When it changes, the foreground group gets
  SIGWINCH.
- **`TIOCGWINSZ`** reads it.
- **A new pair** is 0 by 0 until something sets it, as on Linux.

### The hang-up

- **The master's last close** sends SIGHUP to the session. The slave then reads end of file, and
  its writes fail.
- **The slave's last close** gives the master end of file, which is how a server sees the shell
  end.
- **A session leader's death** frees its terminal for another session. If the foreground group was
  not its own, that group gets SIGHUP.

### What J will need

S1 leaves these for job control:
- **Stopping:** Ctrl+Z sends SIGTSTP, which no task stops for. The kernel has no stopped state,
  SIGCONT, or waitpid's `WUNTRACED`.
- **Background terminal access:** a background job's reads and writes aren't stopped with SIGTTIN
  and SIGTTOU.
- **Waiting on groups:** waitpid with a group (`-G`, or 0) waits for any child.
- **Shells:** C4IX's `sh` doesn't make groups or call `tcsetpgrp`. When it does, the
  spare-the-leader rule above can go.
- **A session keeper** that survives a disconnect (abduco, dtach, tmux or screen) holds masters of
  its own.

### Tests

**ptytest** (`src/c4ix/libc/tests/ptytest.c`) prints `ptytest.txt` line by line. Its children are
itself again, by vfork and execv, so it runs the same with the MMU and without. It checks:
- **The pair:** the lock, `isatty`, `ttyname`.
- **Cooked:** an erase, a kill, a word erase, CR as a newline, `^A`'s echo, a half line not yet
  readable and two lines read one at a time, `VEOF` at a line's start and in the middle, and the
  slave's newlines as CR LF.
- **Raw:** `cfmakeraw` with no echo, `VMIN` 3, `VMIN` 0 with `VTIME` 0 and with `VTIME` 2.
- **The escapes:** `r`, `c` and `n`.
- **Sessions:** a session leader with the slave as its controlling terminal, and `/dev/tty`.
  - Ctrl+C ends job A, which is in the foreground group, and not job B, which is in another.
  - With the leader's own group in the foreground, Ctrl+C ends job C and spares the leader.
  - Ctrl+\\ ends job D with SIGQUIT.
- **The size:** `TIOCSWINSZ` on the master sends SIGWINCH to the leader, which reads the new size.
- **The hang-up:** closing the master gives the leader SIGHUP, through its handler, and end of file.
  It kills the leader's job, which has no handler.

It runs:
- **test-libjs:** on libjs, with the MMU and without.
- **test-c4pc:** on c4pc-host, with `--mmu` and `--no-mmu`.
