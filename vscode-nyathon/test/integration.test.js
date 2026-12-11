'use strict';
const test = require('node:test');
const assert = require('node:assert');
const fs = require('node:fs');
const path = require('node:path');
const { spawn } = require('node:child_process');
const { createChecker } = require('../lib/checker');

const exe = process.env.NYATHON_EXE || path.join(__dirname, '..', '..', 'build', process.platform === 'win32' ? 'nyathon.exe' : 'nyathon');

test('real checker finds three syntax errors inside a think', { skip: !fs.existsSync(exe) && 'build/nyathon.exe not built' }, async () => {
  const text = 'think f():\n    a = = 1\n    b = 2\n    c = + * 3\n    d = 4\n    e = ) 5\n';
  const checker = createChecker({ spawn, setTimeout, clearTimeout, timeoutMs: 20000 });
  const r = await checker.check('k', text, 'a.nya', exe);
  assert.strictEqual(r.ok, false);
  assert.strictEqual(r.records.length, 3, JSON.stringify(r.records));
  assert.ok(r.records.every((x) => x.stage === 'parse'));
  const lines = r.records.map((x) => x.line);
  assert.deepStrictEqual(lines, [...lines].sort((a, b) => a - b));
  checker.dispose();
});
