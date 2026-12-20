# Nyathon build script (Windows). Usage: .\build.ps1 [build|test|clean|release|prof]
#   build    compiles build\nyathon.exe and build\runner.exe; warnings print but do not stop the build
#   test     the same with -Werror (warnings are errors), then runs the whole suite; -Jobs N runs the golden cases as N parallel shards (N=0: min(8, cores-2); default 1 = one after the other)
#   prof     compiles build-prof\nyathon.exe: the normal flags plus -pg, not stripped, never touches build\ (see bench\README.md)
#   release  runs tools\release.ps1 (builds the zips; -Dev and -OutDir are passed on, see that script)
# -BuildDir X -ExeOnly (with build) compiles only nyathon.exe into folder X; tools\release.ps1 uses this.
param([string]$Target = "build", [string]$BuildDir = "build", [switch]$ExeOnly, [switch]$Dev, [string]$OutDir = "", [int]$Jobs = 1)

$ErrorActionPreference = "Stop"
Set-Location $PSScriptRoot

$Cflags = @("-std=c11", "-Wall", "-Wextra", "-Wpedantic", "-Wno-unused-parameter", "-O2", "-flto", "-flto-partition=one", "-g", "-Isrc", "-Itests/unit")
$Libs = @("-lkernel32", "-lshell32", "-lm", "-lbcrypt", "-ladvapi32", "-luserenv", "-luser32", "-lgdi32")
$Build = $BuildDir

function Invoke-Gcc {
    param([string[]]$GccArgs)
    $prev = $ErrorActionPreference
    $ErrorActionPreference = "Continue"
    & gcc @GccArgs 2>&1 | ForEach-Object { "$_" }
    $code = $LASTEXITCODE
    $ErrorActionPreference = $prev
    if ($code -ne 0) { throw "gcc failed: gcc $($GccArgs -join ' ')" }
}

# Every src/*.c except main.c and the other OS's platform file, plus src/modules/*.c and src/help/*.c.
function Get-LibSources {
    Get-ChildItem src -Filter *.c -ErrorAction SilentlyContinue |
        Where-Object { $_.Name -ne "main.c" -and $_.Name -ne "platform_posix.c" } |
        ForEach-Object { "src/$($_.Name)" }
    Get-ChildItem src/modules -Filter *.c -ErrorAction SilentlyContinue |
        ForEach-Object { "src/modules/$($_.Name)" }
    Get-ChildItem src/help -Filter *.c -ErrorAction SilentlyContinue |
        ForEach-Object { "src/help/$($_.Name)" }
}

function Build-All {
    New-Item -ItemType Directory -Force $Build | Out-Null
    # The release exe (-ExeOnly, used by tools\release.ps1) carries no debug info (so no build folder path) and is stripped.
    if ($ExeOnly) { $script:Cflags = @($Cflags | Where-Object { $_ -ne "-g" }) + @("-s") }
    $lib = @(Get-LibSources)
    Invoke-Gcc (@($Cflags) + @("src/main.c") + $lib + @("-o", "$Build/nyathon.exe") + $Libs)
    if ($ExeOnly) { Write-Host "built $Build/nyathon.exe"; return }
    Invoke-Gcc (@($Cflags) + @("tests/runner.c", "tests/runner_util.c", "tests/runner_docs.c", "-o", "$Build/runner.exe"))
    Write-Host "built $Build/nyathon.exe and $Build/runner.exe"
}

# Profiling build: the normal flags plus -pg, no -s, only nyathon.exe, in build-prof (never build\).
function Build-Prof {
    $script:Cflags = @($Cflags) + @("-pg")
    $dir = "build-prof"
    New-Item -ItemType Directory -Force $dir | Out-Null
    $lib = @(Get-LibSources)
    Invoke-Gcc (@($Cflags) + @("src/main.c") + $lib + @("-o", "$dir/nyathon.exe") + $Libs)
    Write-Host "built $dir/nyathon.exe (-pg)"
}

# Runs gcc command lines in parallel, at most $Workers at a time (opt-in unit-test builds, build.ps1 test -Jobs N).
# $Items: objects with Name and Args (gcc arguments). Returns the Names that failed, after printing their gcc output.
function Invoke-GccPool {
    param([object[]]$Items, [int]$Workers)
    $work = Join-Path ([IO.Path]::GetTempPath()) ("nya_gcc_" + [Guid]::NewGuid().ToString("N").Substring(0, 8))
    New-Item -ItemType Directory -Path $work | Out-Null
    $nul = Join-Path $work "stdin.txt"
    [IO.File]::WriteAllBytes($nul, [byte[]]@())
    $failed = @()
    try {
        $running = @()
        $i = 0
        while ($i -lt $Items.Count -or $running.Count -gt 0) {
            while ($i -lt $Items.Count -and $running.Count -lt $Workers) {
                $o = Join-Path $work "$i.out"; $e = Join-Path $work "$i.err"
                $p = Start-Process -FilePath gcc -ArgumentList @($Items[$i].Args | ForEach-Object { if ($_ -match '\s') { "`"$_`"" } else { $_ } }) -NoNewWindow -PassThru `
                    -RedirectStandardInput $nul -RedirectStandardOutput $o -RedirectStandardError $e
                $null = $p.Handle
                $running += [pscustomobject]@{ P = $p; Item = $Items[$i]; Out = $o; Err = $e }
                $i++
            }
            Start-Sleep -Milliseconds 100
            $still = @()
            foreach ($r in $running) {
                if ($r.P.HasExited) {
                    if ($r.P.ExitCode -ne 0) {
                        $failed += $r.Item.Name
                        Write-Host "gcc failed for $($r.Item.Name):"
                        Write-Host ([IO.File]::ReadAllText($r.Out) + [IO.File]::ReadAllText($r.Err))
                    }
                } else { $still += $r }
            }
            $running = $still
        }
    } finally {
        Remove-Item -Recurse -Force $work -ErrorAction SilentlyContinue
    }
    return $failed
}

function Test-All {
    $script:Cflags = @($Cflags) + @("-Werror")   # warnings stop the build for the tests only
    Build-All
    $lib = @(Get-LibSources)
    $unitFailed = $false
    if ($Jobs -eq 1) {
        foreach ($t in Get-ChildItem tests/unit -Filter "test_*.c") {
            $exe = "$Build/$($t.BaseName).exe"
            Invoke-Gcc (@($Cflags) + @("tests/unit/$($t.Name)") + $lib + @("-o", $exe) + $Libs)
            & $exe
            if ($LASTEXITCODE -ne 0) { $unitFailed = $true }
        }
    } else {
        # Opt-in: compile every library source once (same flags) into build/unitobj, then compile+link each unit
        # test against those objects, both steps in parallel. No unit test includes a library .c file or changes
        # how library sources compile, so objects are safe. The test programs still run one after the other.
        $unitClock = [Diagnostics.Stopwatch]::StartNew()
        $workers = $Jobs
        if ($workers -le 0) { $workers = [Math]::Max(1, [Math]::Min(8, [Environment]::ProcessorCount - 2)) }
        $objDir = "$Build/unitobj"
        New-Item -ItemType Directory -Force $objDir | Out-Null
        $objs = @(); $items = @()
        foreach ($s in $lib) {
            $o = "$objDir/" + ($s -replace '[/\\]', '_') + ".o"
            $objs += $o
            $items += [pscustomobject]@{ Name = $s; Args = (@($Cflags) + @("-c", $s, "-o", $o)) }
        }
        $bad = @(Invoke-GccPool $items $workers)
        $tests = @(Get-ChildItem tests/unit -Filter "test_*.c")
        if ($bad.Count -gt 0) { $unitFailed = $true } else {
            $items = @()
            foreach ($t in $tests) {
                $items += [pscustomobject]@{ Name = "tests/unit/$($t.Name)"; Args = (@($Cflags) + @("tests/unit/$($t.Name)") + $objs + @("-o", "$Build/$($t.BaseName).exe") + $Libs) }
            }
            $bad = @(Invoke-GccPool $items $workers)
            if ($bad.Count -gt 0) { $unitFailed = $true }
            Write-Host ("unit tests built in parallel: {0:N0} s" -f $unitClock.Elapsed.TotalSeconds)
            foreach ($t in $tests) {
                if ($bad -contains "tests/unit/$($t.Name)") { continue }
                & "$Build/$($t.BaseName).exe"
                if ($LASTEXITCODE -ne 0) { $unitFailed = $true }
            }
        }
    }
    if ($Jobs -eq 1) {
        & "$Build/runner.exe" "$Build/nyathon.exe" "tests/cases"
    } else {
        # Opt-in: the same golden cases as disjoint parallel shards, results merged (tools/test_parallel.ps1).
        & powershell -NoProfile -ExecutionPolicy Bypass -File tools/test_parallel.ps1 -Jobs $Jobs -Exe "$Build/nyathon.exe" -Runner "$Build/runner.exe" -Cases "tests/cases"
    }
    $runnerCode = $LASTEXITCODE
    # Runner self-check: platform skip markers (expects exit 1, exact summary, BAD-ONLY line).
    $selfOut = & "$Build/runner.exe" "$Build/nyathon.exe" "tests/runner_test" --engines tree | Out-String
    $selfCode = $LASTEXITCODE
    if ($selfCode -eq 1 -and $selfOut -match "(?m)^2 passed, 1 failed, 0 pending, 1 skipped\s*$" -and $selfOut -match "(?m)^BAD-ONLY area/bad") {
        Write-Host "runner self-check: ok"
    } else {
        Write-Host "runner self-check: FAILED"; Write-Host $selfOut
        $runnerCode = 1
    }
    # Docs self-check: in tests/runner_docs_test 5 files pass and 8 files fail once each (13 passed, 8 failed),
    # the hang is killed after 10 s, and the program that writes made.txt leaves nothing behind.
    $docsSelfOut = & "$Build/runner.exe" "$Build/nyathon.exe" --docs "tests/runner_docs_test" --engines tree | Out-String
    $docsSelfCode = $LASTEXITCODE
    $docsSelfOk = $docsSelfCode -eq 1 -and $docsSelfOut -match "(?m)^docs: 13 passed, 8 failed, 0 skipped\s*$" -and $docsSelfOut -notmatch "(?m)^reference:"
    foreach ($bad in @("bad_tag", "orphan_output", "wrong_output", "hang", "tag_typo_output", "indented_fence", "tilde_fence", "capital_tag")) {
        if ([regex]::Matches($docsSelfOut, "(?m)^FAIL \S*/$bad\.md:\d+ ").Count -ne 1) { $docsSelfOk = $false }
    }
    # "nicode" stands for the file "u-umlaut" + nicode.md (this script stays ASCII)
    foreach ($good in @("ok", "crlf", "utf8", "writes_file", "nicode")) {
        if ($docsSelfOut -match "(?m)^FAIL \S*$good\.md") { $docsSelfOk = $false }
    }
    if ((Test-Path "made.txt") -or (Test-Path "tests/runner_docs_test/made.txt") -or (Test-Path "$Build/made.txt")) { $docsSelfOk = $false }
    if ($docsSelfOk) {
        Write-Host "docs self-check: ok"
    } else {
        Write-Host "docs self-check: FAILED"; Write-Host $docsSelfOut
        $runnerCode = 1
    }
    # The real docs: every Markdown block under docs/ runs, and docs/reference/library equals --help-markdown.
    & "$Build/runner.exe" "$Build/nyathon.exe" --docs docs docs/reference/library
    if ($LASTEXITCODE -ne 0) { $runnerCode = 1 }
    # VS Code extension tests: only when node is installed.
    $vscodeCode = 0
    if (Get-Command node -ErrorAction SilentlyContinue) {
        & node --test "vscode-nyathon/test/*.test.js"
        if ($LASTEXITCODE -ne 0) { $vscodeCode = 1 }
        & powershell -NoProfile -ExecutionPolicy Bypass -File vscode-nyathon/test/package_test.ps1
        if ($LASTEXITCODE -ne 0) { $vscodeCode = 1 }
    } else {
        Write-Host "vscode tests: SKIPPED (node not found)"
    }
    # Installer test (sandbox registry keys and a temp prefix only).
    & powershell -NoProfile -ExecutionPolicy Bypass -File tests/install/test_install.ps1
    $installCode = $LASTEXITCODE
    # Release zip test: tools\release.ps1 -Dev, unpack, install.cmd into a sandbox, uninstall (temp folders and sandbox keys only).
    & powershell -NoProfile -ExecutionPolicy Bypass -File tests/install/test_zip.ps1
    $zipCode = $LASTEXITCODE
    if ($unitFailed -or $runnerCode -ne 0 -or $installCode -ne 0 -or $zipCode -ne 0 -or $vscodeCode -ne 0) { exit 1 }
}

switch ($Target) {
    "build" { Build-All }
    "test"  { Test-All }
    "prof"  { Build-Prof }
    "release" {
        $relArgs = @()
        if ($Dev) { $relArgs += "-Dev" }
        if ($OutDir -ne "") { $relArgs += @("-OutDir", $OutDir) }
        & powershell -NoProfile -ExecutionPolicy Bypass -File tools/release.ps1 @relArgs
        exit $LASTEXITCODE
    }
    "clean" { if (Test-Path "build") { Remove-Item -Recurse -Force "build" } }
    default { Write-Error "unknown target '$Target' (use build, test, clean, release or prof)"; exit 64 }
}
