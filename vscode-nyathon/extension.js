// Nyathon extension: run commands, live error checking, hover and completion.
// The logic lives in lib/ (no `vscode` there); this file only glues it to VS Code.
'use strict';
const vscode = require('vscode');
const fs = require('node:fs');
const os = require('node:os');
const path = require('node:path');
const { spawn, spawnSync } = require('node:child_process');
const diagnostics = require('./lib/diagnostics');
const { createChecker, debounce } = require('./lib/checker');
const { resolveInterpreter } = require('./lib/interpreter');
const helpdata = require('./lib/helpdata');
const terminal = require('./lib/terminal');

let checker = null;
let help = null;
let warned = false;
let exeCache = null; // {exe, at}: the `where` lookup is slow, so it is done once (null results expire)
const MISSING_TTL_MS = 30000;
let tmpSelection = null;
const lastLists = new Map(); // uri string -> merged list
const timers = new Map();

function cfg() { return vscode.workspace.getConfiguration('nyathon'); }

function which(name) {
  const cmd = process.platform === 'win32' ? 'where' : 'which';
  try {
    const r = spawnSync(cmd, [name], { encoding: 'utf8', timeout: 3000, windowsHide: true });
    if (r.status === 0) return r.stdout.split(/\r?\n/).find((l) => l.trim()) || null;
  } catch (_e) { /* not found */ }
  return null;
}

function interpreter() {
  const now = Date.now();
  if (exeCache && (exeCache.exe || now - exeCache.at < MISSING_TTL_MS)) return exeCache.exe;
  const exe = resolveInterpreter({
    setting: cfg().get('interpreterPath', ''),
    env: process.env,
    existsSync: fs.existsSync,
    which,
  });
  exeCache = { exe, at: now };
  return exe;
}

function warnMissing(message) {
  if (warned) return;
  warned = true;
  Promise.resolve(vscode.window.showWarningMessage(
    message || 'Nyathon was not found. Install it, or set its path in the settings.', 'Open Settings'))
    .then((choice) => {
      if (choice === 'Open Settings') {
        return vscode.commands.executeCommand('workbench.action.openSettings', 'nyathon.interpreterPath');
      }
      return undefined;
    });
}

// In a folder VS Code has not trusted, highlighting and `--check` (which never runs code) stay on,
// but nothing runs. Returns true when running is allowed.
function trustedOrAsk() {
  if (vscode.workspace.isTrusted !== false) return true;
  Promise.resolve(vscode.window.showInformationMessage(
    'Nyathon does not run code in a folder you have not trusted. Trust this folder to run it.',
    'Manage Workspace Trust'))
    .then((choice) => {
      if (choice === 'Manage Workspace Trust') return vscode.commands.executeCommand('workbench.trust.manage');
      return undefined;
    });
  return false;
}

function loadHelpOnce() {
  help = null;
  const exe = interpreter();
  if (!exe) return;
  try {
    const r = spawnSync(exe, ['--help-json'], { encoding: 'utf8', timeout: 5000, maxBuffer: 16 * 1024 * 1024, input: '', windowsHide: true });
    if (r.status === 0) help = helpdata.loadHelp(JSON.parse(r.stdout));
  } catch (_e) {
    help = null; // hover and completion stay off silently
  }
}

function toDiagnostic(e) {
  const sev = e.severity === 'note' ? vscode.DiagnosticSeverity.Information : vscode.DiagnosticSeverity.Error;
  const d = new vscode.Diagnostic(new vscode.Range(e.line0, e.startCol, e.line0, e.endCol), e.message, sev);
  d.source = 'nyathon';
  return d;
}

async function runCheck(doc, collection) {
  if (doc.languageId !== 'nyathon') return;
  const exe = interpreter();
  if (!exe) { warnMissing(); return; }
  const key = doc.uri.toString();
  const res = await checker.check(key, doc.getText(), path.basename(doc.fileName || 'untitled.nya'), exe);
  if (res.cancelled || res.timedOut) return;
  if (!vscode.workspace.textDocuments.some((d) => d.uri.toString() === key)) return; // closed meanwhile
  if (res.unusable) {
    // The exe is missing or too old for `--check -`. Keep the old squiggles.
    warnMissing(`The nyathon at ${exe} is missing or too old (it needs version 0.6.0). Update it or set its path.`);
    return;
  }
  if (res.ok || res.records.length === 0) {
    lastLists.delete(key);
    collection.set(doc.uri, []);
    return;
  }
  const next = diagnostics.toRanges(res.records, (n) => (n < doc.lineCount ? doc.lineAt(n).text : ''));
  const merged = diagnostics.mergeWithPrevious(lastLists.get(key) || [], next);
  lastLists.set(key, merged);
  collection.set(doc.uri, merged.map(toDiagnostic));
}

function getTerminal(name, cwd) {
  const found = vscode.window.terminals.find((t) => t.name === name);
  return found || vscode.window.createTerminal({ name, cwd });
}

function sendRun(file, cwd) {
  const exe = interpreter();
  if (!exe) { warnMissing(); return; }
  const term = getTerminal('Nyathon', cwd);
  term.show();
  term.sendText(terminal.runInFolderLine(exe, file, cwd, terminal.shellKindOf(vscode.env.shell)));
}

function activate(context) {
  checker = createChecker({ spawn, setTimeout, clearTimeout });
  const collection = vscode.languages.createDiagnosticCollection('nyathon');
  context.subscriptions.push(collection);
  loadHelpOnce();

  const delayedCheck = (doc) => {
    const ms = Number(cfg().get('checkDelay', 500));
    debounce((d) => runCheck(d, collection), ms, timers)(doc.uri.toString(), doc);
  };

  context.subscriptions.push(
    vscode.commands.registerCommand('nyathon.runFile', async () => {
      const ed = vscode.window.activeTextEditor;
      if (!ed || ed.document.languageId !== 'nyathon') return;
      if (!trustedOrAsk()) return;
      let doc = ed.document;
      if (doc.isUntitled || doc.isDirty) {
        await doc.save();
        // Saving an untitled document replaces it with a new one: use the saved document.
        if (doc.isUntitled) {
          const now = vscode.window.activeTextEditor;
          doc = now ? now.document : null;
        }
      }
      if (!doc || doc.isUntitled) return; // Save As was cancelled
      sendRun(doc.fileName, path.dirname(doc.fileName));
    }),
    vscode.commands.registerCommand('nyathon.runSelection', () => {
      const ed = vscode.window.activeTextEditor;
      if (!ed) return;
      if (!trustedOrAsk()) return;
      const sel = ed.selection;
      const text = sel && !sel.isEmpty ? ed.document.getText(sel) : ed.document.lineAt(sel ? sel.active.line : 0).text;
      const tmp = path.join(os.tmpdir(), `nyathon-selection-${process.pid}.nya`);
      fs.writeFileSync(tmp, text + '\n');
      tmpSelection = tmp;
      sendRun(tmp, ed.document.fileName ? path.dirname(ed.document.fileName) : undefined);
    }),
    vscode.commands.registerCommand('nyathon.checkFile', async () => {
      const ed = vscode.window.activeTextEditor;
      if (ed) await runCheck(ed.document, collection);
      await vscode.commands.executeCommand('workbench.actions.view.problems');
    }),
    vscode.commands.registerCommand('nyathon.openRepl', () => {
      if (!trustedOrAsk()) return;
      const exe = interpreter();
      if (!exe) { warnMissing(); return; }
      const t = vscode.window.createTerminal({ name: 'Nyathon REPL', shellPath: exe });
      t.show();
    }),
    vscode.languages.registerHoverProvider('nyathon', {
      provideHover(doc, pos) {
        if (!help) return undefined;
        const r = helpdata.hoverFor(help, doc.lineAt(pos.line).text, pos.character);
        if (!r) return undefined;
        const md = new vscode.MarkdownString();
        if (r.sig) md.appendCodeblock(r.sig, 'nyathon');
        for (const part of helpdata.hoverParts(r.text)) {
          if (part.kind === 'code') md.appendCodeblock(part.text, 'nyathon');
          else md.appendText(part.text + '\n\n');
        }
        return new vscode.Hover(md);
      },
    }),
    vscode.languages.registerCompletionItemProvider('nyathon', {
      provideCompletionItems(doc, pos) {
        if (!help) return undefined;
        const prefix = doc.lineAt(pos.line).text.slice(0, pos.character);
        return helpdata.completionsFor(help, prefix).map((c) => {
          const item = new vscode.CompletionItem(c.label);
          item.detail = c.detail;
          item.documentation = c.doc;
          return item;
        });
      },
    }, '.'),
    vscode.workspace.onDidOpenTextDocument((d) => runCheck(d, collection)),
    vscode.workspace.onDidChangeTextDocument((e) => {
      if (cfg().get('checkWhileTyping', true)) delayedCheck(e.document);
    }),
    vscode.workspace.onDidSaveTextDocument((d) => {
      if (cfg().get('checkOnSave', true)) runCheck(d, collection);
    }),
    vscode.workspace.onDidCloseTextDocument((d) => {
      const key = d.uri.toString();
      const pending = timers.get(key);
      if (pending) { clearTimeout(pending); timers.delete(key); }
      checker.cancel(key);
      lastLists.delete(key);
      collection.delete(d.uri);
    }),
    vscode.workspace.onDidChangeConfiguration((e) => {
      if (e.affectsConfiguration('nyathon.interpreterPath')) { warned = false; exeCache = null; loadHelpOnce(); }
    }),
  );
  // Granting trust can switch on the folder's own interpreterPath: look the interpreter up again.
  if (vscode.workspace.onDidGrantWorkspaceTrust) {
    context.subscriptions.push(vscode.workspace.onDidGrantWorkspaceTrust(() => {
      warned = false; exeCache = null; loadHelpOnce();
    }));
  }

  for (const d of vscode.workspace.textDocuments) runCheck(d, collection);
}

function deactivate() {
  if (checker) checker.dispose();
  if (tmpSelection) {
    try { if (fs.existsSync(tmpSelection)) fs.unlinkSync(tmpSelection); } catch (_e) { /* best effort */ }
    tmpSelection = null;
  }
}

module.exports = { activate, deactivate, _setCheckerForTest(c) { checker = c; } };
