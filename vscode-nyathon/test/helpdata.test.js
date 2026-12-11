'use strict';
const test = require('node:test');
const assert = require('node:assert');
const fs = require('node:fs');
const path = require('node:path');
const h = require('../lib/helpdata');

const help = h.loadHelp(JSON.parse(fs.readFileSync(path.join(__dirname, 'fixtures', 'help.json'), 'utf8')));

test('hover on a dotted name gives its entry', () => {
  const line = 'x = zoomies.gather(a, b)';
  const r = h.hoverFor(help, line, line.indexOf('gather'));
  assert.strictEqual(r.sig, 'zoomies.gather(*aws)');
  assert.ok(r.text.length > 0);
});
test('hover on the module segment cuts at the cursor segment', () => {
  const line = 'zoomies.gather(a)';
  assert.strictEqual(h.hoverFor(help, line, 2), null);
});
test('hover on a builtin', () => {
  const r = h.hoverFor(help, 'purr("hi")', 1);
  assert.ok(r.sig.startsWith('purr('));
});
test('hover on a keyword gives its topic', () => {
  const r = h.hoverFor(help, 'think f():', 2);
  assert.strictEqual(r.sig, null);
  assert.ok(r.text.startsWith('Makes a function'));
});
test('hover on nothing gives null', () => {
  assert.strictEqual(h.hoverFor(help, 'x = 1 + 2', 5), null);
  assert.strictEqual(h.hoverFor(help, 'xyzzy', 1), null);
});
test('completions after math. list members without the prefix', () => {
  const c = h.completionsFor(help, 'y = math.');
  const labels = c.map((x) => x.label).sort();
  assert.deepStrictEqual(labels, ['cbrt', 'ceil', 'floor', 'pow', 'sqrt', 'trunc']);
  assert.ok(c.find((x) => x.label === 'sqrt').detail.startsWith('math.sqrt('));
});
test('a plain prefix gives keywords, builtins and modules', () => {
  const labels = h.completionsFor(help, 'pu').map((x) => x.label);
  assert.ok(labels.includes('think'));
  assert.ok(labels.includes('purr'));
  assert.ok(labels.includes('math'));
  assert.ok(!labels.includes('math.sqrt'));
  assert.ok(!labels.some((l) => l.startsWith('topic:')));
});
test('firstSentence', () => {
  assert.strictEqual(h.firstSentence('Prints stuff. More text.'), 'Prints stuff.');
  assert.strictEqual(h.firstSentence('No stop'), 'No stop');
});
test('completion has no duplicate labels and no habit words', () => {
  const labels = h.completionsFor(help, '').map((x) => x.label);
  assert.strictEqual(new Set(labels).size, labels.length);
  for (const w of ['def', 'class', 'True', 'None', 'self', 'return', 'print', 'operators', 'strings', 'comments']) {
    assert.ok(!labels.includes(w), w);
  }
  const math = h.completionsFor(help, '').filter((x) => x.label === 'math');
  assert.strictEqual(math.length, 1);
  assert.strictEqual(math[0].detail, 'module');
  assert.ok(labels.includes('match') && labels.includes('operator'));
});
test('hoverParts: prose stays prose, nya> lines and their output are code', () => {
  const parts = h.hoverParts('Adds things.\n\nnya> 1 + 1\n2\n\nMore prose.\nnya> a(\n... 3)\nout');
  assert.deepStrictEqual(parts, [
    { kind: 'prose', text: 'Adds things.' },
    { kind: 'code', text: 'nya> 1 + 1\n2' },
    { kind: 'prose', text: 'More prose.' },
    { kind: 'code', text: 'nya> a(\n... 3)\nout' },
  ]);
  assert.deepStrictEqual(h.hoverParts(''), []);
});
