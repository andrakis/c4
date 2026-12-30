// admin.js -- hvweb's admin pages (plan-hvweb W5, docs/c4pc-hvweb.md): the
// machines (vm's verbs through /api/vm, vm.cfg through /api/set) as the
// desktop's Machines window has them, the one chosen shown beside the list
// (view.js), networks and forwards, logs, and the PC's own numbers (/api/host)
'use strict';
// New disk image (a machine's detail): /vm/NAME/diskN.img, the first N that
// vm mkdisk takes (it will not write over a file that is there: disk0.img is
// vm create's), MB of it, sparse or whole; then its vm.cfg's disk line, from
// the machine's next start. VM(args) and SET(key, value) answer promises of
// {status, output}, as /api/vm and /api/set do. A promise of the path, or a
// rejection with what went wrong (src/c4pc/tests/test-hvweb-newdisk.js)
var HVNEWDISK = function (name, mb, sparse, vm, set) {
  function one(n) {
    var path = '/vm/' + name + '/disk' + n + '.img';
    return vm(['mkdisk', path, String(mb)].concat(sparse ? ['--sparse'] : [])).then(function (r) {
      if (r.status && /is there already/.test(r.output || '') && n < 9) return one(n + 1);
      if (r.status) throw new Error((r.output || 'vm mkdisk: no').trim());
      return set('disk', path).then(function (s) {
        if (s.status) throw new Error(path + ' made, but vm.cfg not set: ' + (s.output || '').trim());
        return path;
      });
    });
  }
  if (!/^[0-9]+$/.test(String(mb)) || +mb < 1) return Promise.reject(new Error('a size in MB, 1 or more'));
  return one(1);
};
if (typeof module !== 'undefined') module.exports = { newDisk: HVNEWDISK };
// the page (not under node, where the function above is tested alone)
// (view.js first: its HV.select shows the machine chosen here)
typeof document === 'undefined' || (function () {
  var $ = function (s) { return document.querySelector(s); };
  var sel = null, machines = [];
  function vm(args) {
    return fetch('/api/vm', { method: 'POST', headers: { 'Content-Type': 'application/json' }, body: JSON.stringify({ args: args }) })
      .then(function (r) { return r.json(); });
  }
  function say(t) { $('#out').textContent = t; }
  function run(args, then) {
    say('vm ' + args.join(' ') + ' ...');
    return vm(args).then(function (r) { say('vm ' + args.join(' ') + ': ' + (r.output || '(done)').trim() + (r.status ? ' [' + r.status + ']' : '')); if (then) then(r); refresh(); return r; });
  }
  function infoKV(text) { var o = {}; text.split('\n').forEach(function (l) { var i = l.indexOf(' '); if (i > 0) o[l.slice(0, i)] = l.slice(i + 1); }); return o; }
  // tabs
  // (the page's own tabs: data-tab; the machine's, beside them in the row, are #mtabs)
  document.querySelectorAll('nav button[data-tab]').forEach(function (b) {
    b.onclick = function () {
      document.querySelectorAll('nav button[data-tab]').forEach(function (x) { x.classList.toggle('on', x === b); });
      $('#mhead').hidden = b.dataset.tab !== 'machines';
      document.querySelectorAll('main section').forEach(function (s) { s.hidden = s.id !== b.dataset.tab; });
      if (b.dataset.tab === 'networks') networks();
      if (b.dataset.tab === 'host') host();
      if (b.dataset.tab === 'logs') logs();
    };
  });
  // the machines, each 2 s: down the left, as Machines' tree; the one chosen
  // (sel, its id selId) on the right, its screen through view.js (HV.select:
  // its stream, keys and mouse; one stream open at a time). /view?id=N, and
  // this page with ?id=N, choose N at first (the control machine when none)
  var selId = +(new URLSearchParams(location.search).get('id') || 0), first = true, mtab = 'display';
  function refresh() {
    return fetch('/api/machines').then(function (r) { return r.json(); }).then(function (l) {
      machines = l;
      if (first) { first = false; var w = l.filter(function (m) { return m.id === selId; })[0] || l[0]; if (w) pick(w, true); }
      var tb = $('#mlist tbody');
      tb.textContent = '';
      l.forEach(function (m) {
        var r = tb.insertRow(-1);
        r.className = sel === m.name ? 'sel' : '';
        r.dataset.id = m.id;
        [m.name, m.state, '', ''].forEach(function (v) { r.insertCell(-1).textContent = v; });
        r.onclick = function () { pick(m); };
        fetch('/api/info?id=' + m.id).then(function (x) { return x.json(); }).then(function (x) {
          var kv = infoKV(x.output || ''); r.cells[2].textContent = kv.mb || ''; r.cells[3].textContent = kv.cpus || '';
          if (sel === m.name) $('#info').textContent = x.output;
        });
        var o = $('#which');
        if (m.id && !o.querySelector('option[value="' + (m.id + 1) + '"]')) { var op = document.createElement('option'); op.value = m.id + 1; op.textContent = m.name + "'s console"; o.appendChild(op); }
        if (m.name === sel) $('#name').textContent = m.name + ' (' + m.state + ')';
      });
    });
  }
  // machine M chosen: its name, its buttons (none for the control machine, whose
  // are its GRUB entry's), its screen in place of the one shown
  function pick(m, quiet) {
    sel = m.name; selId = m.id;
    $('#dname').textContent = m.name;
    $('#mbtns').hidden = m.name === 'control';
    if (typeof HV !== 'undefined' && HV.select) HV.select(m.id, m.name + ' (' + m.state + ')');
    if (mtab === 'mlogs') mlogs();
    if (!quiet) refresh();
  }
  // the right side's tabs: Display, Summary, Hardware and options, Log
  document.querySelectorAll('#mtabs button').forEach(function (b) {
    b.onclick = function () {
      mtab = b.dataset.mtab;
      document.querySelectorAll('#mtabs button').forEach(function (x) { x.classList.toggle('on', x === b); });
      ['display', 'summary', 'settings', 'mlogs'].forEach(function (t) { $('#' + t).hidden = t !== mtab; });
      if (mtab === 'mlogs') mlogs();
    };
  });
  function mlogs() {
    fetch('/api/log?which=' + (selId + 1) + '&max=16384').then(function (r) { return r.json(); }).then(function (r) { $('#mlog').textContent = r.output; });
  }
  setInterval(function () { if (!$('#machines').hidden) { refresh(); if (mtab === 'mlogs') mlogs(); } }, 2000);
  refresh();
  document.querySelectorAll('#mbtns button[data-v]').forEach(function (b) {
    b.onclick = function () { var v = b.dataset.v.split(' '); run([v[0], sel].concat(v.slice(1))); };
  });
  // Restart: stopped at once, then started (vm up makes it again from its vm.cfg)
  $('#mbtns button[data-a="restart"]').onclick = function () { var n = sel; run(['stop', n, '-f'], function () { run(['up', n]); }); };
  $('#mbtns button[data-a="rename"]').onclick = function () { var n = prompt('New name for ' + sel); if (n) run(['rename', sel, n], function (r) { if (!r.status) sel = n; }); };
  $('#mbtns button[data-a="delete"]').onclick = function () {
    if (confirm('Delete ' + sel + ', its vm.cfg and its disk images?')) run(['delete', sel], function () { var c = machines.filter(function (m) { return m.id === 0; })[0]; if (c) pick(c); });
  };
  $('#send').onclick = function () { if ($('#line').value) run(['send', sel, $('#line').value]); };
  $('#keys').onclick = function () { if ($('#line').value) run(['keys', sel, $('#line').value]); };
  $('#sform').onsubmit = function (e) {
    e.preventDefault();
    var f = e.target, keys = ['mb', 'cpus', 'swap', 'mmu', 'autostart'], done = [];
    var p = Promise.resolve();
    keys.forEach(function (k) {
      if (f[k].value) p = p.then(function () {
        return fetch('/api/set', { method: 'POST', headers: { 'Content-Type': 'application/json' }, body: JSON.stringify({ name: sel, key: k, value: f[k].value }) })
          .then(function (r) { return r.json(); }).then(function (r) { done.push((r.output || '').trim()); });
      });
    });
    if (f.net.value) p = p.then(function () { return vm(['net', sel, f.net.value]).then(function (r) { done.push((r.output || '').trim()); }); });
    p.then(function () { say(done.join('; ')); });
  };
  $('#dform').onsubmit = function (e) {
    e.preventDefault();
    var f = e.target, name = sel;
    say('a new disk image for ' + name + ' ...');
    HVNEWDISK(name, f.mb.value, f.sparse.checked, vm, function (k, v) {
      return fetch('/api/set', { method: 'POST', headers: { 'Content-Type': 'application/json' }, body: JSON.stringify({ name: name, key: k, value: v }) })
        .then(function (r) { return r.json(); });
    }).then(function (p) { say(name + ': ' + p + ' made (' + f.mb.value + ' MB' + (f.sparse.checked ? ', sparse' : '') + '), its hard disk from its next start'); refresh(); },
            function (err) { say(name + ': ' + err.message); });
  };
  $('#cform').onsubmit = function (e) {
    e.preventDefault();
    // Disk left empty: vm create's own default (C4IX's: 2048 MB, sparse)
    var f = e.target, a = ['create', f.name.value, f.mb.value].concat(f.disk.value === '' ? [] : [f.disk.value], [f.sys.value]);
    if (+f.cpus.value > 1) a.push('cpus=' + f.cpus.value);
    if (+f.swap.value) a.push('swap=' + f.swap.value);
    if (f.net.value && f.net.value !== 'nat') a.push('net=' + f.net.value);
    if (f.bits.value) a.push('bits=' + f.bits.value);   // a word the hypervisor runs (vm says if not)
    if (f.auto.checked) a.push('autostart');
    run(a);
  };
  // networks and forwards
  function networks() {
    vm(['network']).then(function (r) { $('#netlist').textContent = r.output; });
    vm(['net']).then(function (r) { $('#nets').textContent = r.output; });
    vm(['forward']).then(function (r) { $('#fwd').textContent = r.output; });
  }
  $('#nform').onsubmit = function (e) { e.preventDefault(); var f = e.target; run(['network', 'add', f.name.value, f.subnet.value, f.kind.value], networks); };
  $('#fform').onsubmit = function (e) { e.preventDefault(); var f = e.target; run(['forward', f.proto.value, f.port.value, f.to.value], networks); };
  // logs, followed each 2 s
  function logs() {
    fetch('/api/log?which=' + $('#which').value + '&max=16384').then(function (r) { return r.json(); }).then(function (r) {
      var el = $('#log'), end = el.scrollTop + el.clientHeight >= el.scrollHeight - 8;
      el.textContent = r.output;
      if (end) el.scrollTop = el.scrollHeight;
    });
  }
  $('#which').onchange = logs;
  setInterval(function () { if (!$('#logs').hidden && $('#follow').checked) logs(); }, 2000);
  function host() { fetch('/api/host').then(function (r) { return r.json(); }).then(function (r) { $('#hostinfo').textContent = r.output; }); }
})();
