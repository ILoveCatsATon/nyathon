// Shell quoting for the terminal commands. No `vscode` here.
'use strict';

function quoteForShell(p, shellKind) {
  if (shellKind === 'pwsh') return "'" + p.replace(/'/g, "''") + "'";
  if (shellKind === 'cmd') return '"' + p + '"';
  return "'" + p.replace(/'/g, "'\\''") + "'";
}

function runCommandLine(exe, file, shellKind) {
  const e = quoteForShell(exe, shellKind);
  const f = quoteForShell(file, shellKind);
  return shellKind === 'pwsh' ? `& ${e} ${f}` : `${e} ${f}`;
}

// The same, but first moves the (possibly reused) terminal into `cwd`, so relative paths work.
function runInFolderLine(exe, file, cwd, shellKind) {
  const run = runCommandLine(exe, file, shellKind);
  if (!cwd) return run;
  const d = quoteForShell(cwd, shellKind);
  if (shellKind === 'pwsh') return `Set-Location -LiteralPath ${d}; ${run}`;
  if (shellKind === 'cmd') return `cd /d ${d} && ${run}`;
  return `cd ${d} && ${run}`;
}

function shellKindOf(shellPath) {
  const s = String(shellPath || '').toLowerCase();
  if (s.includes('pwsh') || s.includes('powershell')) return 'pwsh';
  if (/(^|[\\/])cmd(\.exe)?$/.test(s)) return 'cmd';
  return 'posix';
}

module.exports = { quoteForShell, runCommandLine, runInFolderLine, shellKindOf };
