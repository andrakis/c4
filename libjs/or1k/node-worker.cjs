// node-worker.cjs - jor1k's worker (jor1k/js/worker, the whole OpenRISC
// machine) under node, on a worker_threads thread, as the page runs it in a
// Worker (worker.js): its code as it is, given what a browser's Worker has
// that node's thread has not -- postMessage and onmessage as globals, and
// XMLHttpRequest, here a GET of a file: URL (the sysroot on disk).
//
//   new Worker(new URL('./node-worker.cjs', import.meta.url))
//
// The protocol is the page's (../or1k.js): { command, data } both ways.
// libjs/tests/test-or1k.mjs drives it.

'use strict';
const { parentPort } = require('node:worker_threads');
const fs = require('node:fs');
const { fileURLToPath } = require('node:url');

globalThis.onmessage = null;                     // jor1k's messagehandler sets it
globalThis.postMessage = m => parentPort.postMessage(m);
parentPort.on('message', data => { if (typeof globalThis.onmessage === 'function') globalThis.onmessage({ data }); });

// what jor1k asks of XMLHttpRequest: GET, async or not, an ArrayBuffer or text
class XMLHttpRequest {
  open(method, url, async) { this.url = String(url); this.async = async !== false; this.readyState = 1; }
  overrideMimeType() {}
  setRequestHeader() {}
  send() {
    const done = (err, buf) => {
      this.readyState = 4;
      if (err) this.status = 404;
      else {
        this.status = 200;
        if (this.responseType === 'arraybuffer') this.response = buf.buffer.slice(buf.byteOffset, buf.byteOffset + buf.byteLength);
        else this.response = this.responseText = buf.toString('utf8');
      }
      if (this.onreadystatechange) this.onreadystatechange();
      if (this.onload && !err) this.onload();
    };
    const path = this.url.startsWith('file:') ? fileURLToPath(this.url) : this.url;
    if (this.async) fs.readFile(path, done);
    else {
      let buf = null, err = null;
      try { buf = fs.readFileSync(path); } catch (e) { err = e; }
      done(err, buf);
    }
  }
}
globalThis.XMLHttpRequest = XMLHttpRequest;

require('./jor1k/js/worker/worker.js');
