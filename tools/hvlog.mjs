// hvlog.mjs -- a Hyper-V c4pc's COM1 kept in files, for the hypervisor's
// trace (docs/c4pc-hypervisor.md "The trace"; c4pc --hv-trace 2): Hyper-V
// gives the VM's COM1 to a named pipe (Set-VMComPort NAME 1 -Path
// \\.\pipe\c4-con, with the VM off), and this reads it, every byte, into
// DIR/com1-YYYYMMDD.log, each line with this host's time first. Nothing is
// ever written to the pipe: what is typed at VM 0 stays the console's. When
// the pipe goes (the VM off or restarting), it tries again every 5 s, so a
// PC that stopped leaves its last lines -- the trace, a fatal stop's dump --
// in the file.
//   node hvlog.mjs [PIPE] [DIR]     (\\.\pipe\c4-con, E:\C4PC\logs)
import net from 'node:net';
import fs from 'node:fs';
import path from 'node:path';
const PIPE = process.argv[2] || '\\\\.\\pipe\\c4-con', DIR = process.argv[3] || 'E:\\C4PC\\logs';
fs.mkdirSync(DIR, { recursive: true });
const pad = (n, w = 2) => String(n).padStart(w, '0');
const stamp = (d) => `${d.getFullYear()}-${pad(d.getMonth() + 1)}-${pad(d.getDate())} ${pad(d.getHours())}:${pad(d.getMinutes())}:${pad(d.getSeconds())}.${pad(d.getMilliseconds(), 3)}`;
const file = (d) => path.join(DIR, `com1-${d.getFullYear()}${pad(d.getMonth() + 1)}${pad(d.getDate())}.log`);
let bol = true;                         // the file is at a line's start
// TEXT into today's file, this host's time at each line's start
function write(text) {
  const d = new Date(), ts = stamp(d) + ' ';
  let out = '';
  for (const c of text) {
    if (bol) { out += ts; bol = false; }
    out += c;
    if (c === '\n') bol = true;
  }
  if (out) fs.appendFileSync(file(d), out);
}
function said(s) { if (!bol) write('\n'); write(`-- hvlog: ${s}\n`); }
let joined = false;
function connect() {
  const p = net.connect(PIPE);
  p.on('connect', () => { joined = true; said(`${PIPE} joined`); });
  p.on('data', (b) => write(b.toString('latin1').replace(/\r/g, '')));
  p.on('error', () => {});
  p.on('close', () => { if (joined) said(`${PIPE} gone: trying again every 5 s`); joined = false; setTimeout(connect, 5000); });
}
said(`started: ${PIPE} into ${DIR}`);
connect();
