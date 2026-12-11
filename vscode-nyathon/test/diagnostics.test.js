'use strict';
const test = require('node:test');
const assert = require('node:assert');
const d = require('../lib/diagnostics');

test('codePointColToUtf16 handles accents, emoji, tabs and clamping', () => {
  assert.strictEqual(d.codePointColToUtf16('éa b', 3), 2);
  assert.strictEqual(d.codePointColToUtf16('\u{1F600}\u{1F600}x', 3), 4);
  assert.strictEqual(d.codePointColToUtf16('\tx', 2), 1);
  assert.strictEqual(d.codePointColToUtf16('ab', 99), 2);
});

test('parseRecords skips non-JSON lines', () => {
  const text = 'Hello\n{"line":1,"col":1,"span":1,"severity":"error","message":"m","hint":"","stage":"parse"}\n\n  (and 2 more)\n';
  const r = d.parseRecords(text);
  assert.strictEqual(r.length, 1);
  assert.strictEqual(r[0].message, 'm');
});

test('toRanges appends hint after a blank line and uses utf16 columns', () => {
  const recs = [
    { line: 2, col: 3, span: 2, severity: 'error', message: 'bad', hint: 'try this', stage: 'parse' },
    { line: 1, col: 1, span: 1, severity: 'note', message: 'n', hint: '', stage: 'check' },
  ];
  const lines = ['x', 'éa bcd'];
  const out = d.toRanges(recs, (n0) => lines[n0]);
  assert.deepStrictEqual(out[0], { line0: 1, startCol: 2, endCol: 4, message: 'bad\n\ntry this', severity: 'error', stage: 'parse' });
  assert.strictEqual(out[1].message, 'n');
  assert.strictEqual(out[1].severity, 'note');
});

const E = (line, stage) => ({ line0: line, startCol: 0, endCol: 1, message: 'm', severity: 'error', stage });

test('mergeWithPrevious: lex-only keeps previous entries on other lines', () => {
  const prev = [E(1, 'parse'), E(4, 'parse')];
  const next = [E(4, 'lex')];
  const out = d.mergeWithPrevious(prev, next);
  assert.strictEqual(out.length, 2);
  assert.ok(out.includes(next[0]));
  assert.ok(out.includes(prev[0]));
  assert.ok(!out.includes(prev[1]));
});

test('mergeWithPrevious: mixed next replaces everything', () => {
  const prev = [E(1, 'parse')];
  const next = [E(4, 'lex'), E(5, 'parse')];
  assert.deepStrictEqual(d.mergeWithPrevious(prev, next), next);
});

test('mergeWithPrevious: two lexer checks in a row keep only the newest lexer error', () => {
  const first = d.mergeWithPrevious([E(1, 'parse')], [E(3, 'lex')]);
  assert.strictEqual(first.length, 2);
  const second = d.mergeWithPrevious(first, [E(7, 'lex')]);
  const lex = second.filter((e) => e.stage === 'lex');
  assert.strictEqual(lex.length, 1);
  assert.strictEqual(lex[0].line0, 7);
  assert.strictEqual(second.filter((e) => e.stage === 'parse').length, 1);
});
