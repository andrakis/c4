// diskworker.js - the PC disk's server (pcdisk.js): the one thread that
// has its files, answering every machine's channel. A Worker on the page
// (the store in the origin's private file system, OPFS), a worker_thread
// under cli.js --hv-disk (a directory). Its first message, or node's
// workerData: { sab, dir, mb, node }; it says { type: 'ready', sectors,
// usage } or { type: 'error', message }, then serves until it is ended,
// saying { type: 'full', usage } when the storage refuses a write.

import { serve, opfsStore, nodeStore, ChunkStore } from './pcdisk.js';

// a store in memory: where the browser has no OPFS (a private window), for
// this visit alone
function memFile() {
  let b = new Uint8Array(0);
  return {
    read(u8, at) { u8.fill(0); if (at < b.length) u8.set(b.subarray(at, Math.min(b.length, at + u8.length))); },
    write(u8, at) {
      if (at + u8.length > b.length) { const n = new Uint8Array(Math.max(at + u8.length, b.length * 2)); n.set(b); b = n; }
      b.set(u8, at);
    },
    size() { return b.length; }, truncate(n) { b = b.slice(0, n); }, flush() {},
  };
}

async function start(m, post) {
  let store, kind = 'opfs';
  try {
    if (m.node) { store = await nodeStore(m.dir, m.mb); kind = 'file'; }
    else store = await opfsStore(m.dir, m.mb);
  } catch (e) {
    if (m.node) { post({ type: 'error', message: e.message }); return; }
    store = new ChunkStore(memFile(), memFile(), m.mb * 2048);
    kind = `memory (${e && e.message || 'no OPFS'})`;
  }
  post({ type: 'ready', sectors: store.sectors, usage: store.usage(), kind });
  serve(m.sab, store, usage => post({ type: 'full', usage }));
}

if (typeof self !== 'undefined' && typeof self.postMessage === 'function' && typeof process === 'undefined') {
  self.onmessage = e => start(e.data, m => self.postMessage(m));
} else {
  const { parentPort, workerData } = await import('node:worker_threads');
  if (workerData) start({ ...workerData, node: true }, m => parentPort.postMessage(m));
}
