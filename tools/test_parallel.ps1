# Runs the golden cases as parallel shards and merges the results (opt-in; build.ps1 test -Jobs N calls this).
#   tools\test_parallel.ps1 [-Jobs N] [-Exe build\nyathon.exe] [-Runner build\runner.exe] [-Cases tests\cases] [-Out FILE]
# Starts N copies of `runner --shard K/N` (K = 0..N-1) from the repo folder, each with stdin and stdout
# redirected (no windows), then prints every non-PASS line, the merged summary line and exits 1 when any shard
# failed. The split is made by the runner (tests\runner.c, shard_of_areas): areas are disjoint, every case
# runs in exactly one shard, and the areas that write files stay together in shard 0. -Out keeps the full
# merged output (every PASS line too) so two runs can be diffed after sorting. -Jobs 0 (the default here)
# means min(8, cores - 2).
param([int]$Jobs = 0, [string]$Exe = "build/nyathon.exe", [string]$Runner = "build/runner.exe",
      [string]$Cases = "tests/cases", [string]$Out = "")

$ErrorActionPreference = "Stop"
Set-Location (Split-Path $PSScriptRoot -Parent)

if ($Jobs -le 0) {
    $cores = [Environment]::ProcessorCount
    $Jobs = [Math]::Max(1, [Math]::Min(8, $cores - 2))
}
$work = Join-Path ([IO.Path]::GetTempPath()) ("nya_shards_" + [Guid]::NewGuid().ToString("N").Substring(0, 8))
New-Item -ItemType Directory -Path $work | Out-Null
try {
    $nul = Join-Path $work "stdin.txt"
    [IO.File]::WriteAllBytes($nul, [byte[]]@())
    $procs = @()
    for ($k = 0; $k -lt $Jobs; $k++) {
        $o = Join-Path $work "shard$k.out"
        $e = Join-Path $work "shard$k.err"
        $p = Start-Process -FilePath $Runner -ArgumentList @($Exe, $Cases, "--shard", "$k/$Jobs") -NoNewWindow -PassThru `
            -RedirectStandardInput $nul -RedirectStandardOutput $o -RedirectStandardError $e
        $null = $p.Handle   # keeps the exit code readable after the process ends
        $procs += $p
    }
    $passed = 0; $failed = 0; $pending = 0; $skipped = 0; $bad = $false
    $all = New-Object System.Text.StringBuilder
    for ($k = 0; $k -lt $Jobs; $k++) {
        $procs[$k].WaitForExit()
        $o = Join-Path $work "shard$k.out"
        $e = Join-Path $work "shard$k.err"
        $text = [IO.File]::ReadAllText($o, [Text.Encoding]::UTF8)
        $err = [IO.File]::ReadAllText($e, [Text.Encoding]::UTF8)
        $null = $all.Append($text)
        $summary = $false; $sf = 0
        foreach ($line in ($text -split "`r?`n")) {
            if ($line -match '^(\d+) passed, (\d+) failed, (\d+) pending, (\d+) skipped\s*$') {
                $passed += [int]$Matches[1]; $failed += [int]$Matches[2]; $sf = [int]$Matches[2]
                $pending += [int]$Matches[3]; $skipped += [int]$Matches[4]
                $summary = $true
            } elseif ($line -ne "" -and -not $line.StartsWith("PASS ")) {
                Write-Host $line
            }
        }
        if ($err.Trim() -ne "") { Write-Host "shard $k stderr: $err" }
        $code = $procs[$k].ExitCode
        if (-not $summary -or ($code -ne 0 -and $code -ne 1)) {
            Write-Host "shard ${k}/${Jobs}: runner error (exit $code, summary line: $summary)"
            $bad = $true
        }
        if (($code -eq 1) -ne ($sf -gt 0)) { $bad = $true }   # exit code and failure count must agree
    }
    # Cross-check against an independent count of the cases, made the way runner.c decides what a case is:
    # every Cases\<area>\NAME.nya; NAME.only of the other platform = skipped; any other .only word or a .needs
    # that is not "gui" = BAD (one failure, not run); NAME.pending = pending; the rest run four times (two engines, each plain and under --gc-stress).
    $expRun = 0; $expBad = 0; $expPend = 0; $expSkip = 0
    foreach ($area in Get-ChildItem $Cases -Directory) {
        foreach ($f in Get-ChildItem $area.FullName -Filter "*.nya" -File) {
            $base = $f.FullName.Substring(0, $f.FullName.Length - 4)
            if (Test-Path "$base.only") {
                $w = ([IO.File]::ReadAllText("$base.only")).Trim()
                if ($w -eq "posix") { $expSkip++; continue }
                if ($w -ne "windows") { $expBad++; continue }
            }
            if (Test-Path "$base.needs") {
                if (([IO.File]::ReadAllText("$base.needs")).Trim() -ne "gui") { $expBad++; continue }
            }
            if (Test-Path "$base.pending") { $expPend++; continue }
            $expRun++
        }
    }
    $expPF = 4 * $expRun + $expBad   # tree, tree+stress, vm, vm+stress
    if (($passed + $failed) -ne $expPF -or $pending -ne $expPend -or $skipped -ne $expSkip) {
        Write-Host "CROSS-CHECK FAILED: merged passed+failed=$($passed + $failed) pending=$pending skipped=$skipped, independent count passed+failed=$expPF pending=$expPend skipped=$expSkip"
        $bad = $true
    } else {
        Write-Host "cross-check: ok ($expRun cases x 4 + $expBad bad, $expPend pending, $expSkip skipped)"
    }
    $line = "$passed passed, $failed failed, $pending pending, $skipped skipped"
    if ($Out -ne "") { [IO.File]::WriteAllText($Out, $all.ToString() + $line + "`n", (New-Object Text.UTF8Encoding($false))) }
    Write-Host $line
    Write-Host "(parallel: $Jobs shards)"
    if ($bad -or $failed -ne 0) { exit 1 }
    exit 0
} finally {
    Remove-Item -Recurse -Force $work -ErrorAction SilentlyContinue
}
