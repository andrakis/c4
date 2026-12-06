// hvnet.js - the hypervisor's network in libjs (docs/c4pc-network.md;
// c4pc's net.c, nat.c, dhcp.c): its machines on one switch, VM 0 at
// 10.4.0.1 and guest N at 10.4.0.N+1, and the router at 10.4.0.254 (nat.js)
// their gateway and DNS server, with a way out.
//
// The switch is a BroadcastChannel (net.js ChannelPort) every machine's
// card is on -- each a thread of its own, VM 0's and each guest's -- a hub
// where each card keeps its own MAC's frames. The router is a port on it
// too, on VM 0's thread, so its forwards and its INFO lines answer at once
// (hv.js C_FORWARD, INFO). Its way out: a relay (net.js RelayPort, the
// libjs-wsnet work: a WebSocket to a websockproxy, its address leased by
// DHCP, the internet behind its NAT), where this libjs has one; else none,
// and the machines reach one another alone.
//
// A machine bridged (vm net NAME bridge, C_NETMODE) has a card of its own
// on the relay instead, from its next start: its own address by DHCP, as
// c4pc's bridged machines have the LAN's.

import * as net from './net.js';
import { Router, RIP } from './nat.js';

// a card's way to the router (NetCard.route, net.js's C_ROUTE): gateway and DNS 10.4.0.254
export const ROUTE = { gw: RIP, dns: RIP, bits: 24, mtu: 1500 };
export const newChannel = () => `c4hv-${Date.now().toString(36)}-${Math.floor(Math.random() * 1e9).toString(36)}`;

export class HvNet {
  // CHANNEL: the switch's; RELAY: the way out's URL (ws:, wss:), or none
  constructor(channel, relay = '', log = () => {}) {
    this.channel = channel;
    this.relay = relay;
    this.log = log;
    this.modes = new Map();               // id -> 'nat' | 'bridge'
    this.inside = new net.ChannelPort(channel);
    this.router = new Router(f => this.inside.send(f), null, new Uint8Array([0x02, 0xc4, 0, 0, 0, 1]));
    this.inside.onframe = f => this.router.fromInside(f);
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
  // what machine ID's card is to be at its start: on the switch (route:
  // the router), or bridged onto the relay
  cardFor(id, name) {
    if (this.modes.get(id) === 'bridge' && this.relay) return { relay: this.relay };
    return { channel: this.channel, id, hv: true, name, route: ROUTE };
  }
  // hv.js's C_FORWARD and C_NETMODE (A: the window's arguments)
  command(c, a, hv) {
    if (c === 23) {                       // FORWARD: A0 proto (+256 away), A1 the outside port, A2 machine, A3 its port
      const del = (a[0] >> 8) & 1, proto = a[0] & 255;
      if (a[2] < 0 || a[2] >= 8) return -1;
      const r = this.router.forward(proto, a[1], 0x0a040001 + a[2], a[3], del);
      if (!r) hv.out(`c4pc: hv: ${del ? 'no forward of ' : 'forward '}${proto === 6 ? 'tcp' : 'udp'} ${a[1]}${del ? '' : ` to vm${a[2]}:${a[3]}`}\n`);
      return r;
    }
    if (c === 24) {                       // NETMODE: A0's byte 0 the machine, byte 1 0 inside, 1 bridged
      const id = a[0] & 255, seg = (a[0] >> 8) & 255;
      if (id >= 8 || seg > 1) return -1;
      if (seg && !this.relay) return -1;   // no LAN here but the relay
      if (seg && a[1]) return -1;          // a given address: the relay leases them
      this.modes.set(id, seg ? 'bridge' : 'nat');
      hv.out(`c4pc: hv: vm${id}${seg ? ' bridged onto the relay, its address by DHCP' : ' inside, behind the router (NAT)'}, from its next start\n`);
      return 0;
    }
    return -1;
  }
  // INFO's port lines (net.c net_port_info)
  portInfo(id) {
    const mode = this.modes.get(id) === 'bridge' ? 'bridge waiting' : `nat 10.4.0.${id + 1}`;
    const mac = id ? `52:54:00:c4:00:${id.toString(16).padStart(2, '0')}` : '52:54:00:c4:00:00';
    return `netmode ${mode}\nnetmac ${mac}`;
  }
  routerInfo() { return this.router.info(); }
  close() { this.router.close(); this.inside.close(); if (this.outside) { this.outside.dhcp.stop(); this.outside.port.close(); } }
}
