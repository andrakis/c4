# hvweb: the hypervisor on the web

`hvweb` serves c4pc's hypervisor to a browser on the LAN, from the control
machine (VM 0), behind a password. It is plain HTTP on port 8080: put your
nginx in front for HTTPS, or use an SSH forward (below). This page grows with
the plan's steps (plan-hvweb, helios `~/gate/plans/plan-hvweb.md`): the server
and its login (W1), the screens packed by the hypervisor (W2), the view in the
browser (W3), the admin pages (W5), and the install and Machines' Web line
(W6). Still to come: measured costs (W4), text guests' characters (W8),
Hyper-V's synthetic card (W9) and Gen 2 (W10).

## Turning it on

At VM 0's console, as root:

```
hvweb on
hvweb status
```

**At install:** c4si (and the desktop's installer) offer it with the services,
"The hypervisor on the web (hvweb)", when the hypervisor's tools are chosen: it
writes `hvweb -d` into the new system's `/etc/rc` (answers: `services=hvweb`),
and its first start makes the password. **In Machines:** c4pc's Summary has a
**Web** line, the address and port (or off), and **Show password**, which shows
`/etc/hvweb/password` until clicked again.

`hvweb on` makes a password the first time, adds `hvweb -d` to the boot
script (`/etc/rc`), starts the server, and keeps the change (`sync`). In NAT,
the server adds `vm forward tcp 8080 0:8080` itself, so the PC's own address
reaches it: `http://PC:8080/`. When VM 0 is bridged (GRUB's "bridged"
entries), the forward is refused and not needed: VM 0's own address is on the
LAN. `hvweb off` takes the forward away again, and so does a restart on a new
port (`hvweb on -p`): the server's task and its port are kept in
`/etc/hvweb/hvweb.pid` (root's folder, 0700; the file 0600), and hvweb takes a
task for its own only when `/proc/N/cmdline` says it is `hvweb -f`.

| Command | What it does |
|---|---|
| `hvweb on [-p PORT]` | serve now and at every boot (port 8080, or PORT, kept in the conf) |
| `hvweb off` | stop, and take its line out of `/etc/rc` |
| `hvweb` or `hvweb status` | on or off at boot, running or not, the port, the password, who may connect |
| `hvweb password [-]` | a new password: 8 characters made, or with `-` a line of standard input, 8 to 64 characters (`echo WORD \| hvweb password -`; never in argv, which `ps` shows). Every session ends |
| `hvweb allow ADDR[/N]...` | only these addresses may connect; `hvweb allow -`: any |

## The password

8 characters from 32 that cannot be misread (no 0 or O, no 1 or I), 40 bits.

- `/etc/hvweb.conf` (root, 0600) keeps its SHA-512 crypt hash.
- `/etc/hvweb/password` (root, 0600) keeps it in plain text, for `hvweb status`.
- It is never printed on the console by the server, nor in c4pc's log, nor in
  `/var/log/hvweb.log`. Only `hvweb status`, typed by root, shows it.

## Logging in

The page asks for the password (`POST /login`). A login that works sets a
session cookie, `hv=` and 128 random bits, `HttpOnly`, `SameSite=Strict`, and
`Secure` when the proxy says the browser came over https. Then:

- every request needs a live session: without one, a 302 to `/login`, or a 401
  for `/api/...`;
- a session lasts 12 hours from its last request, and 7 days at most; 16 at
  once (the one idle longest goes for a 17th);
- `POST /logout` ends one; `hvweb password`, `hvweb allow` and a restart end
  them all.

**Limits:** an address gets 5 failed logins, then waits 1 s, 2 s, 4 s, ... up
to 15 minutes before the next is checked (a 429 with `Retry-After`). A login
that works clears it. The server checks one password at a time, 4 a second at
most. Each failure is logged in `/var/log/hvweb.log`, with the address.

**Slow clients:** a request's head must be whole within 10 s of its connect,
however often a byte comes. An address may have 4 heads coming at once (a 5th
is a 503; the proxy's address is not held to it). Of the 16 connections, 13 at
most are heads still coming: for a new one, the oldest of them is closed, so
the other 3 stay for requests that are whole (a session's views, jobs and
answers). A head that cannot fit with its body (8 KB in all) is a 413 at once,
as is a body over 2 KB. A view's WebSocket that does not take its frames is
closed when 512 KB wait for it; it gets no pong while anything waits.

**Other sites' pages:** a POST whose `Origin` is not the page's own (its
`Host`, or the conf's `origin`) is refused (403). A POST with no `Origin`
(curl, a script) is allowed: browsers always send one.

## /etc/hvweb.conf

A line each. `hvweb password` and `hvweb allow` write theirs; the rest are
yours to add.

```
port 8080
password $6$rounds=5000$...
allow 192.168.1.0/24
proxy 192.168.1.10
proxy-only
origin https://hv.example.home
```

- `allow A.B.C.D[/N]`: who may connect (anyone, when there is none).
- `proxy A.B.C.D`: nginx in front. Its `X-Forwarded-For` (the browser's
  address, for `allow` and the limits) and `X-Forwarded-Proto` (`https`: the
  cookie is `Secure`) are believed; nobody else's are.
- `proxy-only`, with `proxy`: nobody but the proxy may connect, and `allow`
  is for the browsers' forwarded addresses alone (see "Behind nginx").
- `origin URL`: the browser's origin when it comes through the proxy.

`hvweb on` or `hvweb -d` again reads it.

## Behind nginx

hvweb has no TLS of its own: for HTTPS, put nginx in front of it. nginx holds
the certificate, and hvweb stays plain HTTP on the LAN between the two.

```
server {
    listen 80;
    server_name hv.example.home;
    return 301 https://$host$request_uri;
}

server {
    listen 443 ssl;
    server_name hv.example.home;
    ssl_certificate     /etc/nginx/certs/hv.crt;
    ssl_certificate_key /etc/nginx/certs/hv.key;

    # hvweb's limits: a body of 2 KB, a whole request of 8 KB
    client_max_body_size 2k;

    # a view's screen: one long-lived WebSocket each
    location /ws {
        proxy_pass http://PC:8080;
        proxy_set_header Host $host;
        proxy_set_header X-Forwarded-For $proxy_add_x_forwarded_for;
        proxy_set_header X-Forwarded-Proto $scheme;
        proxy_http_version 1.1;
        proxy_set_header Upgrade $http_upgrade;
        proxy_set_header Connection "upgrade";
        proxy_read_timeout 1h;
        proxy_send_timeout 1h;
        proxy_buffering off;
    }

    location / {
        proxy_pass http://PC:8080;
        proxy_set_header Host $host;
        proxy_set_header X-Forwarded-For $proxy_add_x_forwarded_for;
        proxy_set_header X-Forwarded-Proto $scheme;
        proxy_http_version 1.1;
    }
}
```

Each part, and why:

- **`/ws`:** the view's WebSocket needs the `Upgrade` and `Connection`
  headers. A screen that does not change sends nothing in either direction,
  so nginx's 60-second default would cut a quiet view. With an hour, a view
  left quiet for that long says "disconnected" and opens again by itself.
  Don't go much longer: hvweb has 16 connections in all, and a view whose
  browser vanished keeps one until the timeout runs out.
- **`client_max_body_size 2k`:** hvweb refuses a body over 2 KB, so nginx
  refuses it first, with the same 413. The head and body together must also
  fit in 8 KB, so large cookies that other sites on the same domain set count
  against hvweb.
- **`X-Forwarded-For`:** hvweb takes the last address in it, the one nginx
  adds, so a browser cannot choose its own. That address is the one the login
  limits and `allow` go by.
- **`X-Forwarded-Proto`:** `https` makes the login cookie `Secure`.

Then, in `/etc/hvweb.conf`:

```
proxy NGINX
proxy-only
origin https://hv.example.home
allow LAN/24
```

- `proxy`: nginx's address, as the PC sees it.
- `proxy-only`: nobody but nginx may connect, so nothing on the LAN reaches
  port 8080 past it. A machine that connects itself is refused ("not the
  proxy" in the log), whatever `X-Forwarded-For` it sends.
- `origin`: the page's own address through nginx. Without it, every POST
  through nginx is a 403, the login included.
- `allow`: the browsers that may use the page, by the address nginx forwards.
  It need not name nginx. With no `allow` lines, any browser nginx lets
  through may.

Without `proxy-only`, as before it: `allow` is checked twice, when a
connection opens (nginx's address always passes) and again for the
browser's forwarded address. Those lines must then cover the browsers, and
the machines they cover can also reach port 8080 directly, past nginx. A
machine that connects itself gets nothing from an `X-Forwarded-For` of its
own: only nginx's are believed.

## Over SSH instead

With `sshd on` in VM 0: `ssh -L 8080:127.0.0.1:8080 root@PC` (or PuTTY's
tunnel), then `http://localhost:8080/`. Browsers count localhost as a secure
context, and SSH encrypts it.

## The admin pages

The home page has four tabs:

- **Machines**, laid out as the desktop's Machines window (2026-12-27): the
  machines down the left (name, state, memory and CPUs from INFO, each 2 s;
  the one chosen highlighted), and on the right the one chosen: its screen,
  live, its keys and mouse. Its name, state and tabs sit in the page's own
  tab row, beside Machines, Networks, Logs and c4pc, with the view's frames
  and KB a second at the row's end (2026-12-30: the screen keeps the rows a
  stack of bars took). Over the screen, one bar of small buttons: Start (`vm
  up`), Shut down (`vm stop`), Stop (`vm stop -f`), Restart (stop, then up),
  Pause, Resume, Rename and Delete (asked first; its vm.cfg and disk images
  go too), then Ctrl+Alt+Del, Alt+Tab, Ctrl+W, Esc, Lock (the pointer),
  Scale and Full (screen). It wraps to a second row in a narrow window. The
  tabs: **Display**, **Summary** (its INFO, and a line sent to its console
  or typed as keys), **Hardware** (memory 16-1024 MB, CPUs, swap, MMU, start
  at boot, written into its vm.cfg as Machines' Hardware and Options write
  them, from its next start; its network through `vm net`) and **Log** (its
  console, cleaned). A click on another machine shows it instead, with no
  page load: the stream of the one shown is closed and one opened for the
  new one, so one is open at a time, and the keys and mouse go to it from
  then on. The control
  machine (VM 0's own display) has no buttons: its are its GRUB entry's.
  **Create a machine**, below the list: name, system, memory, disk, CPUs,
  swap, network, start at boot (`vm create`). `/view?id=N` is this page with
  N chosen (a link of the old view page still opens its machine).
- **Networks**: `vm network` (add one), `vm net` (each machine's), and `vm
  forward` (the PC's card, its router and the forwards; add one).
- **Logs**: c4pc's log, the control machine's console, or a machine's console
  (LOG), followed each 2 s.
- **c4pc**: HOST's lines (the PC's processors, memory, disks).

The page reads every 2 s while a tab is open (the plan's "live state over
/ws" is not there yet: polling is simpler, and costs a request a second or
two).

### The API

Every call needs a session; a POST needs the page's own Origin (or none, for
curl) and a JSON body (`Content-Type: application/json`: a plain form, which
another site's page could send, is refused with a 415).

| Call | What |
|---|---|
| `GET /api/machines` | `[{"id":0,"name":"control","state":"running"}, ...]` |
| `GET /api/info?id=N` | `{"status":0,"output":"..."}`: machine N's INFO lines |
| `GET /api/host` | HOST's lines |
| `GET /api/log?which=W&max=N` | the last N bytes of a log: 0 c4pc's, 1 the control machine's console, ID+1 machine ID's console |
| `POST /api/vm`, `{"args":["create","web","64","0","c4ix-text"]}` | `vm` run with these arguments: `{"status":S,"output":"..."}`, S its exit status |
| `POST /api/set`, `{"name":"web","key":"mb","value":"128"}` | a key of `/vm/NAME/vm.cfg`: mb (16-1024), cpus (1-8), swap, mmu and autostart (yes or no), disk (an image under /vm) |

`/api/vm` runs only `vm`'s own verbs: list (plain `vm`), up, start, stop [-f],
pause, resume, info, delete (not asked again: the page asks), rename, keys,
send, create, net, network (add, set, del), forward (and -d), mkdisk and mkswap
(a file under `/vm`), cdrom (a file under `/vm`, `pc` or `none`) and place.
The root half checks each argument again, whatever the web half sent: a
machine's name is letters, digits, `-` and `_`; numbers are digits; a file is
under `/vm` with no `..`; a line for send or keys is printable and has no
newline. A network's words (nat, lan, `A.B.C.D/N`) may have a `/` but never
`..`. create's DISK_MB may be left out (the form's Disk left empty: vm
create's default, 2048 MB and sparse for C4IX); its words after NAME MB
[DISK_MB] are a system's name (`c4ix-text`),
`key=value` (`cpus=2`, `net=lab`) or an ISO under `/vm`: no other path, so a
relative one (`etc/hvweb/password`) cannot make a file root can read a guest's
CD. Anything else is a 400, and nothing is run. A job may run 5 minutes; four
at once; its output is kept to 16 KB (then `(cut)`). `/api/set` refuses a
`vm.cfg` over 4 KB rather than write it back cut.

**New disk image** (a machine's detail, 2026-12-27): MB (2048 offered) and
Sparse (on), then *Make it, as its hard disk*: `vm mkdisk /vm/NAME/diskN.img MB
[--sparse]` for the first N vm takes (it does not write over a file that is
there, so disk0.img, vm create's, is never touched), then `/api/set` NAME
disk that image, the machine's hard disk from its next start. Machines'
Hardware has the same as *New...* beside the hard disk's *Browse...*
(Make fills the field, Apply writes it). Tested under node by test-hvweb-newdisk.js (in test-hvweb-host),
and in QEMU by test-hvweb-admin.

## The screen (SCREEN, for the view)

The view (W3) gets a machine's screen from the hypervisor's window command
SCREEN (38), in `src/c4pc/pc/hv.c`, packed natively by `src/c4pc/pc/tiles.h`:
"machine A0's screen as viewer A1 was last sent it, its changed tiles packed
into A3 bytes at A2 of VM 0's memory". Only VM 0 may ask.

- A0: the machine; 0 is VM 0's own display.
- A1: the viewer, 0-3 (each has the last frame it was sent); `| 0x100` starts it
  anew (everything sent); `| 0x200` asks a guest at its text screen for its
  cells (the text form, below) instead of pixels.
- RES: the message's length, or -1 (no screen running there, a viewer or a
  size out of range).

A message is 16 bytes of head (`HVS1`, width, height, the frame count, the
tiles in it, flags: 1 more changed than fit, 2 a text screen, 4 anew), then the
tiles: x, y, width and height (16, less at the edges), a kind, and its bytes:

| Kind | Bytes |
|---|---|
| 0 solid | one colour, R G B |
| 1 palette | 2-16 colours, then each pixel's index at 1, 2 or 4 bits, a row ending on a byte |
| 2 runs | the colours as 1, then a byte a run: the index in the low 4 bits, the length less one (1-16) in the high 4 |
| 3 raw | each pixel's R G B |

Each tile is packed the shortest way. When the room runs out the message says
so and stops at a tile; the next ask starts there, so every part of the screen
gets its turn. A text screen (a guest at its console) is drawn at 640x400 and
packed the same way, unless the viewer asks for its text form.

**The text form** (W8, A1 `| 0x200`): a guest showing its text screen answers
with its cells, the ones that changed since the viewer's last, in 20 bytes of
head (`HVT1`, columns, rows, the frame count, the runs, flags: 2 text, 4 anew,
8 the cursor moved; then the cursor's cell, 2000 when it is hidden) and then
runs: a row, a column, a count (1-80), and that many cells of 2 bytes, the
character (CP437, as the text screen keeps it) and its colours (foreground |
background << 4). A run takes in gaps of 3 cells or fewer between changed
ones. A whole 80x25 screen is about 4 KB; a character typed is one cell, 26
bytes. A guest that starts showing pixels (a program takes its display)
answers tiles again, anew, and goes back to cells when it shows text again.

What it costs: a whole 1024x768 desktop is about 200 KB (test-c4pc-tiles'
made-up one: 2032 solid tiles, 880 palette or runs, 160 raw); a window
dragged 40 pixels, about 4 KB. The ask runs under the device lock (every
machine's devices wait for it): INFO 0's `screenpack` line gives the asks,
tiles and bytes so far, and the last and longest ask's time in microseconds.

**Measured** (W4, `make test-hvweb-measure`: QEMU with KVM on a busy build
host, VM 0 at its desktop over its wallpaper, Machines showing a text guest;
numbers to compare, not a PC's):

| Case | Frames | Bytes | SCREEN under the device lock |
|---|---|---|---|
| The whole 1024x768 desktop, anew | 1 (2 asks: 256 KB, the root half's buffer, is reached) | 256 KB, 2031 tiles; 115 ms from the view's open | 4 ms the last ask, 44 ms the longest |
| The desktop left alone, 3 s | 5 | 142 KB (the clock and the panel) | |
| Machines' window dragged 2 s, 40 moves of 8 px | 26: 12.5 a second | 5.3 MB: 2.7 MB a second, the largest frame 222 KB, ~1400 tiles a frame | 44 ms at most |
| 16 keys typed at a text guest's screen as pixels | 17 | 267 KB: 17 KB a key (each line scrolls the screen) | |

What they say (the plan's W4 question, whether to pack better):

- Typing at a text screen as pixels is the one case that costs too much, and
  the text form (W8, below) answers it: a key is one cell, 26 bytes.
- A dragged window over a picture is 2.7 MB a second at 12.5 frames: fine on
  a LAN, heavy over a slow link. Deflate on whole messages (`deflate-raw`) or
  JPEG for picture tiles would cut it; neither is in, as the plan says, since
  the case is not too slow on the LAN it is for, and either is a download (a
  compressor) or a large encoder of our own.
- The cost worth cutting next is the time SCREEN holds the device lock: up to
  44 ms an ask, when every machine's devices wait. Packing from a copy of the
  screen outside the lock would bring that to the copy's time. Not in W4: a
  change to how hv.c takes the lock, for its own step.

`hvweb screen ID` (root, in VM 0) asks it for machine ID as viewer 3, unpacks
what comes, and checks the screen against THUMB's 160 x 120; `hvweb screen ID
-k` says what changed since the last ask, and where.

## The view

The home page lists the machines (`/api/machines`) and shows the one chosen
beside them (0 is the control machine's own display; `/view?id=N` opens the
page with N chosen). The view is a canvas the page draws from a WebSocket,
`/ws?id=N`, one at a time (view.js's HV.select closes the one shown before
it opens another):

- **Frames:** the server asks SCREEN (above) for the view every 50 ms, once the
  page has drawn the last frame it was sent: one frame in flight, 20 a second
  at most. A slow link gets fewer frames, never a queue. A screen that has not
  changed sends nothing.
- **Keys and the mouse** go back as INPUT's: key down and up (the DOM's key
  code, Shift 1, Ctrl 2, Alt 4, and the character), the mouse at a point (in
  the machine's pixels, whatever the canvas is scaled to) with its buttons, the
  wheel, and the locked pointer's motion. Click the screen to type at it.
- **Scale:** the menu beside Full screen, each entry saying the size it
  draws at as a percentage of the screen's:
  - **Fit** (the default): the screen as big as the window allows, at any
    ratio, its shape kept, smoothed by the browser as a web page's pictures
    are. No space is left unused.
  - **100%**: a pixel of the screen to a CSS pixel, as a page shows a
    picture (on a display at 125 %, the browser smooths it).
  - **Fit, sharp** and the **sharp** steps up to 400 %: a whole number of
    the display's own pixels to one of the machine's, drawn without
    smoothing, so every pixel stays square and GUI text crisp. On a display
    at 100 % they are 100 %, 200 %, 300 %, 400 %; at 125 % (Windows) 80 %,
    160 %, 240 % ...; at 150 % 67 %, 133 %, 200 % ... Fit, sharp is the
    largest that fits.
  Entries that do not fit the window say `(scrolls)`. The mouse goes
  through any scale to the machine's pixel under it. The choice is kept by
  the browser (localStorage): `fit`, `css100`, `fitsharp` or `sP` (the
  sharp step nearest P %); an old `fit` is the new Fit, and an old
  percentage a sharp step. Full screen fills the display, sharp or smoothed
  as the choice is. A text screen's font grows in whole steps of 16 px
  (100 %, 200 % ...), Fit the largest that fits.
- **Buttons** for the keys the browser keeps: Ctrl+Alt+Del, Alt+Tab, Ctrl+W, Esc.
  **Lock pointer** for programs that hold the pointer; **Full screen**, which
  shows the screen centred at the largest whole step that fits the display
  (whatever the menu says), and over https also catches Esc and the rest
  (Keyboard Lock, Chromium).
- **Connecting again:** when the view's connection goes (the machine or hvweb
  restarted, the network), the page tries again by itself, 1 s, 2 s, 4 s ...
  then every 10 s, and asks for the whole screen when it is back. A session
  that ended meanwhile (a restart of hvweb ends them all) sends the page to
  the login. **Connect again** tries at once.
- **Paste** (Ctrl+V on the screen) types the clipboard's text as keys, 4 KB at
  most. Copying out of a machine is not there (it needs a channel in the guest).
- **Three views** at once at most (SCREEN's fourth viewer is `hvweb screen`'s).
- **A text screen comes as text** (W8): the page asks `/ws?id=N&text=1`, and
  a guest at its console comes as rows of characters in the VGA's colours,
  drawn with the browser's own monospace font, at the Scale menu's step.
  Select it to copy it (an ordinary selection, Ctrl+C: no secure context
  needed); Ctrl+C with nothing selected goes to the guest. When the guest
  shows pixels (a program has its display), the view goes back to the canvas.
- The WebSocket needs a session and the page's own `Origin`: another site's page
  cannot open one. A view closes within a second of its session ending.
- The control machine's own display takes keys and the mouse too (INPUT for
  machine 0, its display's `gui_key` as the PC's keyboard gives them); only VM 0
  asks the hypervisor anything, so no guest can type at it.

Messages from the page (all little-endian): 1 key down / 2 up (u16 code, u8
mods, u32 character), 3 the mouse (u16 x, u16 y, u8 buttons), 4 the wheel (s8
direction, u8 buttons), 5 the locked motion (s16 dx, s16 dy, u8 buttons), 6
focus (u8), 7 the last frame drawn, 8 everything again. The page's files are
`src/c4ix/user/hvweb/` (`index.html`, `admin.js`, `view.js`, `hvweb.css`), built
into hvweb (`tools/hvweb-www.py`); `/usr/share/hvweb`'s files, where there are
any, are served instead.

## How it is built

`/bin/hvweb` (`src/c4ix/user/hvweb.c`, against libc) is two tasks:

- **the root half**, `hvweb -f`: it takes the port, makes a socketpair, adds the
  forward, starts the web half, and then does only what it is asked over the
  pair: a password checked against the conf's hash, a line added to the log.
  It never reads the network.
- **the web half**, `hvweb -W`: nobody (65534) before it reads a byte from the
  network. It parses HTTP, keeps the sessions and the limits, and serves the
  pages. At its start it checks that the hypervisor's window is refused it,
  and logs that it is (or stops).

When either ends, the other sees the pair closed and ends too. The pages are
`/usr/share/hvweb`'s files where it has them, else the small login and home
pages built in.

### What the split buys

The web half being nobody keeps a hole in its HTTP from root's files and from
the hypervisor's window: it cannot read `/etc/hvweb.conf` or the password
file, write anywhere root's, or reach SCREEN or INPUT itself. **It does not
make the web half harmless: treat it as root-equivalent.** The root half
checks every vm verb and its arguments again (above), but it takes the web
half's word that a logged-in session asked. Whoever runs code as the web half
can type on VM 0's keyboard (INPUT for machine 0 is VM 0's own desktop, as
root), run the vm verbs the page may, and read the screens. A token check in
the root half would not change that much: the web half sees every session's
cookie as the requests come, so it would only wait for the admin to log in.
What keeps the HTTP half honest is its size (one file, no parser libraries),
the limits above, and the allow lines: give hvweb only the addresses that need
it, or only nginx's.

## Tests

- `make test-c4pc-install`'s step 4b installs a hypervisor with
  `services=hvweb`: `/bin/hvweb` there, and `hvweb -d` in its `/etc/rc`.
- `make test-hvweb-host`: hvweb built for Linux (`gcc -D HVWEB_HOST`, its files
  under `.c4pc/hvweb-host-root`), driven by `src/c4pc/tests/test-hvweb.py`. Seconds.
  It runs the page under node too, with a DOM of its own (never a browser):
  test-hvweb-scale.js (the view's Scale menu, the mouse through it, connecting
  again) and test-hvweb-split.js (the list, the one chosen highlighted, a click
  switching the screen: the old stream closed, one opened for the new id, keys
  to it, one open at a time; /view?id=N).
- `make test-hvweb-auth`: the same checks against hvweb in VM 0 under QEMU, at
  the PC's 8080 through hvweb's own forward; then the log (the web half is
  nobody and was refused the window) and the console (the password only where
  `hvweb status` printed it).
- `make test-c4pc-tiles`: tiles.h on Linux (`src/c4pc/tests/test-tiles.c`): screens
  packed, every message unpacked and compared; nothing changed gives no tiles, a
  moved window exactly its tiles, a small message the rest over the next asks.
- `make test-hvweb-measure` (W4): the table above, in QEMU; it checks only that
  the frames came and the window was found and moved.
- `make test-c4pc-screen`: SCREEN in QEMU through `hvweb screen`: VM 0's display
  and a text guest's, each against THUMB, again at once (nothing), a line echoed
  on the guest's screen (`vm keys`: not all 1000 tiles; a full screen
  scrolls, so most of them), and INFO 0's `screenpack`.
- `make test-hvweb-view`: the view in QEMU, driven as view.js drives it
  (`src/c4pc/tests/test-hvweb-view.py`): the page and its files, the WebSocket's
  refusals, a text guest's first frame once it is at its shell (all 1000
  tiles), no frame while nothing changes, `echo hvweb-view-ok` typed in the
  view and printed by the guest, the frames after it (what changed, none
  anew), VM 0's display (all 3072
  tiles), a view closed when its session ends; then view.js's unpacker under
  node (`test-hvweb-view.js`) on the frames that came, against python's. Then
  the text form (W8): b's screen as cells (all 2000 at first, anew), `echo
  hvweb-text-ok` typed and found as a row of them, one character typed sent
  as one cell with the cursor moved; node applies the same messages with
  `HV.textApply` to the same cells, and gives them to `HV.TextView` in a small
  DOM of its own (no browser): the row reads as the line, and one cell is the
  cursor. Selecting and copying in a real browser is checked by hand.
  test-hvweb-host runs the view's checks that need no hypervisor.
- `make test-hvweb-admin`: the API in QEMU (`src/c4pc/tests/test-hvweb-admin.py`): a
  c4ix-text machine created, started, sent a line (seen on COM1 and in
  `/api/log`), stopped, given 96 MB (INFO says so once started again), renamed,
  moved onto a network of its own, forwarded to and back, refused deletion
  while it runs, deleted. test-hvweb-host runs the refusals (verbs, arguments, a
  form, another Origin, no session, settings out of range, create's paths).
- The review's checks (in test-hvweb-host, and where QEMU can, test-hvweb-auth
  and test-hvweb-admin): another task's number in the pid file (or in
  `/tmp/hvweb.pid`) never taken for hvweb's, a link at `hvweb.pid.new` not
  followed, the pid file 0600 in a 0700 folder; a head too big for its body is
  a 413 at once; 4 slow heads from one address, a 5th a 503, a session's
  request still answered; a head a byte a second closed at its limit; 16 slow
  heads from 4 addresses (Linux only: 127.0.0.2-5), the oldest closed, a
  session's request answered; create with a relative path, a file's name or
  `..`: 400; `hvweb password WORD` and a password of 7: refused; `hvweb off`
  takes the forward away (QEMU).
