# Release zip test: builds the package with tools\release.ps1 -Dev (it compiles the exe with the release flags), unpacks it the way a user would
# (into a folder with a non-ASCII letter, an apostrophe and spaces), installs with install.cmd into a temp
# prefix and a SANDBOX registry (never the real HKCU:\Environment or HKCU:\Software\Classes), runs the
# installed exe with no msys64 on PATH, uninstalls, and checks nothing was left behind.
# It also checks that a real (non -Dev) release refuses a tree with uncommitted changes, using a throwaway
# `git clone --local` in a temp folder (the real repository is never modified).
# This file is ASCII on purpose: the non-ASCII letter is built from its code point.
$ErrorActionPreference = "Stop"
$root = Split-Path (Split-Path $PSScriptRoot -Parent) -Parent
$sandbox = "HKCU:\Software\NyathonZipTest"
$classes = "$sandbox\Classes"
$envKey = "$sandbox\Environment"
$tmpRoot = Join-Path ([IO.Path]::GetTempPath()) ("nyathon_zip_test_" + [guid]::NewGuid().ToString("N").Substring(0, 8))
$prefix = Join-Path $tmpRoot "prefix"
$downloads = Join-Path $tmpRoot ("Zo" + [char]0xEB + "'s Downloads")
$unpacked = Join-Path $downloads "nyathon 1.0"
$cloneDir = Join-Path $tmpRoot "clone"
$failed = $null
$releaseDir = $null
Add-Type -AssemblyName System.IO.Compression
Add-Type -AssemblyName System.IO.Compression.FileSystem

function Assert-That([bool]$cond, [string]$msg) {
    if (-not $cond -and -not $script:failed) { $script:failed = $msg; throw "assertion failed: $msg" }
}
# Runs a program with stdin closed (like NUL), no window, optional extra environment; returns code and text.
function Run-Proc([string]$file, [string]$argLine, [hashtable]$env = @{}, [string]$cwd = $root) {
    $psi = New-Object Diagnostics.ProcessStartInfo
    $psi.FileName = $file
    $psi.Arguments = $argLine
    $psi.WorkingDirectory = $cwd
    $psi.UseShellExecute = $false
    $psi.CreateNoWindow = $true
    $psi.RedirectStandardInput = $true
    $psi.RedirectStandardOutput = $true
    $psi.RedirectStandardError = $true
    foreach ($k in $env.Keys) {
        if ($null -eq $env[$k]) { $psi.EnvironmentVariables.Remove($k) } else { $psi.EnvironmentVariables[$k] = $env[$k] }
    }
    $p = [Diagnostics.Process]::Start($psi)
    $p.StandardInput.Close()
    $so = $p.StandardOutput.ReadToEndAsync()
    $se = $p.StandardError.ReadToEndAsync()
    if (-not $p.WaitForExit(240000)) { try { $p.Kill() } catch {}; throw "timed out: $file $argLine" }
    [pscustomobject]@{ Code = $p.ExitCode; Text = ($so.Result + $se.Result) }
}
function Run-PS([string]$scriptPath, [string]$extra, [string]$cwd = $root) {
    Run-Proc "powershell.exe" "-NoProfile -ExecutionPolicy Bypass -File `"$scriptPath`" $extra" @{} $cwd
}
function Run-InstallCmd([string]$extra) {
    $cmd = Join-Path $unpacked "install.cmd"
    $line = "/c `"`"$cmd`" -Prefix `"$prefix`" -ClassesKey `"$classes`" -EnvKey `"$envKey`" $extra`""
    Run-Proc $env:ComSpec $line @{ NYATHON_NO_PAUSE = "1" } $unpacked
}
function Get-RawPath { (Get-Item $envKey).GetValue("Path", $null, "DoNotExpandEnvironmentNames") }
function Git-Status { (& git -C $root status --porcelain) -join "`n" }
function Git-Worktrees { (& git -C $root worktree list) -join "`n" }
$noMsysPath = (($env:Path -split ";") | Where-Object { $_ -ne "" -and $_ -notmatch "(?i)msys64" }) -join ";"

try {
    New-Item -ItemType Directory $tmpRoot | Out-Null
    $statusBefore = Git-Status
    $worktreesBefore = Git-Worktrees
    $header = Get-Content -LiteralPath (Join-Path $root "src\common.h") -Raw
    Assert-That ($header -match '#define\s+NYA_VERSION\s+"([^"]+)"') "NYA_VERSION found in src\common.h"
    $version = $Matches[1]
    $extVersion = (Get-Content -LiteralPath (Join-Path $root "vscode-nyathon\package.json") -Raw | ConvertFrom-Json).version

    # 1. Build the package (-Dev: compiles the exe like a release does, but skips the tree checks; writes to a fresh temp folder).
    $r = Run-PS (Join-Path $root "tools\release.ps1") "-Dev"
    Assert-That ($r.Code -eq 0) "release.ps1 -Dev exits 0 (got $($r.Code): $($r.Text))"
    Assert-That ($r.Text -match "(?m)^output folder: (.+?)\s*$") "release.ps1 -Dev prints its output folder"
    $releaseDir = $Matches[1]
    Assert-That ($releaseDir.StartsWith([IO.Path]::GetTempPath(), [StringComparison]::OrdinalIgnoreCase)) "the -Dev folder is under the temp folder ($releaseDir)"
    $winZip = Join-Path $releaseDir "nyathon-$version-windows-x64.zip"
    $srcZip = Join-Path $releaseDir "nyathon-$version-source.zip"
    Assert-That (Test-Path -LiteralPath $winZip) "windows zip exists"
    Assert-That (Test-Path -LiteralPath $srcZip) "source zip exists"
    Assert-That (@(Get-ChildItem -LiteralPath $releaseDir -Force).Count -eq 3) "the output folder holds exactly 2 zips and SHA256SUMS.txt (work folder cleaned up)"

    # 2. The zip's file list.
    $zf = [IO.Compression.ZipFile]::OpenRead($winZip)
    try { $names = @($zf.Entries | ForEach-Object { $_.FullName }) } finally { $zf.Dispose() }
    $top = "nyathon-$version/"
    Assert-That (@($names | Where-Object { -not $_.StartsWith($top) }).Count -eq 0) "every entry is under $top"
    Assert-That (@($names | Where-Object { $_.Contains("\") }).Count -eq 0) "entry names use forward slashes"
    $topNames = @($names | ForEach-Object { ($_.Substring($top.Length) -split "/")[0] } | Sort-Object -Unique)
    $wantTop = @("nyathon.exe", "nyathon.ico", "install.ps1", "install.cmd", "README.md", "LICENSE", "STATUS.md", "docs", "examples", "vscode-nyathon-$extVersion.vsix") | Sort-Object
    Assert-That (($topNames -join "|") -eq ($wantTop -join "|")) "top-level contents are exactly [$($wantTop -join ', ')] (got [$($topNames -join ', ')])"
    Assert-That (@($names | Where-Object { $_ -like "${top}docs/superpowers*" -or $_ -like "${top}docs/design*" }).Count -eq 0) "docs has no local planning folders"
    Assert-That (@($names | Where-Object { $_ -like "${top}docs/CHECKPOINT.md" }).Count -eq 0) "docs\CHECKPOINT.md (a local, untracked file) is not in the Windows zip"
    Assert-That ($names -contains "${top}docs/README.md") "docs\README.md is included"
    Assert-That (@($names | Where-Object { $_ -like "${top}docs/reference/*" }).Count -gt 0) "docs\reference is included"
    Assert-That (@($names | Where-Object { $_ -like "${top}docs/tutorial/*" }).Count -gt 0) "docs\tutorial is included"
    $exampleCount = @(Get-ChildItem -LiteralPath (Join-Path $root "examples") -Recurse -File).Count
    Assert-That (@($names | Where-Object { $_ -like "${top}examples/*" }).Count -eq $exampleCount) "examples is copied whole ($exampleCount files)"
    Assert-That ($names -contains "${top}examples/hello.nya") "examples\hello.nya is included"

    $zf = [IO.Compression.ZipFile]::OpenRead($srcZip)
    try { $srcNames = @($zf.Entries | ForEach-Object { $_.FullName }) } finally { $zf.Dispose() }
    Assert-That (@($srcNames | Where-Object { $_ -like "*/docs/CHECKPOINT.md" -or $_ -like "*/docs/superpowers*" -or $_ -like "*/docs/design*" }).Count -eq 0) "the source zip has no local planning notes"
    Assert-That ($srcNames -contains "nyathon-$version-source/Makefile") "source zip has the Makefile"
    Assert-That ($srcNames -contains "nyathon-$version-source/src/main.c") "source zip has src/main.c"
    Assert-That (@($srcNames | Where-Object { $_ -like "*/build/*" }).Count -eq 0) "source zip has no build output"

    # 3. SHA256SUMS.txt matches both zips.
    $sums = @(Get-Content -LiteralPath (Join-Path $releaseDir "SHA256SUMS.txt"))
    Assert-That ($sums.Count -eq 2) "SHA256SUMS.txt has 2 lines"
    foreach ($z in @($winZip, $srcZip)) {
        $want = (Get-FileHash -Algorithm SHA256 -LiteralPath $z).Hash.ToLower() + "  " + (Split-Path -Leaf $z)
        Assert-That ($sums -contains $want) "SHA256SUMS.txt matches $(Split-Path -Leaf $z)"
    }

    # 4. Unpack like a user: into "Zoe's Downloads\nyathon 1.0".
    New-Item -ItemType Directory $downloads | Out-Null
    [IO.Compression.ZipFile]::ExtractToDirectory($winZip, $downloads)
    Rename-Item -LiteralPath (Join-Path $downloads "nyathon-$version") -NewName "nyathon 1.0"
    Assert-That (Test-Path -LiteralPath (Join-Path $unpacked "install.cmd")) "install.cmd unpacked"
    # The packaged exe has no debug info: it must not contain this repository's folder path (either slash form).
    $exeText = [Text.Encoding]::GetEncoding(28591).GetString([IO.File]::ReadAllBytes((Join-Path $unpacked "nyathon.exe")))
    foreach ($form in @($root, $root.Replace("\", "/"))) {
        Assert-That ($exeText.IndexOf($form, [StringComparison]::OrdinalIgnoreCase) -lt 0) "the packaged nyathon.exe does not contain the repo path '$form'"
    }
    $exeText = $null

    # 5. Install twice, with sandbox registry keys.
    if (Test-Path $sandbox) { Remove-Item -Recurse -Force $sandbox }
    New-Item -Path $envKey -Force | Out-Null
    New-Item -Path $classes -Force | Out-Null
    New-ItemProperty -Path $envKey -Name Path -Value "C:\keep" -PropertyType ExpandString | Out-Null
    $r = Run-InstallCmd ""
    Assert-That ($r.Code -eq 0 -and $r.Text -match "Nyathon installed") "install.cmd (first run) succeeds (code $($r.Code): $($r.Text))"
    $r = Run-InstallCmd ""
    Assert-That ($r.Code -eq 0 -and $r.Text -match "Nyathon installed") "install.cmd (second run) succeeds (code $($r.Code): $($r.Text))"
    # Typed in PowerShell (`.\install.cmd`), cmd also starts as `cmd.exe /c "...install.cmd" ...`, like a double-click;
    # it must still not pause (found in a manual check of rc1). Stdin is closed, so a pause would not hang, only print.
    $cmdPath = Join-Path $unpacked "install.cmd"
    $psLine = "-NoProfile -Command `"& \`"$cmdPath\`" -Prefix \`"$prefix\`" -ClassesKey \`"$classes\`" -EnvKey \`"$envKey\`"`""
    # Windows' own folders first on PATH, as on a normal machine (Git's Unix `find` must not decide anything).
    $winFirst = "$env:SystemRoot\System32;$env:SystemRoot;$env:SystemRoot\System32\WindowsPowerShell\v1.0;$env:Path"
    $r = Run-Proc "powershell.exe" $psLine @{ NYATHON_NO_PAUSE = $null; Path = $winFirst } $unpacked
    Assert-That ($r.Code -eq 0 -and $r.Text -match "Nyathon installed") "install.cmd typed in PowerShell succeeds (code $($r.Code): $($r.Text))"
    Assert-That ($r.Text -notmatch "Press any key") "install.cmd typed in PowerShell does not pause (got: $($r.Text))"
    Assert-That (Test-Path -LiteralPath "$prefix\nyathon.exe") "nyathon.exe installed"
    Assert-That (Test-Path -LiteralPath "$prefix\nyathon.ico") "nyathon.ico installed"
    Assert-That ((Get-RawPath) -eq "C:\keep;$prefix") "sandbox Path is C:\keep;<prefix> once (got '$(Get-RawPath)')"
    Assert-That ((Get-Item "$classes\.nya").GetValue("") -eq "Nyathon.File") ".nya registered in the sandbox"

    # 6. Run the installed exe with every msys64 entry removed from the child's PATH (this process's PATH is untouched).
    $exe = Join-Path $prefix "nyathon.exe"
    $r = Run-Proc $exe "--version" @{ Path = $noMsysPath }
    Assert-That ($r.Code -eq 0 -and $r.Text -match "^Nyathon $([regex]::Escape($version))\s*$") "installed exe --version prints 'Nyathon $version' (code $($r.Code): $($r.Text))"
    $hello = Join-Path $unpacked "examples\hello.nya"
    $r = Run-Proc $exe "`"$hello`"" @{ Path = $noMsysPath }
    Assert-That ($r.Code -eq 0 -and $r.Text -match "Hello, Mochi!") "installed exe runs examples\hello.nya (code $($r.Code): $($r.Text))"

    # 7. Uninstall; the prefix and the sandbox entries are gone.
    $r = Run-InstallCmd "-Uninstall"
    Assert-That ($r.Code -eq 0 -and $r.Text -match "Nyathon uninstalled") "install.cmd -Uninstall succeeds (code $($r.Code): $($r.Text))"
    Assert-That (-not (Test-Path -LiteralPath $prefix)) "prefix removed"
    Assert-That ((Get-RawPath) -eq "C:\keep") "sandbox Path back to C:\keep"
    Assert-That ($null -eq (Get-Item $envKey).GetValue("PATHEXT")) "no PATHEXT value after uninstall"
    Assert-That (-not (Test-Path "$classes\.nya")) ".nya key removed"
    Assert-That (-not (Test-Path "$classes\Nyathon.File")) "Nyathon.File key removed"

    # 7b. install.cmd alone (opened from inside the zip, install.ps1 missing) says what to do and exits 1.
    $lone = Join-Path $tmpRoot "lone"
    New-Item -ItemType Directory $lone | Out-Null
    Copy-Item -LiteralPath (Join-Path $unpacked "install.cmd") (Join-Path $lone "install.cmd")
    $r = Run-Proc $env:ComSpec "/c `"`"$lone\install.cmd`"`"" @{ NYATHON_NO_PAUSE = "1" } $lone
    Assert-That ($r.Code -eq 1) "install.cmd without install.ps1 exits 1 (got $($r.Code): $($r.Text))"
    Assert-That ($r.Text -match "Extract the whole zip first" -and $r.Text -match "Extract All") "install.cmd without install.ps1 says to extract the whole zip (got: $($r.Text))"
    Assert-That ($r.Text -notmatch "(?i)parameter|exception") "install.cmd without install.ps1 shows no raw PowerShell error (got: $($r.Text))"

    # 7c. An output folder that holds zips of another version is refused (nothing deleted, nothing built).
    $oldDir = Join-Path $tmpRoot "olderzips"
    New-Item -ItemType Directory $oldDir | Out-Null
    $oldZip = Join-Path $oldDir "nyathon-0.0.1-windows-x64.zip"
    Set-Content -LiteralPath $oldZip -Value "fake"
    $r = Run-PS (Join-Path $root "tools\release.ps1") "-Dev -OutDir `"$oldDir`""
    Assert-That ($r.Code -ne 0) "release.ps1 into a folder with an older version's zip exits non-zero"
    Assert-That ($r.Text -match "another version" -and $r.Text -match "nyathon-0\.0\.1-windows-x64\.zip" -and $r.Text -match "Move them aside") "the refusal names the old zip and says to move it aside (got: $($r.Text))"
    Assert-That (Test-Path -LiteralPath $oldZip) "the old zip was not deleted"
    Assert-That (@(Get-ChildItem -LiteralPath $oldDir -Force).Count -eq 1) "the refused release wrote nothing into the folder"
    # A pre-release zip of the SAME number (1.0.0-rc1 next to 1.0.0) is another version too.
    Remove-Item -LiteralPath $oldZip -Force
    $rcZip = Join-Path $oldDir "nyathon-$version-rc1-windows-x64.zip"
    Set-Content -LiteralPath $rcZip -Value "fake"
    $r = Run-PS (Join-Path $root "tools\release.ps1") "-Dev -OutDir `"$oldDir`""
    Assert-That ($r.Code -ne 0) "release.ps1 into a folder with an rc zip of the same number exits non-zero"
    Assert-That ($r.Text -match "another version" -and $r.Text -match [regex]::Escape("nyathon-$version-rc1-windows-x64.zip")) "the refusal names the rc zip (got: $($r.Text))"
    Assert-That (Test-Path -LiteralPath $rcZip) "the rc zip was not deleted"

    # 8. A real release refuses a tree with an uncommitted change (throwaway clone; stops before any build).
    $r = Run-Proc "git.exe" "clone --local --quiet `"$root`" `"$cloneDir`""
    Assert-That ($r.Code -eq 0) "git clone --local works ($($r.Text))"
    Add-Content -LiteralPath (Join-Path $cloneDir "README.md") -Value "uncommitted change"
    $r = Run-PS (Join-Path $cloneDir "tools\release.ps1") "" $cloneDir
    Assert-That ($r.Code -ne 0) "release.ps1 on a dirty tree exits non-zero"
    Assert-That ($r.Text -match "uncommitted changes" -and $r.Text -match "README\.md") "the refusal names the uncommitted change (got: $($r.Text))"
    Assert-That (-not (Test-Path -LiteralPath (Join-Path $cloneDir "build"))) "the refused release built nothing"

    # 8a. A real release also refuses an untracked file under src\ (it would be compiled in but missing from the source zip).
    $r = Run-Proc "git.exe" "checkout -- README.md" @{} $cloneDir
    Assert-That ($r.Code -eq 0) "git checkout of the clone's README works ($($r.Text))"
    $strayC = Join-Path $cloneDir "src\zz_untracked_stray.c"
    Set-Content -LiteralPath $strayC -Value "int zz_untracked_stray;"
    $r = Run-PS (Join-Path $cloneDir "tools\release.ps1") "" $cloneDir
    Assert-That ($r.Code -ne 0) "release.ps1 with an untracked src file exits non-zero"
    Assert-That ($r.Text -match "untracked" -and $r.Text -match "zz_untracked_stray\.c") "the refusal names the untracked src file (got: $($r.Text))"
    Assert-That (-not (Test-Path -LiteralPath (Join-Path $cloneDir "build"))) "the refused release built nothing (untracked src)"
    Remove-Item -LiteralPath $strayC -Force

    # 8b. Untracked files never ship: put uniquely named ones in docs\ and examples\ of the THROWAWAY clone (never the real
    # tree), build a second -Dev package from the clone, look.
    $stray = "zz_untracked_" + [guid]::NewGuid().ToString("N").Substring(0, 8)
    $strayFiles = @((Join-Path $cloneDir "docs\$stray.md"), (Join-Path $cloneDir "examples\$stray.nya"))
    $rel2 = Join-Path $tmpRoot "rel2"
    try {
        foreach ($f in $strayFiles) { Set-Content -LiteralPath $f -Value "stray" }
        $r = Run-PS (Join-Path $cloneDir "tools\release.ps1") "-Dev -OutDir `"$rel2`"" $cloneDir
        Assert-That ($r.Code -eq 0) "second release.ps1 -Dev exits 0 ($($r.Text))"
        $zf = [IO.Compression.ZipFile]::OpenRead((Join-Path $rel2 "nyathon-$version-windows-x64.zip"))
        try { $names2 = @($zf.Entries | ForEach-Object { $_.FullName }) } finally { $zf.Dispose() }
        Assert-That (@($names2 | Where-Object { $_ -like "*$stray*" }).Count -eq 0) "untracked files in docs and examples are not in the zip"
        Assert-That ($names2 -contains "${top}examples/hello.nya") "the tracked examples are still in the zip"
    } finally {
        foreach ($f in $strayFiles) { if ((Split-Path -Leaf $f) -like "zz_untracked_*" -and (Test-Path -LiteralPath $f)) { Remove-Item -LiteralPath $f -Force } }
    }

    # 9. The real repository is unchanged.
    Assert-That ((Git-Status) -eq $statusBefore) "git status --porcelain of the repo is unchanged"
    Assert-That ((Git-Worktrees) -eq $worktreesBefore) "git worktree list of the repo is unchanged"
}
catch {
    if (-not $failed) { $failed = "$_ at line $($_.InvocationInfo.ScriptLineNumber)" }
}
finally {
    # Only things this script created: the sandbox key, its own temp folder, and the -Dev output folder it was told about.
    if (Test-Path $sandbox) { Remove-Item -Recurse -Force $sandbox }
    if ($tmpRoot -like "*nyathon_zip_test_*" -and (Test-Path -LiteralPath $tmpRoot)) { Remove-Item -Recurse -Force -LiteralPath $tmpRoot }
    if ($releaseDir -and (Split-Path -Leaf $releaseDir) -like "nyathon_release_*" -and (Test-Path -LiteralPath $releaseDir)) {
        Remove-Item -Recurse -Force -LiteralPath $releaseDir
    }
}
if ($failed) { Write-Host "zip test: FAIL - $failed"; exit 1 }
Write-Host "zip test: PASS"
exit 0
