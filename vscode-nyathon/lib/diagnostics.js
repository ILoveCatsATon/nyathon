// Pure logic for turning `--error-format=json` output into editor ranges.
'use strict';

function parseRecords(stderrText) {
  const out = [];
  for (const raw of String(stderrText).split(/\r?\n/)) {
    const line = raw.trim();
    if (!line.startsWith('{')) continue;
    try {
      const rec = JSON.parse(line);
      if (rec && typeof rec === 'object' && typeof rec.line === 'number') out.push(rec);
    } catch (_e) {
      // not a record
    }
  }
  return out;
}

// 1-based code-point column -> 0-based UTF-16 column.
function codePointColToUtf16(lineText, col) {
  const text = lineText || '';
  let units = 0;
  let cps = 0;
  const target = Math.max(0, col - 1);
  while (cps < target && units < text.length) {
    const cp = text.codePointAt(units);
    units += cp > 0xffff ? 2 : 1;
    cps += 1;
  }
  return Math.min(units, text.length);
}

// getLineText takes a 0-based line number.
function toRanges(records, getLineText) {
  return records.map((r) => {
    const line0 = Math.max(0, r.line - 1);
    const text = getLineText(line0) || '';
    const startCol = codePointColToUtf16(text, r.col);
    const endCol = Math.max(startCol, codePointColToUtf16(text, r.col + Math.max(1, r.span || 1)));
    const message = r.hint ? `${r.message}\n\n${r.hint}` : r.message;
    return { line0, startCol, endCol, message, severity: r.severity, stage: r.stage };
  });
}

function mergeWithPrevious(prev, next) {
  if (next.length > 0 && next.every((e) => e.stage === 'lex')) {
    const lexLines = new Set(next.map((e) => e.line0));
    return next.concat((prev || []).filter((e) => e.stage !== 'lex' && !lexLines.has(e.line0)));
  }
  return next;
}

module.exports = { parseRecords, codePointColToUtf16, toRanges, mergeWithPrevious };
