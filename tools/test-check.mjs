#!/usr/bin/env node
// tools/test-check.mjs -- make check says "passed" only when it may (make
// test-check). A tree of its own in a scratch folder, with a Makefile of
// small tests and a tools/check.txt, and tools/suite.mjs --check run in it:
// a test that fails, skips, dies with a known failure beside it, is not in
// the list, or has nothing built to run on, must each end it with a failure.
import { mkdtempSync, mkdirSync, writeFileSync, rmSync, readFileSync } from 'node:fs';
import { spawnSync } from 'node:child_process';
import { tmpdir } from 'node:os';
import { join, resolve } from 'node:path';

const suite = resolve('tools/suite.mjs');
let bad = 0;
const plain = Array.from({ length: 20 }, (_, i) => `test-n${i}`);

// recipes: test -> [prerequisites, recipe]; list: lines of check.txt
function check(what, { tests = {}, list = [], extra = '', tier = 'quick', args = [], env = {} }, code, ...says) {
  const dir = mkdtempSync(join(tmpdir(), 'c4check-'));
  mkdirSync(join(dir, 'tools'));
  let mk = 'all:\n\t@true\nc4bb-images:\n\t@true\n.PHONY: all c4bb-images\n' + plain.map(t => `${t}:\n\t@true\n`).join('') + extra;
  for (const [t, [pre, recipe]] of Object.entries(tests)) mk += `${t}: ${pre}\n` + recipe.split('\n').map(l => `\t@${l}\n`).join('');
  writeFileSync(join(dir, 'Makefile'), mk);
  writeFileSync(join(dir, 'tools/check.txt'), plain.map(t => `${t} hand   here to be counted`).join('\n') + '\n' + list.join('\n') + '\n');
  // (nothing here is timed, and it is over in seconds: hostlock.mjs)
  const e = { ...process.env, C4_NO_LOCK_CHECK: "1", ...env };
  for (const k of ['MAKEFLAGS', 'MFLAGS', 'MAKELEVEL', 'CHECK_WITHOUT']) if (!(k in env)) delete e[k];
  const r = spawnSync('node', [suite, '--check', tier, '-o', 'out', '--reserve', '0', '--no-via', ...args], { cwd: dir, env: e, encoding: 'utf8', timeout: 120000 });
  const out = r.stdout + r.stderr;
  const missing = says.filter(s => !(s instanceof RegExp ? s.test(out) : out.includes(s)));
  if (r.status === code && !missing.length) console.log(`  ok    ${what}`);
  else {
    bad++;
    console.log(`  FAIL  ${what}: status ${r.status}, not ${code}` + (missing.length ? `; not said: ${missing.join(' | ')}` : '') + '\n' + out.split('\n').map(l => '        ' + l).join('\n'));
  }
  rmSync(dir, { recursive: true, force: true });
}

const a = { 'test-a': ['', 'echo fine'] };
check('a test that passes', { tests: a, list: ['test-a quick'] }, 0, 'check quick: all 1 passed');
check('a test that fails', { tests: { ...a, 'test-b': ['', 'echo "  FAIL  it"; exit 1'] }, list: ['test-a quick', 'test-b quick'] }, 1, 'FAILED: test-b');
check('one that says it skipped', { tests: { 'test-a': ['', 'echo "  skip  a thing (no tool)"'] }, list: ['test-a quick'] }, 1, 'FAILED: test-a', 'not declared');
check('... a skip declared', { tests: { 'test-a': ['', 'echo "  skip  a thing (no tool)"'] }, list: ['test-a quick', 'skip test-a /a thing/ nobody has the tool'] }, 0, 'skipped, as declared: test-a: nobody has the tool');
check('... and C4_NO_SKIP=1 is what it is told', { tests: { 'test-a': ['', '[ "$$C4_NO_SKIP" = 1 ]'] }, list: ['test-a quick'] }, 0);
check('a build that fails: no test is run', { tests: { 'test-a': ['thing', 'echo ran > ../ran; echo fine'] }, extra: 'thing:\n\t@echo "x.c:1: error: no"; exit 1\n', list: ['test-a quick'] }, 1, 'FAILED: the build', 'error: no');
check('a test not in the list', { tests: { ...a, 'test-new': ['', 'true'] }, list: ['test-a quick'] }, 2, 'test-new');
check('one in the list that is not there', { tests: a, list: ['test-a quick', 'test-gone quick'] }, 2, 'test-gone');
const old = ['test-a quick', 'known test-a /^old: one FAILED$/ of old', 'known test-a /^old: two FAILED$/ of old'];
const fails = s => ({ 'test-a': ['', s + '; exit 1'] });
check('a known failure, alone: passed, and said', { tests: fails('echo "old: one FAILED"'), list: old }, 0, 'WITH KNOWN FAILURES (test-a)', 'not this time: /^old: two FAILED$/');
check('... with one that is not known', { tests: fails('echo "old: one FAILED"; echo "new: FAILED"'), list: old }, 1, 'FAILED: test-a');
check('... with a program that died', { tests: fails('echo "old: one FAILED"; echo "Node.js v26.15.0"'), list: old }, 1, 'FAILED: test-a');
check('... a known line that does not say FAIL', { tests: fails('echo "rain differs from gcc\'s"'), list: ['test-a quick', 'known test-a /^rain differs/ of old'] }, 0, 'WITH KNOWN FAILURES (test-a)');
check('... a failure that says nothing', { tests: fails('echo hello'), list: old }, 1, 'FAILED: test-a');
check('what the machine has not', { tests: { 'test-a': ['', 'true'], 'test-b': ['', 'true'] }, list: ['test-a quick', 'test-b quick needs=kvm'], env: { PATH: process.env.PATH, HOME: '/nonexistent', CHECK_WITHOUT: 'kvm' } }, 0, 'left out, without kvm: test-b', '1 LEFT OUT');
check('a tier says what it left by hand', { tests: a, list: ['test-a full'], tier: 'full' }, 0, 'by hand, not run here: test-n0');
if (bad) { console.log(`test-check: ${bad} FAILED`); process.exit(1); }
console.log('test-check: OK');
