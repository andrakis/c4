// nat.js - the hypervisor's router in libjs (src/c4pc/nat.c, the same,
// docs/c4pc-network.md N4): between the machines' switch and the way out,
// a home router under every machine.
//
// Inside it is a port on the switch: 10.4.0.254, MAC 52:54:00:c4:00:fe,
// the machines' gateway and DNS server. It answers ARP for that address
// and pings to it; a datagram to its MAC for anywhere off 10.4.0.0/24
// goes out with its source the outside address and a port of the
// router's (NAT: TCP, UDP, ICMP echo); DNS to 10.4.0.254:53 goes on to
// the outside's DNS server. What comes back for a port it gave out goes
// to the machine it belongs to; a forward (C_FORWARD) lets in what comes
// to one of its ports from outside.
//
// Outside it is one station with a MAC of its own on a port ({ send(f),
// onframe }): in the browser a relay (net.js RelayPort, a WebSocket to a
// websockproxy, which leases it an address by DHCP and NATs again behind
// it), under node whatever the host gives. Its lease is setLease(ip,
// bits, gw, dns, mtu), or none (clearLease).
//
// Every NAT network of the switch's (docs/c4pc-network.md, "Networks";
// hvnet.js) has the router as its gateway, at the subnet's last host
// (10.4.0.254 on nat, network 0), MAC 52:54:00:c4:SEG:fe: rn[SEG]
// (net()). A host-only one (its way out off) gets ARP and ping from it and
// nothing more: no NAT, no DNS, no forward into it. The networks do not
// reach each other through it (counted, "other").
//
// A machine's MAC inside is the one the switch gives it (52:54:00:c4:00:ID
// at base + ID + 1, as nat.c has it), or the one it was seen to send from
// there (an ARP or IPv4 frame from its address): a Linux guest may choose
// its own. Up to NMAC a network, forgotten with its addresses.
//
// Left out, as nat.c: fragments, IP options, ICMP errors from outside,
// IPv6. A SYN's MSS is cut to the outside MTU - 40, both ways.

const FMAX = 1536, NFLOW = 1024, NFWD = 32, NARP = 8, NMAC = 16, PLO = 40000, PHI = 60000;
const P_TCP = 6, P_UDP = 17, P_ICMP = 1;
export const RIP = 0x0a0400fe;            // 10.4.0.254
export const NNET = 8;                    // the switch's networks: 0 nat, 1 lan, 2-7 the user's
export const ROUTER_MAC = Uint8Array.from([0x52, 0x54, 0x00, 0xc4, 0x00, 0xfe]);

const g16 = (p, k) => p[k] << 8 | p[k + 1];
const g32 = (p, k) => ((p[k] << 24) | (p[k + 1] << 16) | (p[k + 2] << 8) | p[k + 3]) >>> 0;
const p16 = (p, k, v) => { p[k] = (v >> 8) & 255; p[k + 1] = v & 255; };
const p32 = (p, k, v) => { p[k] = (v >>> 24) & 255; p[k + 1] = (v >>> 16) & 255; p[k + 2] = (v >>> 8) & 255; p[k + 3] = v & 255; };
const fold = s => { while (s >>> 16) s = (s & 0xffff) + (s >>> 16); return s; };
// the checksum at P[K], a 16-bit word of what it covers changed from OLD to NEW (RFC 1624)
const adj = (p, k, old, nw) => p16(p, k, ~fold((~g16(p, k) & 0xffff) + (~old & 0xffff) + (nw & 0xffff)) & 0xffff);
const adj32 = (p, k, old, nw) => { adj(p, k, old >>> 16, nw >>> 16); adj(p, k, old & 0xffff, nw & 0xffff); };
const ipstr = a => `${a >>> 24}.${(a >>> 16) & 255}.${(a >>> 8) & 255}.${a & 255}`;
const rmac = seg => Uint8Array.from([0x52, 0x54, 0x00, 0xc4, seg & 255, 0xfe]);
const bits = m => { let n = 0; while (m & 0x80000000) { n++; m = (m << 1) >>> 0; } return n; };

export class Router {
  // INSIDE(frame, seg): a frame onto NAT network SEG of the switch;
  // OUTSIDE: the way out's port ({ send(frame), onframe }), its MAC MAC (6 bytes)
  constructor(inside, outside, mac) {
    this.inside = inside;
    // each NAT network's inside: its subnet, the router's address and MAC
    // there, its way out on or off; frames NATed out and in, dropped for
    // being host-only or for another network (nat.c's rn[])
    this.rn = [];
    for (let k = 0; k < NNET; k++) this.rn.push({ used: false, outside: false, bits: 0, base: 0, mask: 0, gw: 0, mac: rmac(k), out: 0, in: 0, hostonly: 0, other: 0, macs: new Map() });
    Object.assign(this.rn[0], { used: true, outside: true, bits: 24, base: 0x0a040000, mask: 0xffffff00, gw: RIP });
    this.port = outside; this.mac = Uint8Array.from(mac);
    this.oip = 0; this.omask = 0; this.ogw = 0; this.odns = 0; this.omtu = 1500; this.leaseS = 0;
    this.now = Date.now();
    this.arp = [];
    for (let k = 0; k < NARP; k++) this.arp.push({ ip: 0, known: false, mac: new Uint8Array(6), asked: 0, held: null });
    this.arpNext = 0;
    this.fl = [];                         // the flows
    this.busy = [new Set(), new Set(), new Set()];
    this.pnext = [0, 0, 0];
    this.fw = [];                         // the forwards: { proto, oport, ip, port }
    this.c = { out: 0, in: 0, lease: 0, frag: 0, ttl: 0, noflow: 0, proto: 0, arp: 0, icmperr: 0, evict: 0 };
    if (outside) outside.onframe = f => this.outside(f);
    this.timer = setInterval(() => this.tick(Date.now()), 500);
    if (this.timer.unref) this.timer.unref();
  }
  close() { clearInterval(this.timer); if (this.port && this.port.close) this.port.close(); }

  // the lease: what DHCP gave the outside (net.js Dhcp), or none
  setLease(ip, nbits, gw, dns, mtu, secs = 0) {
    this.oip = ip >>> 0; this.omask = nbits > 0 && nbits < 32 ? (0xffffffff << (32 - nbits)) >>> 0 : 0xffffff00;
    this.ogw = gw >>> 0; this.odns = dns >>> 0; this.omtu = mtu || 1500; this.leaseS = secs;
    this.arpSend(1, this.oip, null);              // gratuitous: ours now
  }
  clearLease() { this.oip = 0; this.leaseS = 0; }

  cardOut(f) { if (this.port) this.port.send(f); }
  arpSend(op, tip, tmac) {
    const f = new Uint8Array(60);
    if (op === 1) f.fill(0xff, 0, 6); else f.set(tmac, 0);
    f.set(this.mac, 6); p16(f, 12, 0x0806);
    p16(f, 14, 1); p16(f, 16, 0x0800); f[18] = 6; f[19] = 4; p16(f, 20, op);
    f.set(this.mac, 22); p32(f, 28, this.oip);
    if (op === 2) f.set(tmac, 32);
    p32(f, 38, tip);
    this.cardOut(f);
  }
  // frame F (its Ethernet header to be filled in) to IP: now, or held while ARP asks
  outTo(ip, f) {
    const hop = ((ip ^ this.oip) & this.omask) ? this.ogw : ip;
    if (!hop) { this.c.noflow++; return; }
    f.set(this.mac, 6); p16(f, 12, 0x0800);
    for (const a of this.arp)
      if (a.ip === hop) {
        if (a.known) { f.set(a.mac, 0); this.c.out++; this.cardOut(f); return; }
        a.held = f; this.c.arp++;
        if (this.now - a.asked >= 1000) { a.asked = this.now; this.arpSend(1, hop, null); }
        return;
      }
    const a = this.arp[this.arpNext]; this.arpNext = (this.arpNext + 1) % NARP;
    a.ip = hop; a.known = false; a.asked = this.now; a.held = f;
    this.arpSend(1, hop, null);
  }
  arpLearn(ip, m) {
    for (const a of this.arp)
      if (a.ip === ip) {
        a.mac.set(m); a.known = true;
        if (a.held) { const h = a.held; a.held = null; h.set(m, 0); this.c.out++; this.cardOut(h); }
        return;
      }
  }

  // ---- the switch's side ----
  // to the machine of network SEG at the datagram's destination: the MAC it
  // was seen to send from, else 52:54:00:c4:ID>>8:ID, at base + ID + 1
  toInside(f, seg) {
    const r = this.rn[seg], dst = g32(f, 30), id = (dst - r.base - 1) >>> 0;
    f.set(r.macs.get(dst) || [0x52, 0x54, 0x00, 0xc4, (id >> 8) & 255, id & 255], 0);
    f.set(r.mac, 6); p16(f, 12, 0x0800);
    this.c.in++; r.in++;
    this.inside(f, seg);
  }

  // ---- NAT ----
  pidx(proto) { return proto === P_TCP ? 0 : proto === P_UDP ? 1 : 2; }
  portFree(e) { if (!e.fwd) this.busy[this.pidx(e.proto)].delete(e.out_port); }
  portNew(proto) {
    const p = this.pidx(proto), b = this.busy[p];
    for (let n = 0; n < PHI - PLO; n++) {
      const k = (this.pnext[p] + n) % (PHI - PLO);
      if (!b.has(PLO + k)) { b.add(PLO + k); this.pnext[p] = (k + 1) % (PHI - PLO); return PLO + k; }
    }
    return -1;
  }
  flowDrop(e) { this.portFree(e); const i = this.fl.indexOf(e); if (i >= 0) this.fl.splice(i, 1); }
  flowNew() {
    if (this.fl.length >= NFLOW) {
      let old = this.fl[0];
      for (const e of this.fl) if (e.last < old.last) old = e;
      this.c.evict++; this.flowDrop(old);
    }
    const e = { proto: 0, seg: 0, fwd: false, st: 0, in_port: 0, out_port: 0, rem_port: 0, in_ip: 0, rem_ip: 0, in_rem_ip: 0, last: this.now };
    this.fl.push(e);
    return e;
  }
  flowLife(e) {
    if (e.proto === P_UDP) return 60000;
    if (e.proto === P_ICMP) return 30000;
    return e.st === 1 ? 7200000 : e.st === 2 ? 120000 : e.st === 3 ? 10000 : 75000;
  }
  tcpNote(e, flags, inbound) {
    if (flags & 4) e.st = 3;
    else if (flags & 1) { if (e.st < 2) e.st = 2; }
    else if (inbound && e.st === 0) e.st = 1;
  }
  // a SYN's MSS option (TCP header at T) cut to the outside MTU - 40
  mssClamp(f, t, tlen) {
    const hl = (f[t + 12] >> 4) * 4, lim = this.omtu - 40;
    if (!(f[t + 13] & 2) || hl < 20 || hl > tlen) return;
    for (let k = 20; k + 1 < hl;) {
      const kind = f[t + k];
      if (kind === 0) break;
      if (kind === 1) { k++; continue; }
      const n = f[t + k + 1];
      if (n < 2 || k + n > hl) break;
      if (kind === 2 && n === 4) {
        const m = g16(f, t + k + 2);
        if (m > lim) { adj(f, t + 16, m, lim); p16(f, t + k + 2, lim); }
        return;
      }
      k += n;
    }
  }
  // the L4 header's offset, length and protocol; null none
  l4(f, len) {
    const ip = 14, proto = f[ip + 9], tot = g16(f, ip + 2);
    if (tot > len - 14 || tot < 20) return null;
    const tl = tot - 20;
    if (proto === P_TCP ? tl >= 20 : proto === P_UDP || proto === P_ICMP ? tl >= 8 : false) return { t: ip + 20, tl, proto };
    return null;
  }
  // a datagram from a machine of network SEG to anywhere off the switch: out, as ours
  natOut(f, seg) {
    const r = this.rn[seg];
    if (!r.outside) { r.hostonly++; return; }
    if (!this.oip) { this.c.lease++; return; }
    const x = this.l4(f, f.length);
    if (!x) { this.c.proto++; return; }
    const { t, tl, proto } = x, ip = 14;
    const src = g32(f, ip + 12), dst = g32(f, ip + 16);
    let rem = dst, sp, dp;
    if (proto === P_ICMP) { if (f[t] !== 8) { this.c.proto++; return; } sp = g16(f, t + 4); dp = 0; }
    else { sp = g16(f, t); dp = g16(f, t + 2); }
    if (dst === r.gw) {                                 // DNS, to the outside's server
      if (proto !== P_UDP || dp !== 53 || !this.odns) { this.c.proto++; return; }
      rem = this.odns;
    }
    let e = this.fl.find(c => c.seg === seg && c.proto === proto && c.in_ip === src && c.in_port === sp && c.rem_ip === rem && c.rem_port === dp && c.in_rem_ip === dst);
    if (!e) {
      if (proto === P_TCP && (f[t + 13] & 0x16) !== 2) { this.c.noflow++; return; }   // only a SYN begins one
      const op = this.portNew(proto);
      if (op < 0) { this.c.noflow++; return; }
      e = this.flowNew();
      Object.assign(e, { proto, seg, in_ip: src, in_port: sp, rem_ip: rem, rem_port: dp, in_rem_ip: dst, out_port: op });
    }
    e.last = this.now;
    r.out++;
    if (proto === P_TCP) this.tcpNote(e, f[t + 13], false);
    const ck = proto === P_TCP ? t + 16 : proto === P_UDP ? t + 6 : t + 2;
    const udp0 = proto === P_UDP && !g16(f, ck);
    const w8 = g16(f, ip + 8);
    f[ip + 8]--;
    adj(f, ip + 10, w8, g16(f, ip + 8));
    adj32(f, ip + 10, src, this.oip); p32(f, ip + 12, this.oip);
    if (rem !== dst) { adj32(f, ip + 10, dst, rem); p32(f, ip + 16, rem); }
    if (proto === P_ICMP) { adj(f, ck, sp, e.out_port); p16(f, t + 4, e.out_port); }
    else {
      if (!udp0) {
        adj32(f, ck, src, this.oip);
        if (rem !== dst) adj32(f, ck, dst, rem);
        adj(f, ck, sp, e.out_port);
        if (proto === P_UDP && !g16(f, ck)) p16(f, ck, 0xffff);
      }
      p16(f, t, e.out_port);
      if (proto === P_TCP) this.mssClamp(f, t, tl);
    }
    this.outTo(rem, f);
  }
  // a datagram from outside to our address: a flow's, a forward's, or none
  natIn(f) {
    const x = this.l4(f, f.length);
    if (!x) { this.c.proto++; return; }
    const { t, tl, proto } = x, ip = 14;
    const src = g32(f, ip + 12);
    let dp, sp;
    if (proto === P_ICMP) {
      if (f[t] !== 0) { if (f[t] === 3 || f[t] === 11) this.c.icmperr++; else this.c.proto++; return; }
      dp = g16(f, t + 4); sp = 0;
    } else { sp = g16(f, t); dp = g16(f, t + 2); }
    let e = this.fl.find(c => c.proto === proto && c.out_port === dp && c.rem_ip === src && c.rem_port === sp);
    if (!e && proto !== P_ICMP) {
      const w = this.fw.find(w => w.proto === proto && w.oport === dp);
      if (w && !(proto === P_TCP && (f[t + 13] & 0x16) !== 2)) {
        const r = this.rn[w.seg];
        if (!r.used || !r.outside) { r.hostonly++; return; }
        e = this.flowNew();
        Object.assign(e, { proto, seg: w.seg, fwd: true, in_ip: w.ip, in_port: w.port, rem_ip: src, rem_port: sp, in_rem_ip: src, out_port: dp });
      }
    }
    if (!e) { this.c.noflow++; return; }
    e.last = this.now;
    if (proto === P_TCP) this.tcpNote(e, f[t + 13], true);
    if (f[ip + 8] <= 1) { this.c.ttl++; return; }
    const ck = proto === P_TCP ? t + 16 : proto === P_UDP ? t + 6 : t + 2;
    const udp0 = proto === P_UDP && !g16(f, ck);
    const dst = g32(f, ip + 16), w8 = g16(f, ip + 8);
    f[ip + 8]--;
    adj(f, ip + 10, w8, g16(f, ip + 8));
    adj32(f, ip + 10, dst, e.in_ip); p32(f, ip + 16, e.in_ip);
    if (e.in_rem_ip !== src) { adj32(f, ip + 10, src, e.in_rem_ip); p32(f, ip + 12, e.in_rem_ip); }
    if (proto === P_ICMP) { adj(f, ck, dp, e.in_port); p16(f, t + 4, e.in_port); }
    else {
      if (!udp0) {
        adj32(f, ck, dst, e.in_ip);
        if (e.in_rem_ip !== src) adj32(f, ck, src, e.in_rem_ip);
        adj(f, ck, dp, e.in_port);
        if (proto === P_UDP && !g16(f, ck)) p16(f, ck, 0xffff);
      }
      p16(f, t + 2, e.in_port);
      if (proto === P_TCP) this.mssClamp(f, t, tl);
    }
    this.toInside(f, e.seg);
  }
  // an echo request answered back out of its way in: INSIDE, network SEG's
  // machine IP of network SEG sends from MAC M (a copy kept): the newest
  // NMAC, the one longest unseen going first
  macLearn(seg, ip, m) {
    const r = this.rn[seg];
    if (!ip || ((ip ^ r.base) & r.mask) !== 0 || ip === r.gw || (m[0] & 1)) return;
    const o = r.macs.get(ip);
    if (o && o.every((v, k) => v === m[k])) { r.macs.delete(ip); r.macs.set(ip, o); return; }
    r.macs.delete(ip);
    if (r.macs.size >= NMAC) r.macs.delete(r.macs.keys().next().value);
    r.macs.set(ip, Uint8Array.from(m));
  }
  echoReply(f, inside, seg = 0) {
    const x = this.l4(f, f.length);
    if (!x || x.proto !== P_ICMP || f[x.t] !== 8) { this.c.proto++; return; }
    const a = g32(f, 26), b = g32(f, 30);
    p32(f, 26, b); p32(f, 30, a);
    adj(f, x.t + 2, 0x0800, 0x0000); f[x.t] = 0;
    const m = f.slice(6, 12);
    f.set(m, 0); f.set(inside ? this.rn[seg].mac : this.mac, 6);
    if (inside) this.inside(f, seg); else this.cardOut(f);
  }

  // a frame from the way out
  outside(f0) {
    const len = f0.length;
    if (len < 14 || len > FMAX) return;
    const mine = f0.subarray(0, 6).every((v, k) => v === this.mac[k]);
    if (!mine && !(f0[0] & 1)) return;
    const b = Uint8Array.from(f0), type = g16(b, 12);
    if (type === 0x0806 && len >= 42 && g16(b, 14) === 1 && g16(b, 16) === 0x0800) {
      const op = g16(b, 20), sip = g32(b, 28), tip = g32(b, 38);
      if (sip) this.arpLearn(sip, b.subarray(22, 28));
      if (op === 1 && this.oip && tip === this.oip) this.arpSend(2, sip, b.slice(22, 28));
    } else if (type === 0x0800 && len >= 34 && (b[14] >> 4) === 4) {
      const hl = (b[14] & 15) * 4, tot = g16(b, 16), dst = g32(b, 30);
      if (hl !== 20 || tot > len - 14) this.c.proto++;
      else if (g16(b, 20) & 0x3fff) this.c.frag++;
      else if (!this.oip || dst !== this.oip) { /* not ours */ }
      else if (b[23] === P_ICMP && tot >= 28 && b[34] === 8) this.echoReply(b.subarray(0, 14 + tot), false);
      else this.natIn(b.subarray(0, 14 + tot));
    }
  }
  // is IP on another of the NAT networks than SEG
  otherNet(seg, ip) {
    return this.rn.some((r, k) => k !== seg && r.used && ((ip ^ r.base) & r.mask) === 0);
  }
  // a frame from a machine of NAT network SEG (0 nat): ARP for its gateway,
  // or to the router's MAC there
  fromInside(f0, seg = 0) {
    const len = f0.length, r0 = this.rn[seg];
    if (len < 14 || len > FMAX || !r0 || !r0.used) return;
    const b = Uint8Array.from(f0), type = g16(b, 12);
    if (type === 0x0806 && len >= 42 && g16(b, 16) === 0x0800) this.macLearn(seg, g32(b, 28), b.subarray(22, 28));
    else if (type === 0x0800 && len >= 34) this.macLearn(seg, g32(b, 26), b.subarray(6, 12));
    if (type === 0x0806 && len >= 42 && g16(b, 14) === 1 && g16(b, 16) === 0x0800) {
      if (g16(b, 20) === 1 && g32(b, 38) === r0.gw) {
        const r = new Uint8Array(60);
        r.set(b.subarray(22, 28), 0); r.set(r0.mac, 6); p16(r, 12, 0x0806);
        p16(r, 14, 1); p16(r, 16, 0x0800); r[18] = 6; r[19] = 4; p16(r, 20, 2);
        r.set(r0.mac, 22); p32(r, 28, r0.gw);
        r.set(b.subarray(22, 28), 32); r.set(b.subarray(28, 32), 38);
        this.inside(r, seg);
      }
    } else if (type === 0x0800 && len >= 34 && b.subarray(0, 6).every((v, k) => v === r0.mac[k])) {
      const hl = (b[14] & 15) * 4, tot = g16(b, 16), dst = g32(b, 30);
      if ((b[14] >> 4) !== 4 || hl !== 20 || tot > len - 14 || tot < 28) this.c.proto++;
      else if (g16(b, 20) & 0x3fff) this.c.frag++;
      else if (dst === r0.gw && b[23] === P_ICMP && b[34] === 8) this.echoReply(b.subarray(0, 14 + tot), true, seg);
      else if (((dst ^ r0.base) & r0.mask) === 0 && dst !== r0.gw) this.c.proto++;
      else if (this.otherNet(seg, dst)) r0.other++;
      else if (b[22] <= 1) this.c.ttl++;
      else this.natOut(b.subarray(0, 14 + tot), seg);
    }
  }

  // C_ROUTE of network SEG's machines: gateway, DNS (none when host-only),
  // prefix bits, MTU; null, no such network (nat.c router_route)
  route(seg) {
    const r = this.rn[seg];
    return r && r.used ? { gw: r.gw, dns: r.outside ? r.gw : 0, bits: r.bits, mtu: 1500 } : null;
  }
  // network SEG defined or changed (USED, BASE/BITS, the router at GW, its
  // way out OUTSIDE), or gone (nat.c router_net; hvnet.js's netdef). Its
  // flows go when its addresses or its way out do, its forwards when its
  // addresses do
  net(seg, used, base, nbits, gw, outside) {
    const r = this.rn[seg];
    if (!r) return;
    base >>>= 0;
    const moved = !used || !r.used || r.base !== base || r.bits !== nbits;
    if (moved || !outside) for (const e of this.fl.slice()) if (e.seg === seg) this.flowDrop(e);
    if (moved) { this.fw = this.fw.filter(w => w.seg !== seg); r.macs.clear(); }
    if (!used) { r.used = false; return; }
    if (moved) r.out = r.in = r.hostonly = r.other = 0;
    Object.assign(r, { used: true, outside: !!outside, bits: nbits, base, mask: (0xffffffff << (32 - nbits)) >>> 0, gw: gw >>> 0 });
  }
  // network SEG's counts: frames out, in; dropped host-only, for another network
  netCounts(seg) {
    const r = this.rn[seg];
    return r ? [r.out, r.in, r.hostonly, r.other] : [0, 0, 0, 0];
  }

  tick(ms) {
    this.now = ms;
    for (const a of this.arp)
      if (a.ip && !a.known && a.held && ms - a.asked >= 1000) {
        if (ms - a.asked > 5000) a.held = null;
        else { a.asked = ms; this.arpSend(1, a.ip, null); }
      }
    for (const e of this.fl.slice()) if (ms - e.last > this.flowLife(e)) this.flowDrop(e);
  }

  // C_FORWARD: PROTO port OPORT of the outside's address to IP:PORT of
  // network SEG (not host-only); DEL takes it away. 0, or -1
  forward(proto, oport, ip, port, del, seg = 0) {
    if ((proto !== P_TCP && proto !== P_UDP) || oport <= 0 || oport > 65535 || (oport >= PLO && oport < PHI)) return -1;
    const i = this.fw.findIndex(w => w.proto === proto && w.oport === oport);
    if (i >= 0) {
      if (!del) return -1;
      this.fw.splice(i, 1);
      for (const e of this.fl.slice()) if (e.fwd && e.proto === proto && e.out_port === oport) this.flowDrop(e);
      return 0;
    }
    const r = this.rn[seg];
    if (del || port <= 0 || port > 65535 || !r || !r.used || !r.outside || ((ip ^ r.base) & r.mask) !== 0 || this.fw.length >= NFWD) return -1;
    this.fw.push({ proto, seg, oport, ip: ip >>> 0, port });
    return 0;
  }

  // INFO's lines (hv.c's router_info): nic, nat, a forward each
  info() {
    const c = this.c;
    let s = this.oip ? `nic ${ipstr(this.oip)}/${bits(this.omask)} gw ${ipstr(this.ogw)} dns ${ipstr(this.odns)} mtu ${this.omtu}${this.leaseS ? ` lease ${this.leaseS}` : ''}\n`
      : 'nic waiting for DHCP\n';
    s += `nat flows ${this.fl.length} out ${c.out} in ${c.in} drops lease ${c.lease} frag ${c.frag} ttl ${c.ttl} noflow ${c.noflow} proto ${c.proto} arp ${c.arp} icmperr ${c.icmperr} evicted ${c.evict}\n`;
    for (const w of this.fw) s += `forward ${w.proto === P_TCP ? 'tcp' : 'udp'} ${w.oport} ${ipstr(w.ip)}:${w.port}\n`;
    return s;
  }
}
