// Finds the nyathon executable. No `vscode` here.
'use strict';
const path = require('node:path');

function resolveInterpreter({ setting, env, existsSync, which }) {
  if (setting && setting.trim() !== '') {
    const s = setting.trim();
    return existsSync(s) ? s : null; // a bad setting is reported, not silently replaced
  }
  const onPath = which('nyathon');
  if (onPath && existsSync(onPath)) return onPath;
  if (env && env.LOCALAPPDATA) {
    const p = path.win32.join(env.LOCALAPPDATA, 'Nyathon', 'nyathon.exe');
    if (existsSync(p)) return p;
  }
  return null;
}

module.exports = { resolveInterpreter };
