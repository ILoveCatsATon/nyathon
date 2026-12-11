'use strict';
const test = require('node:test');
const assert = require('node:assert');
const t = require('../lib/terminal');

test('pwsh doubles single quotes and uses the call operator', () => {
  assert.strictEqual(t.quoteForShell("C:\\a b\\it's.nya", 'pwsh'), "'C:\\a b\\it''s.nya'");
  assert.strictEqual(t.runCommandLine('C:\\N\\nyathon.exe', "C:\\a b\\it's.nya", 'pwsh'),
    "& 'C:\\N\\nyathon.exe' 'C:\\a b\\it''s.nya'");
});
test('cmd uses double quotes', () => {
  assert.strictEqual(t.quoteForShell('C:\\a b\\x.nya', 'cmd'), '"C:\\a b\\x.nya"');
  assert.strictEqual(t.runCommandLine('n.exe', 'C:\\a b\\x.nya', 'cmd'), '"n.exe" "C:\\a b\\x.nya"');
});
test('posix uses single quotes with the quote escape', () => {
  assert.strictEqual(t.quoteForShell("/a b/it's.nya", 'posix'), "'/a b/it'\\''s.nya'");
  assert.strictEqual(t.runCommandLine('/bin/nyathon', '/a b/x.nya', 'posix'), "'/bin/nyathon' '/a b/x.nya'");
});
test('shellKindOf', () => {
  assert.strictEqual(t.shellKindOf('C:\\Program Files\\PowerShell\\7\\pwsh.exe'), 'pwsh');
  assert.strictEqual(t.shellKindOf('C:\\Windows\\System32\\WindowsPowerShell\\v1.0\\powershell.exe'), 'pwsh');
  assert.strictEqual(t.shellKindOf('C:\\Windows\\System32\\cmd.exe'), 'cmd');
  assert.strictEqual(t.shellKindOf('/bin/bash'), 'posix');
  assert.strictEqual(t.shellKindOf(undefined), 'posix');
});
test('runInFolderLine moves into the folder first, quoted per shell', () => {
  assert.strictEqual(t.runInFolderLine('C:\\N\\n.exe', 'C:\\a b\\x.nya', 'C:\\a b', 'pwsh'),
    "Set-Location -LiteralPath 'C:\\a b'; & 'C:\\N\\n.exe' 'C:\\a b\\x.nya'");
  assert.strictEqual(t.runInFolderLine('n.exe', 'C:\\a b\\x.nya', 'C:\\a b', 'cmd'),
    'cd /d "C:\\a b" && "n.exe" "C:\\a b\\x.nya"');
  assert.strictEqual(t.runInFolderLine('/bin/n', "/it's/x.nya", "/it's", 'posix'),
    "cd '/it'\\''s' && '/bin/n' '/it'\\''s/x.nya'");
  assert.strictEqual(t.runInFolderLine('/bin/n', '/a/x.nya', undefined, 'posix'), "'/bin/n' '/a/x.nya'");
});
