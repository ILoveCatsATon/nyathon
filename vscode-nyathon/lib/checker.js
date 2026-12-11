// Result shapes: {ok:true,records:[]}, {ok:false,records}, {cancelled}, {timedOut}, and
// {ok:false,records:[],unusable:true} when the exe could not run or failed without any record.
// Runs `nyathon --check - --error-format=json` for a document. No `vscode` here.
'use strict';
const { parseRecords } = require('./diagnostics');

function createChecker({ spawn, setTimeout: setT, clearTimeout: clearT, timeoutMs = 5000 }) {
  const running = new Map(); // docKey -> {child, finish}

  function check(docKey, text, fileName, exe) {
    cancel(docKey);
    return new Promise((resolve) => {
      let done = false;
      let stderr = '';
      let timer = null;
      let child;
      const finish = (result) => {
        if (done) return;
        done = true;
        if (timer) clearT(timer);
        const cur = running.get(docKey);
        if (cur && cur.child === child) running.delete(docKey);
        resolve(result);
      };
      try {
        child = spawn(exe, ['--check', '-', '--stdin-name', fileName, '--error-format=json'], { windowsHide: true });
      } catch (_e) {
        finish({ records: [], ok: false, unusable: true });
        return;
      }
      running.set(docKey, { child, finish });
      timer = setT(() => {
        try { child.kill(); } catch (_e) { /* already gone */ }
        finish({ timedOut: true });
      }, timeoutMs);
      if (child.stderr) {
        if (child.stderr.setEncoding) child.stderr.setEncoding('utf8');
        child.stderr.on('data', (d) => { stderr += d; });
      }
      if (child.stdout) child.stdout.on('data', () => {});
      child.on('error', () => finish({ records: [], ok: false, unusable: true }));
      child.on('close', (code) => {
        if (code === 0) finish({ records: [], ok: true });
        else {
          const records = parseRecords(stderr);
          // No records on a failure: the interpreter is missing or too old for --check -.
          finish({ records, ok: false, unusable: records.length === 0 });
        }
      });
      if (child.stdin) {
        if (child.stdin.on) child.stdin.on('error', () => {});
        child.stdin.end(text);
      }
    });
  }

  function cancel(docKey) {
    const cur = running.get(docKey);
    if (!cur) return;
    running.delete(docKey);
    try { cur.child.kill(); } catch (_e) { /* already gone */ }
    cur.finish({ cancelled: true });
  }

  function dispose() {
    for (const key of Array.from(running.keys())) cancel(key);
  }

  return { check, cancel, dispose };
}

// One pending timer per key; the last call wins. Timer functions are injectable.
function debounce(fn, ms, timers, setT = setTimeout, clearT = clearTimeout) {
  return (key, ...args) => {
    const old = timers.get(key);
    if (old) clearT(old);
    const t = setT(() => {
      timers.delete(key);
      fn(...args);
    }, ms);
    timers.set(key, t);
  };
}

module.exports = { createChecker, debounce };
