# hvweb: the hypervisor on the web

`hvweb` serves c4pc's hypervisor to a browser on the LAN, from the control
machine (VM 0), behind a password. It is plain HTTP on port 8080: put your
nginx in front for HTTPS, or use an SSH forward (below). This page grows with
the plan's steps (plan-hvweb, helios `~/gate/plans/plan-hvweb.md`): W1, the
server and its login, is what is here so far. The machines, their screens and
the admin pages come in W3 and W5.

## Turning it on

At VM 0's console, as root:

```
hvweb on
hvweb status
```

`hvweb on` makes a password the first time, adds `hvweb -d` to the boot
script (`/etc/rc`), starts the server, and keeps the change (`sync`). In NAT,
the server adds `vm forward tcp 8080 0:8080` itself, so the PC's own address
reaches it: `http://PC:8080/`. When VM 0 is bridged (GRUB's "bridged"
entries), the forward is refused and not needed: VM 0's own address is on the
LAN.

| Command | What it does |
|---|---|
| `hvweb on [-p PORT]` | serve now and at every boot (port 8080, or PORT, kept in the conf) |
| `hvweb off` | stop, and take its line out of `/etc/rc` |
| `hvweb` or `hvweb status` | on or off at boot, running or not, the port, the password, who may connect |
| `hvweb password [WORD]` | a new password: 8 characters made, or WORD (4-64). Every session ends |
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
origin https://hv.example.home
```

- `allow A.B.C.D[/N]`: who may connect (anyone, when there is none).
- `proxy A.B.C.D`: nginx in front. Its `X-Forwarded-For` (the browser's
  address, for `allow` and the limits) and `X-Forwarded-Proto` (`https`: the
  cookie is `Secure`) are believed; nobody else's are.
- `origin URL`: the browser's origin when it comes through the proxy.

`hvweb on` or `hvweb -d` again reads it.

## nginx in front

```
server {
    listen 443 ssl;
    server_name hv.example.home;
    ssl_certificate     /etc/nginx/certs/hv.crt;
    ssl_certificate_key /etc/nginx/certs/hv.key;
    location / {
        proxy_pass http://PC:8080;
        proxy_set_header Host $host;
        proxy_set_header X-Forwarded-For $proxy_add_x_forwarded_for;
        proxy_set_header X-Forwarded-Proto $scheme;
        proxy_http_version 1.1;
        proxy_set_header Upgrade $http_upgrade;
        proxy_set_header Connection "upgrade";
    }
}
```

and in `/etc/hvweb.conf`, `proxy` with nginx's address, `origin
https://hv.example.home`, and `allow` with nginx's address alone, so that
nothing else on the LAN reaches the page.

## Over SSH instead

With `sshd on` in VM 0: `ssh -L 8080:127.0.0.1:8080 root@PC` (or PuTTY's
tunnel), then `http://localhost:8080/`. Browsers count localhost as a secure
context, and SSH encrypts it.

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

## Tests

- `make test-hvweb-host`: hvweb built for Linux (`gcc -D HVWEB_HOST`, its files
  under `.c4pc/hvweb-host-root`), driven by `src/c4pc/test-hvweb.py`. Seconds.
- `make test-hvweb-auth`: the same checks against hvweb in VM 0 under QEMU, at
  the PC's 8080 through hvweb's own forward; then the log (the web half is
  nobody and was refused the window) and the console (the password only where
  `hvweb status` printed it).
