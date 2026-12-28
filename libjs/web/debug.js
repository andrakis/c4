// debug.js - the debugger's panel in the page (plan-debugger.md
// D8, docs/debugger.md): ?debug in app.js. The client of the worker's server
// (worker.js, dbg-server.js), on dbg-client.mjs as tools/c4dbg.mjs is: its
// wire is page.js's 'dbg' messages.
//
// Buttons for run control (Pause, Continue, Step, Next, Step one
// instruction, Finish); the source, where a click on a line sets a
// breakpoint there or takes it away; the stop's backtrace, registers, CPUs
// (a CPU's click shows that one's: gdb's thread N) and C4IX's tasks; the
// breakpoints; memory; and gdb's commands in a box,
// as c4dbg reads them, with what they print.
//
// A running machine's continue is answered only by its stop, and the
// wire pairs replies in order (dbg-client's Wire): nothing else may be
// asked meanwhile. So a line clicked while it runs pauses it, sets the
// breakpoint, and lets it go on.
//
// Under C4IX the programs' images are the disk's, fetched as they are
// needed (dbg-c4ix.mjs's prefetch): /bin/NAME is c4ix-NAME.c4r there,
// /lib/NAME.c4s c4ix-NAME.c4s. Sources are the tree's, as the images'
// maps name them (src/c4ix/user/ls.c), from the page's server.

import { Wire, Target, Program, Session } from '../dbg-client.mjs';
import { C4ix } from '../dbg-c4ix.mjs';
import { highlight, esc } from './csrc.js';

const ROOT = new URL('../../', location.href);
const hx = v => '0x' + (v >>> 0).toString(16).padStart(8, '0');
const base = p => p.split('/').pop();

async function fetchBytes(url) {
  const r = await fetch(url);
  if (!r.ok) throw new Error(`${url}: ${r.status}`);
  return new Uint8Array(await r.arrayBuffer());
}

export class DebugPanel {
  // c4m: page.js's C4M, booted with opts.debug; el: the pane; image: the
  // booted image's URL; disk: its disk's directory URL
  constructor(c4m, { el, image, disk }) {
    this.c4m = c4m; this.el = el;
    this.imageUrl = new URL(image, location.href).href;
    this.diskUrl = disk ? new URL(disk.replace(/\/*$/, '/'), location.href).href : null;
    this.images = new Map();        // a guest path -> { bytes, path }, or null: not on the disk
    this.texts = new Map();         // a source path -> its text, or null
    this.progs = new Map();         // the disk's programs opened for their sources: host name -> Program
    this.busy = false;              // a request on the wire (a run, until its stop)
    this.idle = Promise.resolve();
    this.view = { file: null, cur: null };   // the file shown; the stop's { file, line }
    this.build();
    c4m.on('dbg', s => { if (this.wire) this.wire.feed(s); });
    c4m.on('dbg-new', m => this.connect(m.wait).catch(e => this.log(`Error: ${e.message}`)));
    window.c4dbg = this;            // for the console, and test-dbg-page
  }

  // ---- the pane -------------------------------------------------------
  build() {
    const el = this.el;
    el.innerHTML = `
      <div class="pane-head"><h2>debugger</h2><span class="pill" id="dbg-state">waiting</span></div>
      <div class="dbg-bar">
        <button data-do="pause" title="stop the machine where it is (^C)">Pause</button>
        <button data-do="continue" title="go on, to the next breakpoint">Continue</button>
        <button data-do="step" title="the next line, into calls">Step</button>
        <button data-do="next" title="the next line, over calls">Next</button>
        <button data-do="stepi" title="one instruction">Step insn</button>
        <button data-do="finish" title="until the function returns">Finish</button>
        <span id="dbg-where" class="dim"></span>
      </div>
      <div class="dbg-main">
        <div class="dbg-src">
          <div class="dbg-srchead">
            <select id="dbg-prog" title="a program on the disk, for its sources"></select>
            <select id="dbg-file" title="a source file"></select>
            <span class="dim">click a line to break there</span>
          </div>
          <div id="dbg-code" class="src"></div>
        </div>
        <div class="dbg-side">
          <details open><summary>Backtrace</summary><ol id="dbg-bt" class="dbg-list"></ol></details>
          <details open><summary id="dbg-vars-head">Locals</summary><table id="dbg-vars"></table></details>
          <details open><summary>Registers</summary><table id="dbg-regs"></table></details>
          <details open><summary>CPUs and tasks</summary><div id="dbg-cpus"></div><table id="dbg-tasks"></table></details>
          <details open><summary>Breakpoints</summary><ul id="dbg-bps" class="dbg-list"></ul></details>
          <details><summary>Memory</summary>
            <div class="dbg-mem"><input id="dbg-addr" placeholder="address, $sp, a symbol" spellcheck="false"><button id="dbg-x">Show</button></div>
            <pre id="dbg-memout"></pre></details>
        </div>
      </div>
      <div class="dbg-console">
        <pre id="dbg-out"></pre>
        <input id="dbg-cmd" placeholder="(c4dbg) a command, as gdb's: break ls.c:main, bt, x/8x $sp, info tasks" spellcheck="false" autocomplete="off">
      </div>`;
    const $ = id => el.querySelector('#' + id);
    this.$ = $;
    for (const b of el.querySelectorAll('.dbg-bar button')) b.addEventListener('click', () => this.button(b.dataset.do));
    $('dbg-file').addEventListener('change', () => this.showFile($('dbg-file').value));
    $('dbg-prog').addEventListener('change', () => this.openProg($('dbg-prog').value));
    $('dbg-code').addEventListener('click', e => {
      const ln = e.target.closest('.ln');
      if (ln) this.toggle(this.view.file, +ln.dataset.line);
    });
    $('dbg-bt').addEventListener('click', e => {
      const li = e.target.closest('li[data-k]');
      if (!li) return;
      if (li.dataset.file) this.showFile(li.dataset.file, +li.dataset.line, false);
      if (!this.running) this.varsView(+li.dataset.k);
    });
    $('dbg-bps').addEventListener('click', e => {
      const b = e.target.closest('button[data-no]');
      if (b) this.command(`delete ${b.dataset.no}`);
    });
    // another CPU's registers, backtrace and line (thread N)
    $('dbg-cpus').addEventListener('click', e => {
      const b = e.target.closest('[data-cpu]');
      if (b && !this.running && +b.dataset.cpu !== this.t.cpu) this.command(`thread ${b.dataset.cpu}`);
    });
    $('dbg-x').addEventListener('click', () => this.memory());
    $('dbg-addr').addEventListener('keydown', e => { if (e.key === 'Enter') this.memory(); });
    const cmd = $('dbg-cmd'), hist = [];
    let hpos = 0;
    cmd.addEventListener('keydown', e => {
      if (e.key === 'Enter' && cmd.value.trim()) { hist.push(cmd.value); hpos = hist.length; this.command(cmd.value); cmd.value = ''; }
      else if (e.key === 'ArrowUp' && hpos > 0) { cmd.value = hist[--hpos]; e.preventDefault(); }
      else if (e.key === 'ArrowDown' && hpos < hist.length) { cmd.value = hist[++hpos] || ''; e.preventDefault(); }
    });
    this.buttons(false);
  }
  log(s) {
    if (this.mute) return;
    const out = this.$('dbg-out');
    out.textContent += s + '\n';
    if (out.textContent.length > 200000) out.textContent = out.textContent.slice(-150000);
    out.scrollTop = out.scrollHeight;
  }
  state(s, cls = '') {
    const p = this.$('dbg-state');
    p.textContent = s;
    p.className = 'pill ' + cls;
    this.el.dataset.state = s;
  }
  // which buttons may be used: running, Pause alone; stopped, the rest
  buttons(stopped) {
    for (const b of this.el.querySelectorAll('.dbg-bar button'))
      b.disabled = this.ended || (b.dataset.do === 'pause' ? stopped : !stopped);
  }

  // ---- the connection -------------------------------------------------
  // A new server: the machine booted (or was reset). As c4dbg begins:
  // the target, the kernel's image, C4IX if it is one. Attaching stops a
  // running machine (gdb's attach), so one not asked to wait goes on.
  async connect(wait) {
    if (this.wire) this.wire.close();
    this.ended = false;
    this.state('attaching');
    const wire = this.wire = new Wire(s => this.c4m.dbgSend(s));
    this.busy = true;
    const target = this.t = await new Target(wire).init();
    const path = target.image && target.image.path ? target.image.path : this.imageUrl;
    const prog = this.p = new Program(await fetchBytes(new URL(path, location.href)), target.image ? target.image.code : 0,
      target.image ? target.image.data : 0, base(path));
    this.s = new Session(target, prog, { print: l => this.log(l), source: p => this.source(p) });
    this.os = await C4ix.detect(target, prog, g => this.images.get(g) || null);
    if (this.os) {
      this.os.prefetch = g => this.fetchImage(g);
      await this.s.setOs(this.os);
    }
    this.log(`c4dbg: ${target.info.engine}, ${target.info.cpus} CPU${target.info.cpus > 1 ? 's' : ''}, ${base(path)} (${prog.img.model})` +
      (prog.map ? `: ${prog.map.rows.length} rows over ${prog.files.length} files` : ': no source map (compile it -g)') +
      (this.os ? `; C4IX, ${(await this.os.tasks()).length} tasks` : ''));
    this.busy = false;
    await this.fillProgs();
    if (wait) await this.stopped();
    else this.run('continue', true);
  }

  // ---- C4IX's programs, from the disk ---------------------------------
  // the disk's names for a guest path: /bin/ls is c4ix-ls.c4r (c4ix-ls, ls,
  // ls.c4r), /lib/libc4ix.c4s is c4ix-libc4ix.c4s: sysrootImages's order
  diskNames(guest) {
    const n = base(guest);
    return [guest.replace(/^\/+/, ''), `c4ix-${n}.c4r`, `c4ix-${n}`, n, `${n}.c4r`];
  }
  async fetchImage(guest) {
    if (this.images.has(guest) || !this.diskUrl) return;
    this.images.set(guest, null);
    for (const n of this.diskNames(guest)) {
      if (this.diskIndex && !this.diskIndex.has(n)) continue;
      try { this.images.set(guest, { bytes: await fetchBytes(new URL(n, this.diskUrl)), path: n }); return; } catch { /* next */ }
    }
  }
  // the program list: the kernel, then the disk's programs and libraries
  async fillProgs() {
    const sel = this.$('dbg-prog');
    sel.innerHTML = '';
    sel.add(new Option(`${base(this.p.path)} (the kernel)`, ''));
    if (this.diskUrl && !this.diskIndex) {
      try {
        const ix = await (await fetch(new URL('index.json', this.diskUrl))).json();
        this.diskIndex = new Set(ix.map(e => Array.isArray(e) ? e[0] : e.name));
      } catch { this.diskIndex = null; }
    }
    if (this.os && this.diskIndex)
      for (const n of [...this.diskIndex].filter(n => /^c4ix-.*\.c4[rs]$/.test(n)).sort())
        sel.add(new Option(n.replace(/^c4ix-/, '').replace(/\.c4r$/, ''), n));
    this.fillFiles();
  }
  async openProg(name) {
    if (name && !this.progs.has(name)) {
      try { this.progs.set(name, new Program(await fetchBytes(new URL(name, this.diskUrl)), 0, 0, name)); }
      catch (e) { this.log(`Error: ${name}: ${e.message}`); return; }
    }
    this.fillFiles(name);
  }
  // the source files of the program chosen (the kernel's by default)
  fillFiles(name = this.$('dbg-prog').value) {
    const prog = name ? this.progs.get(name) : this.p;
    const sel = this.$('dbg-file');
    sel.innerHTML = '';
    const files = prog ? [...new Set(prog.files.map(f => f.path))].filter(p => /\.[ch]$/.test(p)).sort() : [];
    for (const f of files) sel.add(new Option(f, f));
    if (!files.length) sel.add(new Option(prog ? '(no source map: compile it -g)' : '', ''));
    // a program's own file (c4ix-ls.c4r: .../ls.c), else the first
    const own = name ? `/${name.replace(/^c4ix-/, '').replace(/\.c4[rs]$/, '')}.c` : null;
    const pick = (own && files.find(f => f.endsWith(own))) || (files.includes(this.view.file) ? this.view.file : files[0]);
    if (pick) this.showFile(pick, 0, false);
  }

  // ---- sources ----------------------------------------------------------
  async source(path) {
    if (!this.texts.has(path)) {
      let t = null;
      try { const r = await fetch(new URL(path, ROOT)); if (r.ok) t = await r.text(); } catch { /* none */ }
      this.texts.set(path, t);
    }
    return this.texts.get(path);
  }
  // the program that has a file: the stop's, the kernel, or one opened
  progOf(file) {
    const has = p => p && p.files.some(f => f.path === file);
    if (this.here && has(this.here.prog)) return this.here.prog;
    if (has(this.p)) return this.p;
    for (const p of this.progs.values()) if (has(p)) return p;
    return null;
  }
  // a file in the source view; line: scrolled to and marked; cur: it is the stop's
  async showFile(file, line = 0, keep = true) {
    if (!file) return;
    const text = await this.source(file);
    this.view.file = file;
    const sel = this.$('dbg-file');
    if (![...sel.options].some(o => o.value === file)) sel.add(new Option(file, file));
    sel.value = file;
    const code = this.$('dbg-code');
    if (text == null) { code.innerHTML = `<div class="dim">${esc(file)}: not on this server</div>`; return; }
    // the lines with code (a breakpoint can go there), in the file's program
    const prog = this.progOf(file);
    const has = new Set();
    if (prog) for (const r of prog.rows) if (prog.files[r.file] && prog.files[r.file].path === file) has.add(r.line);
    const marks = this.marks(file);
    const html = highlight(text).split('\n');
    const cur = this.view.cur && this.view.cur.file === file ? this.view.cur.line : 0;
    code.innerHTML = html.map((h, i) => {
      const n = i + 1;
      const cls = ['ln', has.has(n) ? 'code' : '', marks.has(n) ? 'bp' : '', n === cur ? 'cur' : '', n === line && !keep ? 'at' : ''].filter(Boolean).join(' ');
      return `<div class="${cls}" data-line="${n}"><span class="no">${n}</span><span>${h || ' '}</span></div>`;
    }).join('');
    const go = code.querySelector(`.ln[data-line="${line || cur || 1}"]`);
    if (go && (line || cur)) go.scrollIntoView({ block: 'center' });
  }
  // the lines of file with a breakpoint: set ones, and those that wait
  marks(file) {
    const out = new Map();
    if (!this.s) return out;
    for (const [no, b] of this.s.names) {
      for (const l of b.locs || []) { const w = l.prog.where(l.addr); if (w.file === file) out.set(w.line, no); }
      const m = b.pending && /^(.+):(\d+)$/.exec(b.pending.spec);
      if (m && (file === m[1] || file.endsWith('/' + m[1]))) out.set(+m[2], no);
    }
    return out;
  }
  // a click on a line: its breakpoint taken away, or one set there (on the
  // first line from there that has code, as gdb does)
  async toggle(file, line) {
    if (!file || !this.s) return;
    const no = this.marks(file).get(line);
    if (no) { await this.command(`delete ${no}`); return; }
    const prog = this.progOf(file);
    let at = line;
    if (prog) {
      const lines = new Set(prog.rows.filter(r => prog.files[r.file] && prog.files[r.file].path === file).map(r => r.line));
      while (at < line + 50 && !lines.has(at)) at++;
      if (!lines.has(at)) { this.log(`no code at ${file}:${line}`); return; }
    }
    await this.command(`break ${file}:${at}`);
  }

  // ---- commands ---------------------------------------------------------
  button(what) {
    if (what === 'pause') { if (this.running) this.wire.interrupt(); return; }
    this.command(what);
  }
  // one of gdb's commands. A run (continue and the steps) holds the wire
  // until its stop; anything else asked meanwhile pauses it first, then
  // lets it go on
  async command(line) {
    const runs = /^(c|continue|s|step|n|next|si|stepi|ni|nexti|finish|fin|r|run)\b/.test(line.trim());
    // asked while it runs: paused for it, unseen (that stop neither shown
    // nor printed, the view left where it is), then on
    if (this.running) {
      if (runs) return;
      this.mute = this.resuming = true;
      this.wire.interrupt();
      await this.idle;
      this.mute = false;
      await this.exec(line, false);
      this.resuming = false;
      if (!this.ended) this.run('continue', true);
      return;
    }
    if (runs) return this.run(line);
    await this.exec(line);
  }
  // view: the stop's views after it (else the breakpoints' alone, and the
  // file shown as it is)
  async exec(line, view = true) {
    this.busy = true;
    this.log(`(c4dbg) ${line}`);
    try { await this.s.exec(line); } catch (e) { this.log(`Error: ${e.message}`); }
    this.busy = false;
    if (view) await this.stopped();
    else { this.bpsView(); if (this.view.file) await this.showFile(this.view.file); }
  }
  // a run: the machine goes, and this waits for its stop. quiet: not
  // echoed (attaching, or going on after a click)
  run(line, quiet = false) {
    let done;
    this.idle = new Promise(r => { done = r; });
    this.busy = true; this.running = true;
    this.state('running', 'live');
    this.buttons(false);
    this.$('dbg-where').textContent = '';
    this.el.classList.add('running');
    if (!quiet) this.log(`(c4dbg) ${line}`);
    return (async () => {
      try { await this.s.exec(line); } catch (e) { this.log(`Error: ${e.message}`); }
      this.busy = false; this.running = false;
      done();
      if (this.resuming) return;          // paused for a command: it goes on (command)
      this.el.classList.remove('running');
      await this.stopped();
    })();
  }

  // ---- a stop: every view ---------------------------------------------
  async stopped() {
    const st = this.t.lastStop;
    if (st && st.exited) {
      this.ended = true;
      this.state(`ended, status ${st.status}`);
      this.buttons(false);
      return;
    }
    this.busy = true;
    try {
      this.state('stopped', 'raw');
      this.buttons(true);
      const h = this.here = await this.s.here();
      this.view.cur = h.w.file ? { file: h.w.file, line: h.w.line } : null;
      const task = this.os ? await this.s.taskName(h.r) : '';
      const cpu = this.t.info.cpus > 1 ? `CPU ${this.t.cpu}: ` : '';
      this.$('dbg-where').textContent = cpu + (h.w.func ? `${h.w.func.name} () at ${h.w.file || '??'}:${h.w.line}${task}` : `${hx(h.r.pc)} in ??${task}`);
      await this.regsView(h.r);
      await this.btView();
      await this.varsView(0);
      await this.cpusView();
      this.bpsView();
      // the stop's program in the list (a task's: its disk name, as
      // fetchImage named it), its files, and its line
      if (h.w.file) {
        const sel = this.$('dbg-prog');
        let v = '';
        if (h.prog && h.prog !== this.p) {
          v = h.prog.path;
          this.progs.set(v, h.prog);
          if (![...sel.options].some(o => o.value === v)) sel.add(new Option(base(h.prog.guest || v), v));
        }
        sel.value = v;
        this.fillFilesQuiet(v);
        await this.showFile(h.w.file, h.w.line);
      } else if (this.view.file) await this.showFile(this.view.file);
    } catch (e) { this.log(`Error: ${e.message}`); }
    this.busy = false;
  }
  // the file list for a program, the source view left to the caller
  fillFilesQuiet(name) {
    const prog = name ? this.progs.get(name) : this.p;
    const sel = this.$('dbg-file');
    sel.innerHTML = '';
    for (const f of prog ? [...new Set(prog.files.map(f => f.path))].filter(p => /\.[ch]$/.test(p)).sort() : []) sel.add(new Option(f, f));
  }
  async regsView(r) {
    const names = this.t.regNames.filter(n => n !== 'cycle');
    this.$('dbg-regs').innerHTML = names.map(n => `<tr><th>${n}</th><td>${hx(r[n])}</td><td class="dim">${r[n] | 0}</td></tr>`).join('') +
      `<tr><th>cycle</th><td colspan="2">${r.cycle}</td></tr>`;
  }
  async btView() {
    const frames = this.frames = await this.s.backtrace(32);
    this.$('dbg-bt').innerHTML = frames.map((f, k) => {
      if (f.trap) return `<li class="trap dim">&lt;trap from ${f.mode ? 'user' : 'kernel'} mode at ${hx(f.pc)}&gt;</li>`;
      const args = f.args.length ? f.args.map(a => hx(a).replace(/^0x0+(?=.)/, '0x')).join(', ') : '';
      const where = f.func ? `${esc(f.func.name)} (${args})` : `${hx(f.pc)} in ??`;
      const at = f.file ? ` <span class="dim">at ${esc(f.file)}:${f.line}</span>` : '';
      return `<li data-k="${k}"${f.file ? ` data-file="${esc(f.file)}" data-line="${f.line}"` : ''}>${where}${at}</li>`;
    }).join('');
  }
  // frame K's parameters and locals, by name (SVAR: c4lc -g), with values
  async varsView(k) {
    const f = this.frames && this.frames[k];
    const el = this.$('dbg-vars');
    this.$('dbg-vars-head').textContent = f && f.func ? `Locals: ${f.func.name}` : 'Locals';
    let vs = null;
    try { vs = f ? await this.s.frameVars(f, k === 0, this.here.r) : null; } catch (e) { el.innerHTML = `<tr><td class="dim">${esc(e.message)}</td></tr>`; return; }
    if (!vs) { el.innerHTML = `<tr><td class="dim">${f && f.func ? 'no names here: compile it -g with c4lc' : ''}</td></tr>`; return; }
    el.innerHTML = vs.map(v => `<tr${v.kind === 0 ? ' class="arg"' : ''}><th>${esc(v.name)}</th><td class="dim">${esc(v.type)}</td><td>${esc(v.text)}</td></tr>`).join('')
      || '<tr><td class="dim">none</td></tr>';
  }
  async cpusView() {
    const cpus = await this.t.threads();
    const states = await this.t.cpuStates().catch(() => null);
    this.$('dbg-cpus').innerHTML = cpus.map(c => `<span class="dbg-cpu${c === this.t.cpu ? ' on' : ''}" data-cpu="${c}"${cpus.length > 1 ? ' title="show this CPU\'s registers, backtrace and line"' : ''}>CPU ${c}${states && states[c] ? ' ' + states[c] : ''}</span>`).join(' ');
    if (!this.os) { this.$('dbg-tasks').innerHTML = ''; return; }
    const tasks = await this.os.tasks();
    const cur = this.here && this.here.r ? this.here.r.task : -1;
    this.$('dbg-tasks').innerHTML = '<tr><th>id</th><th>name</th><th>state</th><th>program</th></tr>' +
      tasks.map(t => `<tr${t.id === cur ? ' class="on"' : ''}><td>${t.id}</td><td>${esc(t.name)}</td><td>${t.state}</td><td class="dim">${esc(t.exe || '')}</td></tr>`).join('');
  }
  bpsView() {
    const items = [];
    for (const [no, b] of this.s.names) {
      let what;
      if (b.watch) what = `watchpoint on ${hx(b.watch.pa ?? b.watch.addr ?? 0)}`;
      else if (b.pending) what = `${esc(b.pending.spec)} <span class="dim">(waits for its program)</span>`;
      else what = (b.locs || []).map(l => { const w = l.prog.where(l.addr); return w.file ? `${esc(w.file)}:${w.line}` : hx(l.addr); }).join(', ');
      items.push(`<li>${no}: ${what} <button data-no="${no}" title="delete it">&times;</button></li>`);
    }
    this.$('dbg-bps').innerHTML = items.join('') || '<li class="dim">none: click a line</li>';
  }
  // memory, as x/32x: through the stopped task's page table in user mode
  async memory() {
    const spec = this.$('dbg-addr').value.trim();
    if (!spec || !this.s) return;
    const show = async () => {
      try {
        const a = await this.s.value(spec);
        const dir = this.here ? this.here.dir : 0;
        const b = await this.s.read(a, 128, dir);
        const lines = [];
        for (let i = 0; i < b.length; i += 16) {
          const row = [...b.slice(i, i + 16)];
          lines.push(`${hx(a + i)}  ${row.map(x => x.toString(16).padStart(2, '0')).join(' ')}  ${row.map(x => x >= 32 && x < 127 ? String.fromCharCode(x) : '.').join('')}`);
        }
        this.$('dbg-memout').textContent = lines.join('\n');
      } catch (e) { this.$('dbg-memout').textContent = `Error: ${e.message}`; }
    };
    if (this.running) { this.log('(stop the machine to read its memory)'); return; }
    await show();
  }
}
