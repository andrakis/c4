// test-bare-signal.mjs PROG.c4r C4DOS.c4r -- signal() and raise() in the
// bare libc (src/c4ix/libc/bare.c), on the bare machine and under C4DOS.
//
// PROG is src/c4ix/libc/tests/sigtest.c linked with the bare libc. The
// signals are sent as the page sends Ctrl+C (keys.js) and cli.js SIGTERM:
// vm.pendingSignal, taken by the machine between two instructions. A
// handler must run while the program spins with no libc call to wait in,
// and while it waits for a line; SIG_IGN must drop it; a handler that
// exits must end the program -- under C4DOS back to A>, with DOS's own
// Ctrl+C handling (none) put back, and that of a program that returns
// from main with a handler set.
import { readFileSync } from 'node:fs';
import { createMachine, boot } from '../boot.js';
import { STOP } from '../c4m.js';

const [progPath, dosPath] = process.argv.slice(2);
const T = 'test-bare-signal';
let fail = 0;
const check = (cond, what, extra = '') => {
  console.log(`${T}: ${what} ${cond ? 'OK' : 'FAILED'}${!cond && extra ? '\n  ' + String(extra).slice(-1500) : ''}`);
  if (!cond) fail = 1;
  return cond;
};
const prog = new Uint8Array(readFileSync(progPath));

// a machine with PROG on its drive (and C4DOS's listing of it), booting IMAGE
function machine(image, argv) {
  const files = new Map();
  files.set('sigtest.c4r', prog);
  files.set('c4dos.dir', new TextEncoder().encode('sigtest.c4r\n'));
  const out = [];
  const vm = createMachine({ arenaMb: 64, mhz: 100, drives: [{ files, writable: false, sink: null }], onByte: b => out.push(b) });
  boot(vm, image, argv);
  const m = { vm, halted: false };
  m.text = () => Buffer.from(out).toString('latin1');
  m.run = (n = 1) => { for (let i = 0; i < n && !m.halted; i++) if (vm.run(2e6) === STOP.HALT) m.halted = true; };
  m.until = (cond, budget = 3000) => {
    for (let i = 0; i < budget && !m.halted; i++) { if (cond()) return true; m.run(); }
    return cond();
  };
  m.has = (s, from = 0) => m.text().slice(from).includes(s);
  m.wait = (s, from = 0) => m.until(() => m.has(s, from));
  m.signal = sig => { vm.pendingSignal = sig; m.run(5); };
  m.type = s => vm.dev.pushInput(s);
  return m;
}

// sigtest's whole run, from FROM in M's output; WHERE names the system
function whole(m, where, from) {
  check(m.wait('raised: 2', from) && m.has('handler 2\nraised: 2', from), `${where}: raise runs the handler before it returns`, m.text().slice(from));
  check(m.wait('spinning\n', from), `${where}: the program spins`, m.text().slice(from));
  m.run(10);
  m.signal(2);
  check(m.wait('caught 2 while spinning', from), `${where}: Ctrl+C reaches the handler in a loop with no libc call`, m.text().slice(from));
  check(m.wait('reading\n', from), `${where}: the program reads a line`, m.text().slice(from));
  m.run(10);
  m.signal(2);
  check(m.wait('handler 2\n', m.text().indexOf('reading\n', from)), `${where}: Ctrl+C reaches the handler while it waits for the console`, m.text().slice(from));
  m.type('hello\n');
  check(m.wait('caught 2 while reading', from) && m.has('read hello\n', from), `${where}: and the read goes on, and gets the line`, m.text().slice(from));
  check(m.wait('after the handler: 15', from) && m.has('handler 2 raises 15\nraised in a handler\nafter the handler: 15', from),
    `${where}: a signal raised in a handler runs after it`, m.text().slice(from));
  check(m.wait('ignoring\n', from), `${where}: SIG_IGN`, m.text().slice(from));
  m.run(10);
  m.signal(2);
  m.run(20);
  check(!m.has('SIGINT ignored', from), `${where}: Ctrl+C is ignored`, m.text().slice(from));
  m.signal(15);
  check(m.wait('SIGINT ignored, then 15', from), `${where}: and SIGTERM still reaches its handler`, m.text().slice(from));
  check(m.wait('quit on Ctrl+C\n', from), `${where}: a handler that exits`, m.text().slice(from));
  m.run(10);
  m.signal(2);
  check(m.wait('quitting on 2', from), `${where}: Ctrl+C runs it`, m.text().slice(from));
}

// ---- the bare machine
{
  const m = machine(prog, ['sigtest.c4r']);
  whole(m, 'bare machine', 0);
  m.until(() => false, 50);
  check(m.halted && m.vm.dev.status === 3, 'bare machine: exit(3) in the handler stops the machine with 3', `status ${m.vm.dev.status}`);
  check(!m.vm.signalHandlers.get(2), 'bare machine: and the machine\'s SIGINT handler is none again');
}
{
  const m = machine(prog, ['sigtest.c4r', 'dfl']);
  m.until(() => false, 300);
  check(m.halted && m.vm.dev.status === 130 && m.has('raising with SIG_DFL') && !m.has('not ended'),
    'bare machine: raise with SIG_DFL ends the program (130)', `status ${m.vm.dev.status}\n${m.text()}`);
}

// ---- C4DOS
{
  const m = machine(new Uint8Array(readFileSync(dosPath)), ['c4dos32.c4r']);
  const prompts = () => (m.text().match(/A:\\[^>\n]*>/g) || []).length;
  const backAt = p => m.until(() => prompts() > p);
  check(backAt(0), 'C4DOS boots', m.text());
  let p = prompts(), at = m.text().length;
  m.type('sigtest\n');
  whole(m, 'C4DOS', at);
  check(backAt(p) && !m.halted, 'C4DOS: exit(3) in the handler goes back to A>', m.text().slice(at));
  check(!m.vm.signalHandlers.get(2), "C4DOS: and the machine's SIGINT handler is DOS's again (none)");
  // the handler ran after the trap's TLEV, not inside the trap: DOS's exit
  // (which leaves by setting bp) left no trap holding the interrupts
  check(m.vm.irqHold === 0, 'C4DOS: and no trap is left holding the interrupts', `irqHold ${m.vm.irqHold}`);
  p = prompts(); at = m.text().length;
  m.type('sigtest dfl\n');
  check(backAt(p) && m.has('raising with SIG_DFL', at) && !m.has('not ended', at),
    'C4DOS: raise with SIG_DFL ends the program, back to A>', m.text().slice(at));
  p = prompts(); at = m.text().length;
  m.type('sigtest ret\n');
  check(backAt(p) && m.has('returning with a handler', at) && !m.vm.signalHandlers.get(2),
    "C4DOS: a program that returns from main with a handler set gives DOS's back", m.text().slice(at));
  m.signal(2);
  p = prompts(); at = m.text().length;
  m.type('ver\n');
  check(backAt(p) && !m.halted && /C4DOS/i.test(m.text().slice(at)), 'C4DOS: Ctrl+C at A> afterwards, and DOS goes on', m.text().slice(at));
}

console.log(`${T}: ${fail ? 'FAILED' : 'OK'}`);
process.exit(fail);
