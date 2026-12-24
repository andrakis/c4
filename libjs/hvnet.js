// hvnet.js - the hypervisor's network in libjs (docs/c4pc-network.md;
// c4pc's net.c, nat.c, dhcp.c): its machines on a switch of networks, and
// the router (nat.js) the gateway of each NAT one, with a way out.
//
// The networks (docs/c4pc-network.md, "Networks"; net.c's nets[]), eight
// at most:
//   0 nat   10.4.0.0/24, the router 10.4.0.254, its way out on: VM 0 at
//           10.4.0.1, guest N at 10.4.0.N+1, as ever
//   1 lan   bridged: here the relay, a card of the machine's own on it
//   2-7     the user's NAT networks (vm network add, C_NETDEF): a subnet
//           each (/16 to /28), the router at its last host (MAC
//           52:54:00:c4:SEG:fe), a machine at base + ID + 1, the way out on
//           or off (host-only: the gateway answers, nothing goes past it)
// A machine is on one of them, or on none (unplugged: no link). The
// networks do not reach each other.
//
// Each network is a learning switch's (net.js SwitchTable, SwitchPort;
// docs/c4pc-network.md, "libjs's switch"): its machines' cards -- each a
// thread of its own, VM 0's and each guest's -- are its ports, and each
// sends a frame to the one port it is for, through a table they all share
// (a SharedArrayBuffer made here, given in cardFor's spec), or to all of
// the network's when it is a broadcast or for no MAC learnt. The router
// is a port on each NAT network too, on VM 0's thread, so its forwards and
// its INFO and NETINFO lines answer at once (hv.js). With no
// SharedArrayBuffer the networks are hubs, as before the switch: every
// frame to every card, each keeping its own MAC's. A card hears where it
// is to be, and the other machines' names and addresses, on the control
// channel (net.js hvCard): vm net moves a running machine at once, and vm
// network's changes reach its machines as they happen.
//
// The router's way out: a relay (net.js RelayPort, the libjs-wsnet work: a
// WebSocket to a websockproxy, its address leased by DHCP, the internet
// behind its NAT), where this libjs has one; else none, and the machines
// reach one another alone. A machine bridged (vm net NAME bridge, or lan)
// has a card of its own on the relay instead, from its next start: its own
// address by DHCP, as c4pc's bridged machines have the LAN's.

import * as net from './net.js';
import { Router, RIP, NNET } from './nat.js';

// a card's way to the router on nat (NetCard.route, net.js's C_ROUTE): gateway and DNS 10.4.0.254
export const ROUTE = { gw: RIP, dns: RIP, bits: 24, mtu: 1500 };
export const NET_NONE = 255;
export const newChannel = () => `c4hv-${Date.now().toString(36)}-${Math.floor(Math.random() * 1e9).toString(36)}`;
const NK_NAT = 1, NK_LAN = 2, HV_MAX = 8;
const ipstr = a => `${a >>> 24}.${(a >>> 16) & 255}.${(a >>> 8) & 255}.${a & 255}`;
// a network's name: a-z 0-9 - _, 15 at most, and none of vm net's words
const nameOk = s => /^[a-z0-9_-]{1,15}$/.test(s) && s !== 'none' && s !== 'bridge' && s !== 'control';

export class HvNet {
  // CHANNEL: the switch's; RELAY: the way out's URL (ws:, wss:), or none
  constructor(channel, relay = '', log = () => {}) {
    this.channel = channel;
    this.relay = relay;
    this.log = log;
    // the networks (net.c's nets[]): their frames and bytes, each once, as
    // they pass the router's port there (or it sends them)
    this.nets = new Array(NNET).fill(null);
    this.nets[0] = { kind: NK_NAT, name: 'nat', base: 0x0a040000, bits: 24, gw: RIP, outside: true, frames: 0, bytes: 0, port: null };
    this.nets[1] = { kind: NK_LAN, name: 'lan', frames: 0, bytes: 0, port: null };
    // the ports, a machine each (net.c's ports[]): its network, kept
    // across its restarts until it is deleted; bridged: its card is on the relay now
    this.ports = new Map([[0, { id: 0, name: 'control', seg: 0, bridged: false }]]);
    // the switch's table (net.js SwitchTable), or none: hubs
    this.sw = typeof SharedArrayBuffer !== 'undefined' ? new net.SwitchTable() : null;
    this.table = this.sw ? this.sw.sab : null;
    this.router = new Router((f, seg) => this.toNet(seg, f), null, new Uint8Array([0x02, 0xc4, 0, 0, 0, 1]));
    this.open(0);
    this.ctl = null;
    if (typeof BroadcastChannel !== 'undefined') {
      this.ctl = new BroadcastChannel(net.ctlChannel(channel));
      // a card come up: where it is to be, and who the machines are
      this.ctl.onmessage = e => {
        const m = e.data;
        if (m && m.op === 'hello') { this.tune(m.id | 0); this.sendPeers(); }
      };
    }
    this.outside = null;
    if (relay && net.RelayPort && net.Dhcp) {
      const mac = net.randomMac();
      const port = new net.RelayPort(relay, { log });
      this.router.mac = mac; this.router.port = port;
      const router = this.router;
      const card = {
        mac, port,
        setLease: (ip, bits, gw, dns, mtu) => router.setLease(ip, bits, gw, dns, mtu),
        clearLease: () => router.clearLease(),
      };
      const dhcp = new net.Dhcp(card, { log });
      port.onframe = f => { if (dhcp.take(f)) return; router.outside(f); };
      port.onopen = () => dhcp.linkUp();
      port.open();
      this.outside = { port, dhcp };
    } else if (relay) log('c4pc: hv: no relay in this libjs (net.js has no RelayPort): the machines reach one another alone\n');
  }

  // ---- the switch ----
  // the router's port on NAT network SEG: of the switch (its own channel
  // and the network's flood), or of a hub. A switch's frames are counted by
  // whoever sends them; a hub's here, as they pass
  open(seg) {
    const d = this.nets[seg];
    const port = this.sw ? new net.SwitchPort(this.channel, -1, seg, this.sw) : new net.ChannelPort(net.segChannel(this.channel, seg));
    port.onframe = f => {
      if (this.nets[seg] !== d) return;
      if (!this.sw) { d.frames++; d.bytes += f.length; }
      this.router.fromInside(f, seg);
    };
    d.port = port;
  }
  // a frame of the router's onto NAT network SEG: to the machine it is for
  toNet(seg, f) {
    const d = this.nets[seg];
    if (!d || !d.port) return;
    if (!this.sw) { d.frames++; d.bytes += f.length; }
    d.port.send(f);
  }
  // network SEG's frames and bytes: every frame on it once (the switch's),
  // or those through the router (a hub's)
  netCounts(seg) {
    const d = this.nets[seg];
    return this.sw ? this.sw.counts(seg) : [d.frames, d.bytes];
  }
  // machine ID has stopped (hv.js halted, a kill): its port's MACs
  // forgotten, so what is sent to them goes to all until it is back
  down(id) { if (this.sw) this.sw.clear(id); }
  // machine ID's address on NAT network SEG: its base + ID + 1
  addr(id, seg) { return (this.nets[seg].base + 1 + id) >>> 0; }
  port(id, name) {
    let p = this.ports.get(id);
    if (!p) { p = { id, name: name || '', seg: 0, bridged: false }; this.ports.set(id, p); }
    if (name) p.name = name;
    return p;
  }
  named(s) { return this.nets.findIndex(d => d && d.name === s); }
  // machine ID is called NAME now (vm rename, net.c net_rename): what the
  // others ping it by
  rename(id, name) {
    const p = this.ports.get(id);
    if (!p) return;
    p.name = name;
    this.tune(id);
    this.sendPeers();
  }
  // where machine ID's card is to be (net.js hvCard's tune), sent on the
  // control channel: its network, address and route, or no link
  tuneOf(p) {
    if (p.seg === NET_NONE) return { op: 'tune', id: p.id, seg: NET_NONE, link: false, ip: 0, route: null };
    return { op: 'tune', id: p.id, seg: p.seg, link: true, ip: this.addr(p.id, p.seg), route: this.router.route(p.seg) };
  }
  tune(id) {
    const p = this.ports.get(id);
    if (p && p.seg !== 1 && !p.bridged && this.ctl) this.ctl.postMessage(this.tuneOf(p));
  }
  // the machines on NAT networks, by name and address (C_RESOLVE: ping NAME)
  peers() {
    const L = [];
    for (const p of this.ports.values()) if (p.seg !== 1 && p.seg !== NET_NONE) L.push([p.id, p.name, this.addr(p.id, p.seg)]);
    return L;
  }
  sendPeers() { if (this.ctl) this.ctl.postMessage({ op: 'peers', list: this.peers() }); }

  // what machine ID's card is to be at its start: on its network (route:
  // the router there), on none, or bridged onto the relay
  cardFor(id, name) {
    const p = this.port(id, name);
    p.bridged = p.seg === 1 && !!this.relay;
    this.sendPeers();
    if (p.bridged) return { relay: this.relay };
    const t = this.tuneOf(p);
    return { channel: this.channel, id, hv: true, name, seg: t.seg, link: t.link, ip: t.ip, route: t.route, peers: this.peers(), table: this.table };
  }
  // machine ID deleted (net.c net_forget): a new machine with its id starts on nat
  forget(id) {
    if (id) this.down(id);
    if (id && this.ports.delete(id)) this.sendPeers();
  }

  // ---- the networks (vm network: C_NETDEF, C_NETDEL, C_NETINFO) ----
  // NAT network IDX (0 nat, 2-7; NET_NONE a new one, or the one already
  // called NAME) as NAME, BASE/BITS (16 to 28: the router and 8 machines
  // fit), OUTSIDE on or off (host-only). Its machines see a change at once.
  // Its index; -1 a bad name or subnet, -2 no room, -3 overlapping another
  // (net.c net_def)
  netdef(idx, name, base, bits, outside) {
    if (bits < 16 || bits > 28) return -1;
    base >>>= 0;
    const mask = (0xffffffff << (32 - bits)) >>> 0, gw = (((base | ~mask) >>> 0) - 1) >>> 0;
    if ((base & ~mask) !== 0) return -1;
    if (idx === NET_NONE && name) idx = this.named(name);
    if (idx < 0 || idx === NET_NONE) {
      if (!name || !nameOk(name)) return -1;
      for (idx = 2; idx < NNET && this.nets[idx]; idx++) ;
      if (idx === NNET) return -2;
    } else if (idx >= NNET || !this.nets[idx] || this.nets[idx].kind !== NK_NAT) return -1;
    // nat keeps its name; another's may change, to one no other has
    if (name && name !== (this.nets[idx] ? this.nets[idx].name : '')) {
      const o = this.named(name);
      if (idx < 2 || !nameOk(name) || (o >= 0 && o !== idx)) return -1;
    }
    for (let k = 0; k < NNET; k++) {
      const d = this.nets[k];
      if (k === idx || !d || d.kind !== NK_NAT) continue;
      const m = (0xffffffff << (32 - Math.min(bits, d.bits))) >>> 0;
      if (((base ^ d.base) & m) === 0) return -3;
    }
    let d = this.nets[idx];
    const moved = !d || d.base !== base || d.bits !== bits;
    if (!d) d = this.nets[idx] = { kind: NK_NAT, name: '', base: 0, bits: 0, gw: 0, outside: false, frames: 0, bytes: 0, port: null };
    if (name && idx >= 2) d.name = name.slice(0, 15);
    Object.assign(d, { base, bits, gw, outside: !!outside });
    this.router.net(idx, true, base, bits, gw, outside);
    if (!d.port) this.open(idx);
    for (const p of this.ports.values()) if (p.seg === idx) this.tune(p.id);   // the route, at least
    if (moved) this.sendPeers();
    return idx;
  }
  // network IDX (2-7) gone: 0; -1 no such one, -2 a machine is on it (net.c net_undef)
  netdel(idx) {
    if (idx < 2 || idx >= NNET || !this.nets[idx]) return -1;
    for (const p of this.ports.values()) if (p.seg === idx) return -2;
    const d = this.nets[idx];
    this.nets[idx] = null;
    if (d.port) d.port.close();
    this.router.net(idx, false, 0, 0, 0, 0);
    return 0;
  }
  // every network and every port, a line each (net.c net_info_all):
  //   network I NAME nat BASE/BITS gw G outside|hostonly frames F bytes B rout O rin I hostonly H other X
  //   network 1 lan bridge card yes|no frames F bytes B
  //   port ID NAME net I|none ip A up|down rx R tx T rxbytes RB txbytes TB drops D
  // counts at 32 bits (they wrap). STAT(id): { up, c: [rx, tx, rxb, txb, drops], ip } (hv.js)
  infoAll(stat) {
    const u = v => Math.round(v) >>> 0;
    let s = '';
    this.nets.forEach((d, j) => {
      if (!d) return;
      s += `network ${j} ${d.name}`;
      if (d.kind === NK_LAN) s += ` bridge card ${this.relay ? 'yes' : 'no'}`;
      else s += ` nat ${ipstr(d.base)}/${d.bits} gw ${ipstr(d.gw)} ${d.outside ? 'outside' : 'hostonly'}`;
      const fb = d.kind === NK_NAT ? this.netCounts(j) : [d.frames, d.bytes];
      s += ` frames ${u(fb[0])} bytes ${u(fb[1])}`;
      if (d.kind === NK_NAT) {
        const c = this.router.netCounts(j);
        s += ` rout ${u(c[0])} rin ${u(c[1])} hostonly ${u(c[2])} other ${u(c[3])}`;
      }
      s += '\n';
    });
    for (const p of this.ports.values()) {
      const t = stat(p.id) || { up: false, c: [0, 0, 0, 0, 0], ip: 0 };
      const ip = p.seg === NET_NONE ? 0 : p.seg === 1 ? (p.bridged ? t.ip >>> 0 : 0) : this.addr(p.id, p.seg);
      s += `port ${p.id} ${p.name || '-'} net ${p.seg === NET_NONE ? 'none' : p.seg} ip ${ipstr(ip)} ${t.up ? 'up' : 'down'}` +
        ` rx ${u(t.c[0])} tx ${u(t.c[1])} rxbytes ${u(t.c[2])} txbytes ${u(t.c[3])} drops ${u(t.c[4])}\n`;
    }
    return s;
  }

  // hv.js's C_FORWARD, C_NETMODE, C_NETDEF, C_NETDEL, C_NETINFO (A: the
  // window's arguments; HV: the hypervisor, its output and VM 0's memory)
  command(c, a, hv) {
    if (c === 23) {                       // FORWARD: A0 proto (+256 away), A1 the outside port, A2 machine, A3 its port
      const del = (a[0] >> 8) & 1, proto = a[0] & 255;
      if (a[2] < 0 || a[2] >= HV_MAX) return -1;
      // the machine's address on its network (a NAT one, not host-only)
      const p = this.ports.get(a[2]);
      const seg = p && !del ? p.seg : 0;
      const ip = seg === NET_NONE || seg === 1 ? 0 : this.addr(a[2], seg);
      const r = seg === NET_NONE || seg === 1 ? -1 : this.router.forward(proto, a[1], ip, a[3], del, seg);
      if (!r) hv.out(`c4pc: hv: ${del ? 'no forward of ' : 'forward '}${proto === 6 ? 'tcp' : 'udp'} ${a[1]}${del ? '' : ` to vm${a[2]}:${a[3]}`}\n`);
      return r;
    }
    if (c === 24) {                       // NETMODE: A0's byte 0 the machine, byte 1 the network (0 nat, 1 lan, 2-7, 255 none)
      const id = a[0] & 255, seg = (a[0] >> 8) & 255;
      if (id >= HV_MAX || (id && hv.vms && hv.vms[id] && !hv.vms[id].state)) return -1;
      if (seg !== NET_NONE && (seg >= NNET || !this.nets[seg])) return -1;
      if (seg === 1 && !this.relay) return -1;   // no LAN here but the relay
      if (seg === 1 && a[1]) return -1;          // a given address: the relay leases them
      const p = this.port(id, id ? (hv.vms && hv.vms[id] && hv.vms[id].name) || '' : 'control');
      const was = p.bridged;
      p.seg = seg;
      if (seg === 1) {
        hv.out(`c4pc: hv: vm${id} bridged onto the relay, its address by DHCP, from its next start\n`);
        return 0;
      }
      this.tune(id);
      this.sendPeers();
      hv.out(`c4pc: hv: vm${id}${seg === NET_NONE ? ' unplugged (no network)' : seg ? ` on network ${seg}` : ' inside, behind the router (NAT)'}` +
        `${was ? ', from its next start' : ''}\n`);
      return 0;
    }
    if (c === 26) {                       // NETDEF: A0 byte 0 the network (255 new or named), 1 prefix bits, 2 the way out; A1 base; A2 the name
      const nm = a[2] ? hv.rdStr(a[2], 15) : '';
      const bits = (a[0] >> 8) & 255, outside = (a[0] >> 16) & 1;
      const r = this.netdef(a[0] & 255, nm, a[1] >>> 0, bits, outside);
      if (r >= 0) hv.out(`c4pc: hv: network ${r} ${nm || 'nat'} ${ipstr(a[1] >>> 0)}/${bits}${outside ? ', its way out on' : ', host-only'}\n`);
      return r;
    }
    if (c === 27) {                       // NETDEL: network A0
      const r = this.netdel(a[0]);
      if (!r) hv.out(`c4pc: hv: network ${a[0]} deleted\n`);
      return r;
    }
    if (c === 28) {                       // NETINFO: the lines at A0 in VM 0's memory, A1 bytes at most
      if (a[1] <= 0) return -1;
      const text = this.infoAll(id => hv.portStat ? hv.portStat(id) : null);
      return text ? hv.wrText(a[0], text, a[1]) : -1;
    }
    return -1;
  }
  // INFO's port lines (net.c net_port_info): none for a machine with no port yet
  portInfo(id) {
    const p = this.ports.get(id);
    if (!p) return '';
    let mode;
    if (p.seg === NET_NONE) mode = 'none';
    else if (p.seg === 1) mode = 'bridge waiting';
    // the network's name only when it is not nat: "nat 10.4.0.3" as before
    else mode = `nat ${ipstr(this.addr(id, p.seg))}${p.seg ? ` net ${this.nets[p.seg].name}` : ''}`;
    // its MAC: the one it was given, or the one it chose (learnt: Linux's own)
    let m = net.hvMac(id);
    const L = this.sw && p.seg !== 1 ? this.sw.macs(id) : [];
    if (L.length && !L.some(x => x.every((v, k) => v === m[k]))) m = L[0];
    const mac = [...m].map(v => v.toString(16).padStart(2, '0')).join(':');
    return `netmode ${mode}\nnetmac ${mac}`;
  }
  routerInfo() { return this.router.info(); }
  close() {
    this.router.close();
    for (const d of this.nets) if (d && d.port) d.port.close();
    if (this.ctl) this.ctl.close();
    if (this.outside) { this.outside.dhcp.stop(); this.outside.port.close(); }
  }
}
