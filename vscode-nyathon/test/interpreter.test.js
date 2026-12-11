'use strict';
const test = require('node:test');
const assert = require('node:assert');
const { resolveInterpreter } = require('../lib/interpreter');

const none = () => false;
test('a non-empty setting wins', () => {
  assert.strictEqual(resolveInterpreter({ setting: 'C:\\x\\n.exe', env: {}, existsSync: () => true, which: () => 'p' }), 'C:\\x\\n.exe');
});
test('PATH comes next', () => {
  assert.strictEqual(resolveInterpreter({ setting: '', env: { LOCALAPPDATA: 'C:\\L' }, existsSync: () => true, which: () => '/bin/nyathon' }), '/bin/nyathon');
});
test('LOCALAPPDATA fallback', () => {
  const r = resolveInterpreter({ setting: '  ', env: { LOCALAPPDATA: 'C:\\L' }, existsSync: (p) => p.endsWith('nyathon.exe'), which: () => null });
  assert.ok(/Nyathon[\\/]nyathon\.exe$/.test(r), r);
});
test('null when nothing exists', () => {
  assert.strictEqual(resolveInterpreter({ setting: '', env: { LOCALAPPDATA: 'C:\\L' }, existsSync: none, which: () => null }), null);
  assert.strictEqual(resolveInterpreter({ setting: '', env: {}, existsSync: () => true, which: () => null }), null);
});
test('a setting that does not exist gives null (no silent fallback)', () => {
  assert.strictEqual(resolveInterpreter({ setting: 'C:\\gone\\n.exe', env: { LOCALAPPDATA: 'C:\\L' }, existsSync: none, which: () => '/bin/nyathon' }), null);
});
test('a path from where that does not exist falls back to LOCALAPPDATA', () => {
  const r = resolveInterpreter({ setting: '', env: { LOCALAPPDATA: 'C:\\L' }, existsSync: (p) => /Nyathon/.test(p), which: () => 'C:\\stale\\nyathon.exe' });
  assert.ok(/Nyathon[\\/]nyathon\.exe$/.test(r), r);
});
