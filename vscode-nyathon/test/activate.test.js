'use strict';
const test = require('node:test');
const assert = require('node:assert');
const Module = require('node:module');
const path = require('node:path');

function makeVscode(log) {
  const disp = () => ({ dispose() {} });
  const ev = () => (_fn) => disp();
  return {
    Uri: { file: (p) => ({ fsPath: p }) },
    Range: class { constructor(a, b, c, d) { this.a = [a, b, c, d]; } },
    Diagnostic: class { constructor(range, message, severity) { this.range = range; this.message = message; this.severity = severity; } },
    DiagnosticSeverity: { Error: 0, Warning: 1, Information: 2, Hint: 3 },
    CompletionItem: class { constructor(label) { this.label = label; } },
    MarkdownString: class { constructor() { this.v = ''; } appendCodeblock(c) { this.v += c; return this; } appendMarkdown(c) { this.v += c; return this; } appendText(c) { this.v += c; return this; } },
    Hover: class { constructor(c) { this.contents = c; } },
    commands: {
      registerCommand: (id, fn) => { log.commands.push(id); (log.fns || {})[id] = fn; return disp(); },
      executeCommand: async (id) => { (log.executed || []).push(id); },
    },
    languages: {
      createDiagnosticCollection: (name) => { log.collections.push(name); return { name, set() {}, delete() {}, dispose() {} }; },
      registerHoverProvider: (lang) => { log.hover.push(lang); return disp(); },
      registerCompletionItemProvider: (lang, _p, ...trig) => { log.completion.push([lang, trig]); return disp(); },
    },
    workspace: {
      textDocuments: [],
      isTrusted: log.isTrusted !== undefined ? log.isTrusted : true,
      getConfiguration: () => ({ get: (k, d) => (k === 'interpreterPath' ? '/no/such/nyathon' : d) }),
      onDidOpenTextDocument: ev(),
      onDidChangeTextDocument: ev(),
      onDidSaveTextDocument: ev(),
      onDidCloseTextDocument: ev(),
      onDidChangeConfiguration: ev(),
    },
    window: {
      terminals: [],
      activeTextEditor: undefined,
      showInformationMessage: async (msg) => { (log.info || []).push(msg); return log.infoChoice; },
      showWarningMessage: async () => undefined,
      createTerminal: (o) => { (log.terms || []).push(o); return { show() {}, sendText() {} }; },
    },
    env: { shell: 'pwsh.exe' },
  };
}

test('activate registers commands, collection and providers; deactivate disposes the checker', async () => {
  const log = { commands: [], collections: [], hover: [], completion: [] };
  const vs = makeVscode(log);
  const origResolve = Module._resolveFilename;
  Module._resolveFilename = function (req, ...rest) {
    return req === 'vscode' ? 'vscode-stub' : origResolve.call(this, req, ...rest);
  };
  require.cache['vscode-stub'] = { id: 'vscode-stub', filename: 'vscode-stub', loaded: true, exports: vs };
  try {
    const extPath = path.join(__dirname, '..', 'extension.js');
    delete require.cache[require.resolve(extPath)];
    const ext = require(extPath);
    const context = { subscriptions: [] };
    await ext.activate(context);
    assert.deepStrictEqual(log.commands.sort(), ['nyathon.checkFile', 'nyathon.openRepl', 'nyathon.runFile', 'nyathon.runSelection']);
    assert.deepStrictEqual(log.collections, ['nyathon']);
    assert.deepStrictEqual(log.hover, ['nyathon']);
    assert.strictEqual(log.completion.length, 1);
    assert.strictEqual(log.completion[0][0], 'nyathon');
    assert.deepStrictEqual(log.completion[0][1], ['.']);
    let disposed = 0;
    ext._setCheckerForTest({ dispose: () => { disposed += 1; } });
    ext.deactivate();
    assert.strictEqual(disposed, 1);
  } finally {
    Module._resolveFilename = origResolve;
    delete require.cache['vscode-stub'];
  }
});

function loadExtension(vs) {
  const origResolve = Module._resolveFilename;
  Module._resolveFilename = function (req, ...rest) {
    return req === 'vscode' ? 'vscode-stub' : origResolve.call(this, req, ...rest);
  };
  require.cache['vscode-stub'] = { id: 'vscode-stub', filename: 'vscode-stub', loaded: true, exports: vs };
  const extPath = path.join(__dirname, '..', 'extension.js');
  delete require.cache[require.resolve(extPath)];
  const ext = require(extPath);
  return { ext, restore() { Module._resolveFilename = origResolve; delete require.cache['vscode-stub']; } };
}

test('in an untrusted folder Run File, Run Selection and Open REPL ask for trust and run nothing', async () => {
  const log = { commands: [], collections: [], hover: [], completion: [], fns: {}, info: [], terms: [], executed: [],
    isTrusted: false, infoChoice: 'Manage Workspace Trust' };
  const vs = makeVscode(log);
  const doc = { languageId: 'nyathon', isUntitled: false, isDirty: false, fileName: '/x/a.nya',
    getText: () => 'purr(1)', lineAt: () => ({ text: 'purr(1)' }) };
  vs.window.activeTextEditor = { document: doc, selection: { isEmpty: true, active: { line: 0 } } };
  const { ext, restore } = loadExtension(vs);
  try {
    await ext.activate({ subscriptions: [] });
    for (const id of ['nyathon.runFile', 'nyathon.runSelection', 'nyathon.openRepl']) await log.fns[id]();
    await new Promise((r) => setImmediate(r));
    assert.strictEqual(log.info.length, 3);
    assert.match(log.info[0], /not trusted/);
    assert.deepStrictEqual(log.terms, []);
    assert.deepStrictEqual(log.executed, ['workbench.trust.manage', 'workbench.trust.manage', 'workbench.trust.manage']);
    ext.deactivate();
  } finally {
    restore();
  }
});

test('package.json supports untrusted folders in limited mode and restricts interpreterPath', () => {
  const pkg = require('../package.json');
  const u = pkg.capabilities.untrustedWorkspaces;
  assert.strictEqual(u.supported, 'limited');
  assert.deepStrictEqual(u.restrictedConfigurations, ['nyathon.interpreterPath']);
  assert.ok(u.description.length > 0);
});
