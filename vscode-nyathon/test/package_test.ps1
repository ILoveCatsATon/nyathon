# Builds the .vsix into a fresh temp folder and checks what is inside. Exit 0 = pass.
$ErrorActionPreference = 'Stop'
Add-Type -AssemblyName System.IO.Compression.FileSystem
$here = Split-Path -Parent $MyInvocation.MyCommand.Path
$tmp = Join-Path ([System.IO.Path]::GetTempPath()) ("nya_vsix_" + [guid]::NewGuid().ToString('N'))
New-Item -ItemType Directory -Path $tmp | Out-Null
$failed = 0
function Check($ok, $what) {
    if ($ok) { Write-Host "  ok   $what" } else { Write-Host "  FAIL $what"; $script:failed++ }
}
try {
    & powershell -NoProfile -ExecutionPolicy Bypass -File (Join-Path $here '..\package.ps1') -OutDir $tmp | Out-Null
    $vsix = Join-Path $tmp 'vscode-nyathon-1.0.0.vsix'
    Check (Test-Path $vsix) 'vscode-nyathon-1.0.0.vsix was written'
    if (Test-Path $vsix) {
        $zip = [System.IO.Compression.ZipFile]::OpenRead($vsix)
        try {
            $names = @($zip.Entries | ForEach-Object { $_.FullName })
            foreach ($want in 'extension.vsixmanifest', '[Content_Types].xml', 'extension/package.json',
                              'extension/syntaxes/nyathon.tmLanguage.json') {
                Check ($names -contains $want) "contains $want"
            }
            Check (@($names | Where-Object { $_ -like 'extension/test/*' -or $_ -like '*\*' }).Count -eq 0) 'no test files and no backslash names'
            $entry = $zip.GetEntry('extension.vsixmanifest')
            $r = New-Object System.IO.StreamReader($entry.Open())
            $xml = $r.ReadToEnd(); $r.Close()
            Check ($xml -match 'Version="1.0.0"') 'manifest has Version="1.0.0"'
            Check ($xml -match 'Id="vscode-nyathon"' -and $xml -match 'Publisher="nyathon"') 'manifest identity'
        } finally { $zip.Dispose() }
    }
} finally {
    if (Test-Path $tmp) { Remove-Item -Recurse -Force $tmp }
}
if ($failed -gt 0) { Write-Host "package test: $failed failed"; exit 1 }
Write-Host 'package test: passed'
exit 0
