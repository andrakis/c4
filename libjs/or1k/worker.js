// worker.js - an OpenRISC 1000 machine: jor1k's worker (jor1k/js/worker),
// the whole machine -- CPU, RAM, devices, the 9p filesystem -- in this
// Worker, as jor1k runs it. The page (../or1k.js) speaks jor1k's own
// protocol to it: postMessage({ command, data }) both ways.
//
//   new Worker(new URL('./or1k/worker.js', import.meta.url), { type: 'module' })
//
// jor1k's messagehandler sets the Worker's onmessage itself, and says
// WorkerReady when it can take commands.

import { loadCjs } from './cjs.js';

try {
  await loadCjs(new URL('./jor1k/js/worker/worker.js', import.meta.url).href);
} catch (e) {
  postMessage({ command: 'Debug', data: `or1k: the worker did not load: ${e.message}` });
  postMessage({ command: 'Abort', data: {} });
}
