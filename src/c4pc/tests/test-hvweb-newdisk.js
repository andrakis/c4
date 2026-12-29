// test-hvweb-newdisk.js -- hvweb's New disk image (admin.js HVNEWDISK; docs/
// c4pc-hvweb.md) under node, no browser: the vm mkdisk and /api/set it asks
// for, played here. The first diskN.img vm takes (disk1 there already: disk2),
// --sparse only when asked, the size checked first, an error said, the vm.cfg
// line set to the image made. Prints "  ok    ..." and "  FAIL  ..." lines;
// exit 1 on a failure.
'use strict';
const path = require('path');
const A = require(path.join(__dirname, '../../c4ix/user/hvweb/admin.js'));
let fail = 0;
const ok = (c, m) => { console.log((c ? '  ok    ' : '  FAIL  ') + m); if (!c) fail = 1; };

// a played vm: files there already, and what it was asked
function played(there, refuse) {
  const asked = [], set = [];
  const vm = (args) => {
    asked.push(args.join(' '));
    if (refuse) return Promise.resolve({ status: 1, output: 'vm: ' + args[1] + ': 4096 MB is longer than a file on VM 0\'s disk can be\n' });
    if (there.includes(args[1])) return Promise.resolve({ status: 1, output: 'vm: ' + args[1] + ' is there already: vm mkdisk does not write over a file\n' });
    there.push(args[1]);
    return Promise.resolve({ status: 0, output: 'vm: ' + args[1] + ': ' + args[2] + ' MB' + (args[3] ? ', sparse' : '') + '\n' });
  };
  const setf = (k, v) => { set.push(k + ' ' + v); return Promise.resolve({ status: 0, output: 'web: ' + k + ' ' + v + ', from its next start\n' }); };
  return { vm, setf, asked, set };
}

(async () => {
  let p = played(['/vm/web/disk0.img']);
  let r = await A.newDisk('web', '2048', true, p.vm, p.setf);
  ok(r === '/vm/web/disk1.img', `the first diskN.img not there: ${r}`);
  ok(p.asked.length === 1 && p.asked[0] === 'mkdisk /vm/web/disk1.img 2048 --sparse', `vm mkdisk with --sparse when asked (${p.asked})`);
  ok(p.set.length === 1 && p.set[0] === 'disk /vm/web/disk1.img', `vm.cfg's disk set to it (${p.set})`);

  p = played(['/vm/db/disk1.img', '/vm/db/disk2.img']);
  r = await A.newDisk('db', 512, false, p.vm, p.setf);
  ok(r === '/vm/db/disk3.img' && p.asked.length === 3, `disk1 and disk2 there already: disk3 (${p.asked.join('; ')})`);
  ok(!p.asked[2].includes('--sparse'), `whole when not asked for sparse (${p.asked[2]})`);

  p = played([], true);
  let err = '';
  try { await A.newDisk('web', 4096, true, p.vm, p.setf); } catch (e) { err = e.message; }
  ok(/longer than a file/.test(err) && p.set.length === 0, `vm's refusal said, and nothing set (${err})`);

  p = played([]);
  err = '';
  try { await A.newDisk('web', 'big', true, p.vm, p.setf); } catch (e) { err = e.message; }
  ok(/size in MB/.test(err) && p.asked.length === 0, `a size that is not a number: said, vm not asked (${err})`);
  err = '';
  try { await A.newDisk('web', '0', true, p.vm, p.setf); } catch (e) { err = e.message; }
  ok(/size in MB/.test(err) && p.asked.length === 0, `0 MB: said, vm not asked`);

  console.log(fail ? 'test-hvweb-newdisk: FAILED' : 'test-hvweb-newdisk: passed');
  process.exit(fail);
})();
