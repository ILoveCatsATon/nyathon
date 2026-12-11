// Hover and completion data built from `nyathon --help-json`. No `vscode` here.
'use strict';

function firstSentence(text) {
  const t = String(text || '').replace(/\s+/g, ' ').trim();
  const m = /^(.*?[.!?])(\s|$)/.exec(t);
  return m ? m[1] : t;
}

function loadHelp(json) {
  const entries = new Map();
  for (const e of json.entries || []) entries.set(e.key, e);
  return { keywords: json.keywords || [], modules: json.modules || [], entries };
}

const IDENT = /[A-Za-z0-9_]/;

// The dotted identifier under col0, cut at the end of the cursor's segment.
function dottedAt(lineText, col0) {
  let start = col0;
  while (start > 0 && (IDENT.test(lineText[start - 1]) || lineText[start - 1] === '.')) start -= 1;
  let end = col0;
  while (end < lineText.length && IDENT.test(lineText[end])) end += 1;
  const word = lineText.slice(start, end);
  if (!/^[A-Za-z_][A-Za-z0-9_]*(\.[A-Za-z_][A-Za-z0-9_]*)*$/.test(word)) return null;
  return word;
}

function hoverFor(help, lineText, col0) {
  const word = dottedAt(lineText, col0);
  if (!word) return null;
  let e = help.entries.get(word);
  if (!e && !word.includes('.')) e = help.entries.get('topic:' + word);
  if (!e) return null;
  return { sig: e.sig || null, text: e.text || '' };
}

function completionsFor(help, linePrefix) {
  const dot = /([A-Za-z_][A-Za-z0-9_]*)\.[A-Za-z0-9_]*$/.exec(linePrefix);
  const out = [];
  if (dot) {
    const mod = dot[1] + '.';
    for (const [key, e] of help.entries) {
      if (key.startsWith(mod) && !key.slice(mod.length).includes('.')) {
        out.push({ label: key.slice(mod.length), detail: e.sig || key, doc: firstSentence(e.text) });
      }
    }
    return out;
  }
  // One item per label. Keywords first, then modules (a module is a module, never a function),
  // then builtins. Habit topics (topic:def ...) are hover-only.
  const seen = new Set();
  const add = (label, detail, doc) => {
    if (seen.has(label)) return;
    seen.add(label);
    out.push({ label, detail, doc });
  };
  for (const k of help.keywords) {
    const e = help.entries.get('topic:' + k);
    add(k, 'keyword', e ? firstSentence(e.text) : '');
  }
  for (const m of help.modules) {
    const e = help.entries.get(m);
    add(m, 'module', e ? firstSentence(e.text) : '');
  }
  for (const [key, e] of help.entries) {
    if (!key.includes('.') && !key.startsWith('topic:')) add(key, e.sig || key, firstSentence(e.text));
  }
  return out;
}

// Splits help text into prose and code parts: a line starting "nya> " or "... " starts a code
// part, which goes on through the output lines that follow it until a blank line.
function hoverParts(text) {
  const parts = [];
  let cur = null;
  for (const line of String(text || '').split(/\r?\n/)) {
    const isInput = line.startsWith('nya> ') || line.startsWith('... ') || line === '...';
    if (isInput || (cur && cur.kind === 'code' && line.trim() !== '')) {
      if (!cur || cur.kind !== 'code') { cur = { kind: 'code', lines: [] }; parts.push(cur); }
      cur.lines.push(line);
    } else if (cur && cur.kind === 'prose') {
      cur.lines.push(line);
    } else {
      cur = { kind: 'prose', lines: [line] };
      parts.push(cur);
    }
  }
  return parts
    .map((p) => ({ kind: p.kind, text: p.lines.join('\n').replace(/^\n+|\n+$/g, '') }))
    .filter((p) => p.text !== '');
}

module.exports = { loadHelp, hoverFor, completionsFor, firstSentence, hoverParts };
