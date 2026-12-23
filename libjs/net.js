// net.js - the machine's network card (docs/c4pc-network.md, N2): c4pc's
// NET window (src/c4pc/net.c), the same registers in page 0 that the
// kernel alone reaches, so the same C4IX drives it (src/c4ix/net.c):
//
//   0x580 STATUS  r: 1 a port (the link), 2 frames waiting, 4 the address
//                    or route changed since command 5 (a lease came or went)
//   0x584 MAC0    r: the MAC's bytes 0-3, the first in the low byte
//   0x588 MAC1    r: its bytes 4-5
//   0x58c IP      r: the address it is to have: 10.4.0.ID+1 on a hub, the
//                    lease's on a relay (0 until it comes)
//   0x590 ADDR    w: where in memory (physical) the next command reads or writes
//   0x594 LEN     w: how many bytes
//   0x598 CMD     w: 1 send the frame at ADDR, LEN bytes; 2 the next frame
//                    received into ADDR, LEN bytes at most; 3 the address of
//                    the machine named at ADDR (a C string: vmN, or its own
//                    name); 4 the route: word LEN of {gateway, DNS server,
//                    prefix bits, MTU}, 0 when there is none (a hub); 5 the
//                    change seen: STATUS's 4 cleared; r: the result -- bytes
//                    sent or received (0: none waiting), the address (0:
//                    none), the route's word, or -1
//   0x59c RXQ     r: frames waiting
//
// Its frames go to and come from a port: { send(frame), onframe } --
//   - a UDP socket to another machine (cli.js --net udp:..., to c4pc-host
//     or another cli.js: the same frames, a datagram each);
//   - a BroadcastChannel between a page's tabs (ChannelPort). There the
//     card is machine ID's on a hub: its MAC 52:54:00:c4:00:ID, its address
//     10.4.0.ID+1/24, as the hypervisor's switch gives them, so machines of
//     both kinds can share one network;
//   - a relay (RelayPort): jor1k's network, a WebSocket to a websockproxy
//     (github.com/benjamincburns/websockproxy), each binary message one
//     Ethernet frame with no FCS. The relay is a switch with the internet
//     behind it: it leases addresses by DHCP (10.5.0.0/16, gateway and DNS
//     10.5.0.1 on websockproxy's own), NATs what goes out, and refuses a
//     MAC another of its clients has. So a relay card (relayCard) has a
//     random MAC of its own, 02:c4:..., and leases its address here (Dhcp),
//     as c4pc leases one for a bridged machine: the kernel is told through
//     STATUS's 4 and reads IP and the route again. C4IX has no DHCP client
//     and needs none.
//
// A card of the hypervisor's machines (hvCard: hvnet.js's cardFor) is on
// one of its networks (docs/c4pc-network.md, "Networks"), a channel each,
// or on none (STATUS without its link): it hears where it is to be, and
// the other machines' names and addresses, on the switch's control channel
// (CHANNEL-ctl), and moves at once, as a c4pc machine does at vm net. The
// networks are a learning switch's (SwitchTable, SwitchPort): a frame
// goes to the one machine it is for, and only broadcasts and frames for a
// MAC not yet learnt go to all of them.
//
// It keeps 64 frames for the kernel, takes only those for its MAC or
// broadcast, and drops (counted) what it has no room for. Nothing here is
// Node's: a page's worker fits one, and so does Node 22's WebSocket.

export const NET_BASE = 0x580, NET_END = 0x5a0;
const STATUS = 0x580, MAC0 = 0x584, MAC1 = 0x588, IP = 0x58c, ADDR = 0x590, LEN = 0x594, CMD = 0x598, RXQ = 0x59c;
const C_SEND = 1, C_RECV = 2, C_RESOLVE = 3, C_ROUTE = 4, C_ACK = 5;
const NQ = 64, FMAX = 1536;

export class NetCard {
  // opts.mac: a MAC of its own (a relay's card), and then no address until
  // a lease gives one (setLease)
  constructor(port, id = 1, name = '', opts = {}) {
    this.id = id | 0;
    this.name = name || `vm${this.id}`;
    this.mac = opts.mac ? new Uint8Array(opts.mac) : new Uint8Array([0x52, 0x54, 0x00, 0xc4, (this.id >> 8) & 255, this.id & 255]);
    this.ip = opts.mac ? 0 : (0x0a040001 + this.id) >>> 0;
    this.route = null;                  // {gw, dns, bits, mtu}: a lease's; null on a hub
    this.changed = false;               // STATUS's 4
    this.link = true;                   // STATUS's 1: false unplugged (hvCard, vm net NAME none)
    this.peers = null;                  // the hypervisor's machines: [id, name, ip] each (hvCard)
    this.ctl = null;
    this.dhcp = null;                   // a relay's card: its lease (Dhcp)
    this.q = [];
    this.addr = 0; this.len = 0; this.result = 0;
    this.rx = 0; this.tx = 0; this.rxb = 0; this.txb = 0; this.drops = 0;
    this.arena = null;                  // bus.js
    this.onwake = null;                 // a frame came: the host ends a nap (cli.js, worker.js)
    this.port = port;
    port.onframe = f => this.receive(f);
  }
  receive(f) {
    if (!(f instanceof Uint8Array)) f = new Uint8Array(f);
    if (f.length < 14 || f.length > FMAX) return;
    // its own MAC, or a broadcast or multicast: a hub's frames are everyone's
    if (!(f[0] & 1)) for (let k = 0; k < 6; k++) if (f[k] !== this.mac[k]) return;
    // DHCP's replies are the card's own (to the client's port 68)
    if (this.dhcp && this.dhcp.take(f)) return;
    if (this.q.length >= NQ) { this.drops++; return; }
    this.q.push(f);
    this.rx++; this.rxb += f.length;
    if (this.onwake) this.onwake();
  }
  // a lease came (or was renewed with something new): the kernel reads it
  // all again when it sees STATUS's 4
  setLease(ip, bits, gw, dns, mtu) {
    const r = { gw: gw >>> 0, dns: dns >>> 0, bits: bits | 0, mtu: mtu | 0 };
    const o = this.route;
    if (this.ip === ip >>> 0 && o && o.gw === r.gw && o.dns === r.dns && o.bits === r.bits && o.mtu === r.mtu) return;
    this.ip = ip >>> 0; this.route = r; this.changed = true;
    if (this.onwake) this.onwake();
  }
  // ... or ended: no address
  clearLease() {
    if (!this.ip && !this.route) return;
    this.ip = 0; this.route = null; this.changed = true;
    if (this.onwake) this.onwake();
  }
  // onto another port (the hypervisor's network SEG's, or none: no link)
  // at address IP with route ROUTE: the kernel sees it at STATUS's 4
  retune(port, ip, route, link = true) {
    if (this.port && this.port.close) this.port.close();
    this.port = port || { send() {}, close() {} };
    this.port.onframe = f => this.receive(f);
    this.q = [];                        // what waited was the other network's
    this.ip = ip >>> 0; this.route = route ? { ...route } : null; this.link = !!link;
    this.changed = true;
    if (this.onwake) this.onwake();
  }
  // a name to an address: one of the hypervisor's machines (its name, or
  // vmN), as c4pc's switch answers; else vmN is 10.4.0.N+1, as beyond it (a hub's)
  resolve(s) {
    const m = /^vm(\d+)$/.exec(s);
    if (this.peers) {
      for (const [id, name, ip] of this.peers) if (ip && m && id === +m[1]) return ip | 0;
      for (const [, name, ip] of this.peers) if (ip && name === s) return ip | 0;
      return s === this.name ? this.ip | 0 : 0;
    }
    if (m && +m[1] < 254 && !this.dhcp) return (0x0a040001 + +m[1]) | 0;
    if (s === this.name) return this.ip | 0;
    return 0;
  }
  read32(a) {
    switch (a) {
      case STATUS: return (this.link ? 1 : 0) | (this.q.length ? 2 : 0) | (this.changed ? 4 : 0);
      case MAC0: return (this.mac[0] | this.mac[1] << 8 | this.mac[2] << 16 | this.mac[3] << 24) | 0;
      case MAC1: return this.mac[4] | this.mac[5] << 8;
      case IP: return this.ip | 0;
      case ADDR: return this.addr | 0;
      case LEN: return this.len | 0;
      case CMD: return this.result | 0;
      case RXQ: return this.q.length;
    }
    return 0;
  }
  write32(a, v) {
    switch (a) {
      case ADDR: this.addr = v >>> 0; return;
      case LEN: this.len = v >>> 0; return;
      case CMD: break;
      default: return;
    }
    const u8 = this.arena.u8, at = this.addr, n = this.len;
    this.result = -1;
    if (v === C_SEND) {
      if (n < 14 || n > FMAX || at + n > u8.length) return;
      const f = u8.slice(at, at + n);
      this.tx++; this.txb += n;
      try { this.port.send(f); } catch { /* dropped, as a cable would */ }
      this.result = n;
    } else if (v === C_RECV) {
      if (!this.q.length) { this.result = 0; return; }
      const f = this.q[0];
      const m = Math.min(f.length, n);
      if (at + m > u8.length) return;
      if (this.arena.watch !== null) this.arena.watch.wdev(at, m, 6);      // the debugger's (dbg.js)
      u8.set(m < f.length ? f.subarray(0, m) : f, at);
      this.q.shift();
      this.result = f.length;
    } else if (v === C_RESOLVE) {
      let s = '';
      for (let k = 0; k < 39 && at + k < u8.length && u8[at + k]; k++) s += String.fromCharCode(u8[at + k]);
      this.result = this.resolve(s);
    } else if (v === C_ROUTE) {
      // as c4pc's for a bridged machine: the prefix 0 while there is no address
      const r = this.route;
      const w = r ? [r.gw, r.dns, this.ip ? r.bits : 0, r.mtu] : [0, 0, 0, 0];
      this.result = n < 4 ? w[n] | 0 : 0;
    } else if (v === C_ACK) {
      this.changed = false;
      this.result = 0;
    }
  }
  // frames in and out, bytes in and out, dropped (c4pc's net_counts)
  counts() { return [this.rx, this.tx, this.rxb, this.txb, this.drops]; }
  close() {
    if (this.ctl) { this.ctl.close(); this.ctl = null; }
    if (this.dhcp) this.dhcp.stop();
    if (this.port && this.port.close) this.port.close();
  }
}

// A page's tabs as a hub: every frame to every other tab that has one
// (BroadcastChannel NAME), each card keeping its own MAC's and broadcasts
export class ChannelPort {
  constructor(name = 'c4net') {
    this.onframe = null;
    this.bc = new BroadcastChannel(name);
    this.bc.onmessage = e => { if (this.onframe) this.onframe(new Uint8Array(e.data)); };
  }
  send(f) { this.bc.postMessage(f); }
  close() { this.bc.close(); }
}

// The hypervisor's networks (hvnet.js): network SEG's channel, the
// switch's CHANNEL for nat (0) as before; and its control channel
export const segChannel = (channel, seg) => seg ? `${channel}-n${seg}` : channel;
export const ctlChannel = channel => `${channel}-ctl`;
// ... machine ID's own port (what the switch sends it alone), and the
// router's on NAT network SEG
export const portChannel = (channel, id) => `${channel}-p${id}`;
export const routerChannel = (channel, seg) => `${channel}-r${seg}`;

// ---- The switch (hvnet.js; docs/c4pc-network.md, "libjs's switch") ------
// A learning switch of 16 ports, a port a machine (its hypervisor id), its
// table in a SharedArrayBuffer that hvnet.js makes and every card is given
// (cardFor's spec.table). As c4pc's switch runs on the sending machine's
// processor, this one runs on the sending card's thread: a frame goes from
// it to the machine it is for, with no switch between.
//
//   - each port listens on its network's flood channel (segChannel) and on
//     its own (portChannel); the router on each NAT network's flood channel
//     and its own there (routerChannel)
//   - a port learns the source MACs of what it sends, in its own slot of
//     the table, and no other writes there (hvnet.js clears the slot of a
//     machine that has stopped): one writer a slot, so no lock. A slot's
//     sequence word is odd while its owner writes it; a reader that sees
//     that, or sees it change, sends the frame by flood instead
//   - a frame for a broadcast or multicast address goes by flood; for the
//     router's MAC there (52:54:00:c4:SEG:fe) to the router; for a MAC
//     learnt on a port of the same network to that port alone; else by
//     flood. One for the sender's own port is dropped. A MAC is forgotten
//     300 s after it was last seen
//   - every frame on a network is counted once, by its sender (NETINFO)
//
// Int32 words: 0 SW_MAGIC; 2 + 2*SEG the network's frames and bytes (they
// wrap at 32 bits, as NETINFO's do); PORT0 + SLOT*ID a port's slot: its
// sequence, its network + 1 (0: none), then SW_MACS of {MAC bytes 0-3,
// bytes 4-5 | 0x10000, the second last seen}.
export const SW_PORTS = 16, SW_MACS = 4, SW_AGE = 300;
const SW_MAGIC = 0x63347377, SW_NETS = 8, NET0 = 2, PORT0 = NET0 + 2 * SW_NETS, SLOT = 2 + 3 * SW_MACS;
const SW_WORDS = PORT0 + SLOT * SW_PORTS;
const macHi = (b, o) => (b[o] << 24) | (b[o + 1] << 16) | (b[o + 2] << 8) | b[o + 3];
const macLo = (b, o) => 0x10000 | (b[o + 4] << 8) | b[o + 5];
const secs = () => Math.floor(Date.now() / 1000) | 0;
// machine ID's MAC on the hypervisor's switch, as c4pc gives it
export const hvMac = id => new Uint8Array([0x52, 0x54, 0x00, 0xc4, (id >> 8) & 255, id & 255]);

export class SwitchTable {
  // a new table, or TABLE (a SharedArrayBuffer) another made
  constructor(table = null) {
    this.sab = table || new SharedArrayBuffer(SW_WORDS * 4);
    this.w = new Int32Array(this.sab);
    if (!table) this.w[0] = SW_MAGIC;
    this.now = secs;                    // (tests: the clock)
  }
  static ok(table) {
    return typeof SharedArrayBuffer !== 'undefined' && table instanceof SharedArrayBuffer &&
      table.byteLength >= SW_WORDS * 4 && new Int32Array(table)[0] === SW_MAGIC;
  }
  slot(id) { return id >= 0 && id < SW_PORTS ? PORT0 + SLOT * id : -1; }
  // the owner writes its slot: the sequence odd meanwhile
  begin(s) { Atomics.add(this.w, s, 1); }
  end(s) { Atomics.add(this.w, s, 1); }
  // port ID is on network SEG now (255: none), what it had learnt forgotten
  // (its start, vm net): its owner's
  claim(id, seg) {
    const s = this.slot(id), w = this.w;
    if (s < 0) return;
    this.begin(s);
    Atomics.store(w, s + 1, seg >= 0 && seg < SW_NETS ? seg + 1 : 0);
    for (let k = 0; k < 3 * SW_MACS; k++) Atomics.store(w, s + 2 + k, 0);
    this.end(s);
  }
  // port ID has gone (its machine stopped, or was deleted): hvnet.js's,
  // once nothing runs there to write it
  clear(id) { this.claim(id, 255); }
  // port ID sent from the MAC at B[O]: learnt, or seen again (its owner's)
  learn(id, b, o = 6) {
    const s = this.slot(id), w = this.w;
    if (s < 0 || (b[o] & 1)) return;
    const hi = macHi(b, o), lo = macLo(b, o), now = this.now();
    let free = -1, old = -1, oldAt = 0;
    for (let k = 0; k < SW_MACS; k++) {
      const e = s + 2 + 3 * k;
      const ehi = Atomics.load(w, e), elo = Atomics.load(w, e + 1);
      if (ehi === hi && elo === lo) {
        if (Atomics.load(w, e + 2) !== now) Atomics.store(w, e + 2, now);
        return;
      }
      if (!elo) { if (free < 0) free = e; continue; }
      const at = Atomics.load(w, e + 2);
      if (old < 0 || at < oldAt) { old = e; oldAt = at; }
    }
    const e = free >= 0 ? free : old;
    this.begin(s);
    Atomics.store(w, e, hi); Atomics.store(w, e + 1, lo); Atomics.store(w, e + 2, now);
    this.end(s);
  }
  // the port on network SEG that MAC B[O] was learnt on: its id, or -1
  // (not known, or a slot being written: flood)
  lookup(seg, b, o = 0) {
    const w = this.w, hi = macHi(b, o), lo = macLo(b, o), now = this.now();
    for (let id = 0; id < SW_PORTS; id++) {
      const s = PORT0 + SLOT * id;
      const q = Atomics.load(w, s);
      if (q & 1) continue;
      if (Atomics.load(w, s + 1) !== seg + 1) continue;
      for (let k = 0; k < SW_MACS; k++) {
        const e = s + 2 + 3 * k;
        if (Atomics.load(w, e) !== hi || Atomics.load(w, e + 1) !== lo) continue;
        if (now - Atomics.load(w, e + 2) > SW_AGE) break;
        return Atomics.load(w, s) === q ? id : -1;
      }
    }
    return -1;
  }
  // port ID's MACs, as learnt (INFO, tests)
  macs(id) {
    const s = this.slot(id), L = [];
    if (s < 0) return L;
    for (let k = 0; k < SW_MACS; k++) {
      const e = s + 2 + 3 * k, hi = this.w[e], lo = this.w[e + 1];
      if (lo) L.push(new Uint8Array([hi >>> 24, (hi >>> 16) & 255, (hi >>> 8) & 255, hi & 255, (lo >> 8) & 255, lo & 255]));
    }
    return L;
  }
  seg(id) { const s = this.slot(id); return s < 0 ? 255 : (this.w[s + 1] ? this.w[s + 1] - 1 : 255); }
  // a frame of LEN bytes on network SEG
  count(seg, len) {
    if (seg < 0 || seg >= SW_NETS) return;
    Atomics.add(this.w, NET0 + 2 * seg, 1);
    Atomics.add(this.w, NET0 + 2 * seg + 1, len);
  }
  counts(seg) { return [Atomics.load(this.w, NET0 + 2 * seg) >>> 0, Atomics.load(this.w, NET0 + 2 * seg + 1) >>> 0]; }
}

// A port of the switch: machine ID's (its card's frames; MAC, when it is
// known, learnt at once: a C4IX card's; else from its first frame out:
// Linux's), or the router's on network SEG (ID -1). { send, onframe,
// close } as ChannelPort. sent: frames to one port, by flood, to the
// router; heard: frames that came (tests: what a bystander is spared)
export class SwitchPort {
  constructor(channel, id, seg, table, mac = null) {
    this.channel = channel; this.id = id; this.seg = seg;
    this.t = table instanceof SwitchTable ? table : new SwitchTable(table);
    this.onframe = null;
    this.out = new Map();
    this.sent = [0, 0, 0]; this.heard = 0;
    const take = e => { this.heard++; if (this.onframe) this.onframe(new Uint8Array(e.data)); };
    this.flood = new BroadcastChannel(segChannel(channel, seg));
    this.flood.onmessage = take;
    this.own = new BroadcastChannel(id < 0 ? routerChannel(channel, seg) : portChannel(channel, id));
    this.own.onmessage = take;
    if (id >= 0) {
      this.t.claim(id, seg);
      if (mac) this.t.learn(id, mac, 0);
    }
  }
  to(name) {
    let c = this.out.get(name);
    if (!c) { c = new BroadcastChannel(name); this.out.set(name, c); }
    return c;
  }
  send(f) {
    if (!(f instanceof Uint8Array) || f.length < 14) return;
    const t = this.t, seg = this.seg;
    if (this.id >= 0) t.learn(this.id, f, 6);
    t.count(seg, f.length);
    if (f[0] & 1) { this.sent[1]++; this.flood.postMessage(f); return; }
    if (this.id >= 0 && f[0] === 0x52 && f[1] === 0x54 && f[2] === 0 && f[3] === 0xc4 && f[4] === seg && f[5] === 0xfe) {
      this.sent[2]++; this.to(routerChannel(this.channel, seg)).postMessage(f); return;
    }
    const p = t.lookup(seg, f, 0);
    if (p >= 0 && p === this.id) return;           // back to where it came from: dropped
    if (p >= 0) { this.sent[0]++; this.to(portChannel(this.channel, p)).postMessage(f); return; }
    this.sent[1]++; this.flood.postMessage(f);
  }
  close() {
    this.flood.close(); this.own.close();
    for (const c of this.out.values()) c.close();
    this.out.clear();
  }
}
// A card of the hypervisor's machine SPEC.id (hvnet.js cardFor: { channel,
// id, name, hv, seg, ip, route, link }; seg 255 none). It says hello on
// the control channel, and is told there where it is to be ({ op: 'tune',
// id, seg, ip, route, link }) and who the machines are ({ op: 'peers',
// list }), at its start and whenever that changes (vm net, vm network).
// With the switch's table (spec.table) it is a port of the switch
// (SwitchPort); without, a station of a hub, every frame of its network's
// heard (ChannelPort), as before the switch
export function hvCard(spec) {
  const id = spec.id | 0, seg = spec.seg === undefined ? 0 : spec.seg;
  const on = spec.link !== false && seg !== 255;
  const table = SwitchTable.ok(spec.table) ? new SwitchTable(spec.table) : null;
  const portOn = s => table ? new SwitchPort(spec.channel, id, s, table, hvMac(id)) : new ChannelPort(segChannel(spec.channel, s));
  if (table && !on) table.claim(id, 255);
  const card = new NetCard(on ? portOn(seg) : { send() {}, close() {} }, id, spec.name || '');
  card.ip = on ? (spec.ip === undefined ? (0x0a040001 + id) >>> 0 : spec.ip >>> 0) : 0;
  if (spec.route && on) card.route = { ...spec.route };
  card.link = on;
  card.seg = on ? seg : 255;
  if (spec.peers) card.peers = spec.peers;
  if (typeof BroadcastChannel === 'undefined') return card;
  const bc = new BroadcastChannel(ctlChannel(spec.channel));
  bc.onmessage = e => {
    const m = e.data;
    if (!m || typeof m !== 'object') return;
    if (m.op === 'peers') card.peers = m.list;
    else if (m.op === 'tune' && m.id === id) {
      const s = m.link ? m.seg : 255;
      if (s === card.seg && card.ip === m.ip >>> 0 && JSON.stringify(card.route) === JSON.stringify(m.route || null)) return;
      card.seg = s;
      if (table && !m.link) table.claim(id, 255);       // unplugged: its MACs forgotten
      card.retune(m.link ? portOn(s) : null, m.link ? m.ip : 0, m.link ? m.route : null, m.link);
    }
  };
  card.ctl = bc;
  bc.postMessage({ op: 'hello', id });
  return card;
}

// A relay: a WebSocket to URL (ws: or wss:), one binary message a frame
// each way, as jor1k's ethernet.js has it (a text "ping:X" is answered
// "pong:X", an old relay's keep-alive). When it closes it opens again,
// after 1 s, then 2, 4 ... 30 s, for as long as the card is there; onopen
// says each time it is up (the lease is asked for again). frames sent
// while it is down are lost, as on a cable that is out.
export class RelayPort {
  constructor(url, opts = {}) {
    this.url = url;
    this.onframe = null;
    this.onopen = null;
    this.log = opts.log || (() => {});
    this.WS = opts.WebSocket || globalThis.WebSocket;
    this.ws = null; this.timer = null; this.closed = false;
    this.backoff = 1000;
    this.up = false; this.opens = 0;
  }
  open() {
    if (this.closed) return;
    let ws;
    try { ws = new this.WS(this.url); } catch (e) { this.log(`net: relay ${this.url}: ${e.message}`); this.again(); return; }
    this.ws = ws;
    ws.binaryType = 'arraybuffer';
    ws.onopen = () => {
      this.up = true; this.opens++; this.backoff = 1000;
      this.log(`net: relay ${this.url}: connected`);
      if (this.onopen) this.onopen();
    };
    ws.onmessage = e => {
      if (typeof e.data === 'string') {
        if (e.data.startsWith('ping:')) try { ws.send('pong:' + e.data.slice(5)); } catch { /* closing */ }
        return;
      }
      if (this.onframe) this.onframe(new Uint8Array(e.data));
    };
    ws.onerror = () => {};              // the close that follows says it
    ws.onclose = () => {
      if (this.ws !== ws) return;
      const was = this.up;
      this.ws = null; this.up = false;
      if (this.closed) return;
      this.log(`net: relay ${this.url}: ${was ? 'closed' : 'no answer'}; again in ${this.backoff / 1000} s`);
      this.again();
    };
  }
  again() {
    if (this.closed) return;
    clearTimeout(this.timer);
    this.timer = setTimeout(() => { this.timer = null; this.open(); }, this.backoff);
    if (this.timer && this.timer.unref) this.timer.unref();
    this.backoff = Math.min(this.backoff * 2, 30000);
  }
  send(f) {
    const ws = this.ws;
    if (ws && ws.readyState === 1) ws.send(f);
  }
  close() {
    this.closed = true;
    clearTimeout(this.timer); this.timer = null;
    const ws = this.ws;
    this.ws = null; this.up = false;
    if (ws) try { ws.close(); } catch { /* never opened */ }
  }
}

// A random MAC of the card's own: locally administered (02), c4, and 4
// random bytes -- a relay refuses one that another client already has,
// so each tab, each boot, has its own
export function randomMac() {
  const m = new Uint8Array(6);
  globalThis.crypto.getRandomValues(m);
  m[0] = 0x02; m[1] = 0xc4;
  return m;
}

// ---- DHCP: the card's lease (RFC 2131), the client side ------------------
// INIT sends DISCOVER (broadcast) until an OFFER comes; REQUESTING asks for
// it until the ACK (BOUND) or a NAK (INIT again); at T1 RENEWING asks the
// server again with the address it holds, at T2 REBINDING anyone, and at
// the lease's end the address goes (the card says so) and INIT starts.
// Everything is broadcast, to the client's port 68 from 67: a relay
// floods its other clients' DHCP too, so only replies with this xid and
// the card's MAC are taken. When the relay's socket opens again (linkUp),
// an address held is asked for again (INIT-REBOOT), else INIT.

const ip4 = (b, o) => ((b[o] << 24) | (b[o + 1] << 16) | (b[o + 2] << 8) | b[o + 3]) >>> 0;
const put4 = (b, o, v) => { b[o] = v >>> 24; b[o + 1] = (v >>> 16) & 255; b[o + 2] = (v >>> 8) & 255; b[o + 3] = v & 255; };
export const ipStr = v => `${v >>> 24}.${(v >>> 16) & 255}.${(v >>> 8) & 255}.${v & 255}`;
function csum(b, o, n) {
  let s = 0;
  for (let i = 0; i < n; i += 2) s += (b[o + i] << 8) | (i + 1 < n ? b[o + i + 1] : 0);
  while (s > 0xffff) s = (s & 0xffff) + (s >>> 16);
  return ~s & 0xffff;
}
const D_DISCOVER = 1, D_OFFER = 2, D_REQUEST = 3, D_ACK = 5, D_NAK = 6;

export class Dhcp {
  constructor(card, opts = {}) {
    this.card = card;
    this.log = opts.log || (() => {});
    this.now = opts.now || (() => Date.now());
    this.name = opts.name || 'c4ix';    // its host name (option 12)
    this.state = 'off';
    this.xid = 0; this.tries = 0; this.timer = null;
    this.offer = 0; this.server = 0;
    this.lease = null;                  // {ip, bits, gw, dns, mtu, server, at, t1, t2, end} (ms)
    this.leases = 0;                    // ACKs taken (tests)
  }
  // it asks as NAME from now on (vm rename, a guest's hostname): at once
  // if it holds a lease, so the server's list follows (dhcp.c)
  rename(name) {
    if (!name || name === this.name) return;
    this.name = name;
    if (this.state === 'bound' && this.lease) this.send(D_REQUEST, { ci: this.lease.ip });
  }
  // the relay is up (again)
  linkUp() {
    if (this.lease && this.now() < this.lease.end) this.go('rebooting');
    else this.go('init');
  }
  stop() { clearTimeout(this.timer); this.timer = null; this.state = 'off'; }
  go(state) {
    this.state = state; this.tries = 0;
    this.xid = (Math.random() * 0x100000000) >>> 0;
    this.step();
  }
  // send what the state asks for, and its retry's timer: 4 s doubling to
  // 32 s (RFC 2131 4.1); renewing and rebinding ask again at half the time
  // left to T2 or the end, no less than 10 s
  step() {
    clearTimeout(this.timer); this.timer = null;
    const L = this.lease, now = this.now();
    let wait = Math.min(4000 << Math.min(this.tries, 3), 32000);
    switch (this.state) {
      case 'init': this.send(D_DISCOVER); break;
      case 'requesting':
        if (this.tries >= 4) { this.go('init'); return; }
        this.send(D_REQUEST, { req: this.offer, server: this.server });
        break;
      case 'rebooting':
        if (this.tries >= 2) { this.lost(); this.go('init'); return; }
        this.send(D_REQUEST, { req: L.ip });
        break;
      case 'renewing': case 'rebinding': {
        const until = this.state === 'renewing' ? L.t2 : L.end;
        if (now >= until) { if (this.state === 'renewing') { this.go('rebinding'); } else { this.lost(); this.go('init'); } return; }
        this.send(D_REQUEST, { ci: L.ip });
        wait = Math.max(10000, (until - now) / 2);
        if (now + wait > until) wait = until - now;
        break;
      }
      case 'bound':
        // the next thing to do: renew at T1
        this.arm(L.t1 - now, () => this.go('renewing'));
        return;
      default: return;
    }
    this.tries++;
    this.arm(wait, () => this.step());
  }
  arm(ms, fn) {
    clearTimeout(this.timer);
    this.timer = setTimeout(() => { this.timer = null; fn(); }, Math.max(0, ms));
    if (this.timer && this.timer.unref) this.timer.unref();
  }
  lost() {
    if (this.lease) this.log(`net: lease of ${ipStr(this.lease.ip)} ended`);
    this.lease = null;
    this.card.clearLease();
  }
  // a DHCP message from 0.0.0.0:68 to 255.255.255.255:67, in an Ethernet
  // broadcast: TYPE, and the address asked for (req), the server (server),
  // or the address held (ci: renewing)
  send(type, o = {}) {
    const mac = this.card.mac;
    const opt = [53, 1, type, 61, 7, 1, ...mac, 55, 5, 1, 3, 6, 26, 51, 57, 2, 2, 64];
    if (o.req) { opt.push(50, 4); const b = [0, 0, 0, 0]; put4(b, 0, o.req); opt.push(...b); }
    if (o.server) { opt.push(54, 4); const b = [0, 0, 0, 0]; put4(b, 0, o.server); opt.push(...b); }
    const host = [...this.name.slice(0, 64)].map(c => c.charCodeAt(0) & 255);
    opt.push(12, host.length, ...host);
    opt.push(255);
    const bl = 240 + opt.length, ul = 8 + bl, il = 20 + ul;
    const f = new Uint8Array(14 + Math.max(il, 46));
    f.fill(255, 0, 6); f.set(mac, 6); f[12] = 8; f[13] = 0;
    const ip = 14;
    f[ip] = 0x45; f[ip + 2] = il >> 8; f[ip + 3] = il & 255; f[ip + 8] = 64; f[ip + 9] = 17;
    if (o.ci) put4(f, ip + 12, o.ci);
    put4(f, ip + 16, 0xffffffff);
    const c = csum(f, ip, 20); f[ip + 10] = c >> 8; f[ip + 11] = c & 255;
    const u = ip + 20;
    f[u + 1] = 68; f[u + 3] = 67; f[u + 4] = ul >> 8; f[u + 5] = ul & 255;  // UDP checksum 0: none
    const b = u + 8;
    f[b] = 1; f[b + 1] = 1; f[b + 2] = 6;
    put4(f, b + 4, this.xid);
    if (o.ci) put4(f, b + 12, o.ci);
    else f[b + 10] = 0x80;                                  // the broadcast flag: no address to unicast to yet
    f.set(mac, b + 28);
    f.set([99, 130, 83, 99], b + 236);
    f.set(opt, b + 240);
    try { this.card.port.send(f); } catch { /* the relay is down */ }
  }
  // a frame for the card: true when it is UDP to port 68 (DHCP's client),
  // taken here whether it is this client's reply or not
  take(f) {
    if (f.length < 42 || f[12] !== 8 || f[13] !== 0 || (f[14] >> 4) !== 4 || f[23] !== 17) return false;
    const ihl = (f[14] & 15) * 4, u = 14 + ihl;
    if (f.length < u + 8 || ((f[u + 2] << 8) | f[u + 3]) !== 68) return false;
    const b = u + 8;
    if (f.length < b + 240 || f[b] !== 2 || ip4(f, b + 4) !== this.xid) return true;
    for (let k = 0; k < 6; k++) if (f[b + 28 + k] !== this.card.mac[k]) return true;
    if (ip4(f, b + 236) !== 0x63825363) return true;
    const o = {};
    for (let i = b + 240; i < f.length && f[i] !== 255;) {
      if (f[i] === 0) { i++; continue; }
      const n = f[i + 1];
      if (i + 2 + n > f.length) break;
      o[f[i]] = f.subarray(i + 2, i + 2 + n);
      i += 2 + n;
    }
    const type = o[53] ? o[53][0] : 0, yi = ip4(f, b + 16);
    const server = o[54] && o[54].length >= 4 ? ip4(o[54], 0) : 0;
    if (type === D_OFFER && this.state === 'init' && yi) {
      this.offer = yi; this.server = server;
      this.go('requesting');
    } else if (type === D_ACK && ['requesting', 'rebooting', 'renewing', 'rebinding'].includes(this.state) && yi) {
      this.bind(yi, server, o);
    } else if (type === D_NAK && ['requesting', 'rebooting', 'renewing', 'rebinding'].includes(this.state)) {
      this.log('net: DHCP NAK: asking afresh');
      this.lost();
      this.go('init');
    }
    return true;
  }
  bind(yi, server, o) {
    const now = this.now();
    const secs = o[51] && o[51].length >= 4 ? ip4(o[51], 0) : 3600;
    const span = Math.min(secs, 0x7fffffff / 1000 | 0) * 1000;
    const t1 = o[58] && o[58].length >= 4 ? ip4(o[58], 0) * 1000 : span / 2;
    const t2 = o[59] && o[59].length >= 4 ? ip4(o[59], 0) * 1000 : span * 7 / 8;
    let bits = 24;
    if (o[1] && o[1].length >= 4) { const m = ip4(o[1], 0); bits = 0; while (bits < 32 && (m << bits) & 0x80000000) bits++; }
    const gw = o[3] && o[3].length >= 4 ? ip4(o[3], 0) : 0;
    const dns = o[6] && o[6].length >= 4 ? ip4(o[6], 0) : 0;
    const mtu = o[26] && o[26].length >= 2 ? Math.max(576, Math.min(1500, (o[26][0] << 8) | o[26][1])) : 1500;
    const fresh = !this.lease || this.lease.ip !== yi;
    this.lease = { ip: yi, bits, gw, dns, mtu, server: server || (this.lease && this.lease.server) || 0, at: now, t1: now + t1, t2: now + t2, end: now + span };
    this.leases++;
    if (fresh) this.log(`net: leased ${ipStr(yi)}/${bits}, gateway ${ipStr(gw)}, DNS ${ipStr(dns)}, for ${secs} s`);
    this.card.setLease(yi, bits, gw, dns, mtu);
    this.state = 'bound'; this.tries = 0;
    this.step();
  }
}

// A card on a relay: its own MAC, its lease by DHCP, the socket opened
// (cli.js --net relay:URL, the page's network). opts.log says what the
// relay and the lease do.
export function relayCard(url, opts = {}) {
  const log = opts.log || (() => {});
  const port = new RelayPort(url, { log, WebSocket: opts.WebSocket });
  const card = new NetCard(port, 1, '', { mac: opts.mac || randomMac() });
  card.dhcp = new Dhcp(card, { log, now: opts.now, name: opts.name });
  port.onopen = () => card.dhcp.linkUp();
  port.open();
  return card;
}
