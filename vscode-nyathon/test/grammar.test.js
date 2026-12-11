'use strict';
// Grammar, package.json and snippet checks. Only Node's built-in modules.
const test = require('node:test');
const assert = require('node:assert');
const fs = require('node:fs');
const path = require('node:path');

const root = path.join(__dirname, '..');
const repo = path.join(root, '..');
const read = (...p) => fs.readFileSync(path.join(root, ...p), 'utf8');

// Patterns only Oniguruma (VS Code's engine) understands, keyed by "<repository key>.<field>"
// with the reason. JavaScript's RegExp must compile everything else.
const ONIG_ONLY = {};

function collectRegexes(node, trail, out) {
  if (Array.isArray(node)) {
    node.forEach((n, i) => collectRegexes(n, trail + '[' + i + ']', out));
  } else if (node && typeof node === 'object') {
    for (const [k, v] of Object.entries(node)) {
      const here = trail ? trail + '.' + k : k;
      if ((k === 'match' || k === 'begin' || k === 'end') && typeof v === 'string') {
        out.push({ key: here, source: v });
      } else {
        collectRegexes(v, here, out);
      }
    }
  }
}

function loadGrammar() {
  return JSON.parse(read('syntaxes', 'nyathon.tmLanguage.json'));
}

test('the grammar is valid JSON with the right scope name', () => {
  const g = loadGrammar();
  assert.strictEqual(g.scopeName, 'source.nyathon');
});

test('every grammar pattern compiles as a JS RegExp (or is listed as Oniguruma-only)', () => {
  const out = [];
  collectRegexes(loadGrammar(), '', out);
  assert.ok(out.length > 20, 'found only ' + out.length + ' patterns');
  for (const { key, source } of out) {
    if (Object.prototype.hasOwnProperty.call(ONIG_ONLY, key)) {
      assert.ok(ONIG_ONLY[key].length > 0, key + ' needs a reason');
      continue;
    }
    assert.doesNotThrow(() => new RegExp(source), key + ': ' + source);
  }
});

test('every lexer keyword appears in the grammar as a whole word', () => {
  const lexer = fs.readFileSync(path.join(repo, 'src', 'lexer.c'), 'utf8');
  const table = lexer.slice(lexer.indexOf('KEYWORDS[]'));
  const block = table.slice(0, table.indexOf('};'));
  const words = [...block.matchAll(/\{"([a-z_]+)",\s*TOK_/g)].map((m) => m[1]);
  assert.ok(words.length >= 40, 'found only ' + words.length + ' keywords');
  const out = [];
  collectRegexes(loadGrammar(), '', out);
  const text = out.map((o) => o.source).join('\n');
  for (const w of words) {
    assert.ok(new RegExp('\\b' + w + '\\b').test(text), 'keyword missing from the grammar: ' + w);
  }
});

test('the grammar knows zoom, wait_for and every error clan', () => {
  const g = loadGrammar();
  const text = JSON.stringify(g);
  assert.ok(text.includes('storage.modifier.async.zoom'));
  assert.ok(text.includes('keyword.control.flow.wait-for'));
  const clans = g.repository['error-clans'];
  assert.strictEqual(clans.name, 'support.class.exception.nyathon');
  for (const c of ['Error', 'ValueError', 'CancelledError', 'TimeoutError', 'JSONError']) {
    assert.ok(new RegExp(clans.match).test(c), c);
  }
  assert.ok(text.includes('meta.interpolation'));
});

test('package.json declares exactly the four commands', () => {
  const pkg = JSON.parse(read('package.json'));
  const ids = pkg.contributes.commands.map((c) => c.command).sort();
  assert.deepStrictEqual(ids, [
    'nyathon.checkFile',
    'nyathon.openRepl',
    'nyathon.runFile',
    'nyathon.runSelection',
  ]);
  assert.strictEqual(pkg.name, 'vscode-nyathon');
  assert.strictEqual(pkg.version, '1.0.0');
  assert.strictEqual(pkg.publisher, 'nyathon');
  assert.strictEqual(pkg.main, './extension.js');
  const props = pkg.contributes.configuration.properties;
  for (const k of ['interpreterPath', 'checkWhileTyping', 'checkOnSave', 'checkDelay']) {
    assert.ok(props['nyathon.' + k], k);
  }
  const rx = new RegExp(pkg.contributes.problemMatchers[0].pattern.regexp);
  assert.ok(rx.test('C:\\a b\\x.nya:3:7: error: Expected an expression'));
});

test('every snippet body is an array of strings', () => {
  const snippets = JSON.parse(read('snippets', 'nyathon.json'));
  const wanted = ('cat purr think kitten if ifelse for forrange while repeat match clan breed adopt ' +
    'fromadopt investigate with main zoomthink zoommain gather').split(' ');
  const prefixes = Object.values(snippets).map((s) => s.prefix);
  for (const w of wanted) assert.ok(prefixes.includes(w), 'missing snippet ' + w);
  for (const [name, s] of Object.entries(snippets)) {
    assert.ok(Array.isArray(s.body), name + ' body is not an array');
    for (const line of s.body) assert.strictEqual(typeof line, 'string', name);
  }
});

test('the language configuration parses', () => {
  const c = JSON.parse(read('language-configuration.json'));
  assert.deepStrictEqual(c.comments.blockComment, ['#=', '=#']);
  assert.strictEqual(c.folding.offSide, true);
  assert.ok(new RegExp(c.onEnterRules[0].beforeText).test('think f(x):'));
  assert.ok(!new RegExp(c.onEnterRules[0].beforeText).test('purr(1)'));
});

test('the soft keywords by, named and operator are highlighted in context', () => {
  const g = loadGrammar();
  const rx = (scopeEnd) => new RegExp(g.repository.keywords.patterns.find((p) => (p.name || '').endsWith(scopeEnd)).match);
  assert.ok(rx('by.nyathon').test('for i in 0..10 by 2:'));
  assert.ok(!rx('by.nyathon').test('by = 3'));
  assert.ok(rx('named.nyathon').test('for i in xs named outer_loop:'));
  assert.ok(!rx('named.nyathon').test('named = 1'));
  assert.ok(rx('operator.nyathon').test('  think operator +(other):'));
  assert.ok(!rx('operator.nyathon').test('operator(1)'));
});
