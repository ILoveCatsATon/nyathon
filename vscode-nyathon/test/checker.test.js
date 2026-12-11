'use strict';
const test = require('node:test');
const assert = require('node:assert');
const { EventEmitter } = require('node:events');
const { createChecker, debounce } = require('../lib/checker');

function fakeEnv() {
  const children = [];
  const timers = [];
  const spawn = (exe, args, opts) => {
    const c = new EventEmitter();
    c.opts = opts;
    c.exe = exe;
    c.args = args;
    c.written = '';
    c.killed = false;
    c.stdin = { end: (t) => { c.written = t; }, on() {} };
    c.stderr = new EventEmitter();
    c.stderr.setEncoding = () => {};
    c.stdout = new EventEmitter();
    c.kill = () => { c.killed = true; };
    children.push(c);
    return c;
  };
  const setTimeoutF = (fn, ms) => { const t = { fn, ms, cleared: false }; timers.push(t); return t; };
  const clearTimeoutF = (t) => { t.cleared = true; };
  return { children, timers, spawn, setTimeoutF, clearTimeoutF };
}
function mk(env) {
  return createChecker({ spawn: env.spawn, setTimeout: env.setTimeoutF, clearTimeout: env.clearTimeoutF });
}

test('spawns with the exact args and writes the text', () => {
  const env = fakeEnv();
  const c = mk(env);
  c.check('k', 'purr(1)\n', 'a.nya', 'nyathon.exe');
  assert.strictEqual(env.children[0].exe, 'nyathon.exe');
  assert.deepStrictEqual(env.children[0].args, ['--check', '-', '--stdin-name', 'a.nya', '--error-format=json']);
  assert.strictEqual(env.children[0].written, 'purr(1)\n');
});

test('exit 0 gives ok:true and no records', async () => {
  const env = fakeEnv();
  const p = mk(env).check('k', 'x', 'a.nya', 'e');
  env.children[0].emit('close', 0);
  assert.deepStrictEqual(await p, { records: [], ok: true });
});

test('exit 2 parses stderr records', async () => {
  const env = fakeEnv();
  const p = mk(env).check('k', 'x', 'a.nya', 'e');
  env.children[0].stderr.emit('data', '{"line":1,"col":1,"span":1,"severity":"error","message":"m","hint":"","stage":"parse"}\n');
  env.children[0].emit('close', 2);
  const r = await p;
  assert.strictEqual(r.ok, false);
  assert.strictEqual(r.records.length, 1);
});

test('a superseded check is cancelled and its child killed', async () => {
  const env = fakeEnv();
  const c = mk(env);
  const p1 = c.check('k', 'a', 'a.nya', 'e');
  const p2 = c.check('k', 'b', 'a.nya', 'e');
  assert.ok(env.children[0].killed);
  assert.deepStrictEqual(await p1, { cancelled: true });
  env.children[1].emit('close', 0);
  assert.strictEqual((await p2).ok, true);
});

test('cancel(docKey) kills and resolves cancelled', async () => {
  const env = fakeEnv();
  const c = mk(env);
  const p = c.check('k', 'a', 'a.nya', 'e');
  c.cancel('k');
  assert.ok(env.children[0].killed);
  assert.deepStrictEqual(await p, { cancelled: true });
});

test('timeout kills and resolves timedOut', async () => {
  const env = fakeEnv();
  const p = mk(env).check('k', 'a', 'a.nya', 'e');
  const t = env.timers[0];
  assert.strictEqual(t.ms, 5000);
  t.fn();
  assert.ok(env.children[0].killed);
  assert.deepStrictEqual(await p, { timedOut: true });
});

test('a spawn error (ENOENT) resolves as unusable without throwing', async () => {
  const env = fakeEnv();
  const p = mk(env).check('k', 'a', 'a.nya', 'e');
  env.children[0].emit('error', new Error('ENOENT'));
  assert.deepStrictEqual(await p, { records: [], ok: false, unusable: true });
});

test('dispose kills every child', () => {
  const env = fakeEnv();
  const c = mk(env);
  c.check('a', 'x', 'a.nya', 'e');
  c.check('b', 'x', 'b.nya', 'e');
  c.dispose();
  assert.ok(env.children.every((ch) => ch.killed));
});

test('debounce calls once after the last of three quick calls', () => {
  const env = fakeEnv();
  const timers = new Map();
  const calls = [];
  const f = debounce((v) => calls.push(v), 500, timers, env.setTimeoutF, env.clearTimeoutF);
  f('k', 1); f('k', 2); f('k', 3);
  const live = env.timers.filter((t) => !t.cleared);
  assert.strictEqual(live.length, 1);
  live[0].fn();
  assert.deepStrictEqual(calls, [3]);
});

test('a failure with no JSON records is unusable (missing or too old exe)', async () => {
  const env = fakeEnv();
  const p = mk(env).check('k', 'x', 'a.nya', 'e');
  env.children[0].stderr.emit('data', 'Unknown option: --check\n');
  env.children[0].emit('close', 64);
  const r = await p;
  assert.strictEqual(r.unusable, true);
  assert.strictEqual(r.ok, false);
});

test('a throwing spawn is unusable and children are spawned with windowsHide', async () => {
  const env = fakeEnv();
  mk(env).check('k', 'x', 'a.nya', 'e');
  assert.strictEqual(env.children[0].opts.windowsHide, true);
  const c = createChecker({ spawn: () => { throw new Error('boom'); }, setTimeout: env.setTimeoutF, clearTimeout: env.clearTimeoutF });
  assert.strictEqual((await c.check('k', 'x', 'a.nya', 'e')).unusable, true);
});
