# Sandbox test for install.ps1. Never touches the real HKCU:\Environment or HKCU:\Software\Classes.
$ErrorActionPreference = "Stop"
$root = Split-Path (Split-Path $PSScriptRoot -Parent) -Parent
$sandbox = "HKCU:\Software\NyathonTest"
$classes = "$sandbox\Classes"
$envKey = "$sandbox\Environment"
$prefix = Join-Path ([IO.Path]::GetTempPath()) ("nyathon_install_test_" + [guid]::NewGuid().ToString("N").Substring(0, 8))
$failed = $null

function Assert-That([bool]$cond, [string]$msg) {
    if (-not $cond -and -not $script:failed) { $script:failed = $msg; throw "assertion failed: $msg" }
}
function Run-Install([string[]]$extra) {
    $out = & powershell -NoProfile -ExecutionPolicy Bypass -File (Join-Path $root "install.ps1") -Prefix $prefix -ClassesKey $classes -EnvKey $envKey @extra 2>&1
    if ($LASTEXITCODE -ne 0) { throw "install.ps1 exited $LASTEXITCODE`: $($out -join ' ')" }
}
function Run-InstallCode([string[]]$extra, [string]$pre = $prefix) {
    $ErrorActionPreference = "Continue"
    $out = & powershell -NoProfile -ExecutionPolicy Bypass -File (Join-Path $root "install.ps1") -Prefix $pre -ClassesKey $classes -EnvKey $envKey @extra 2>&1
    [pscustomobject]@{ Code = $LASTEXITCODE; Text = ($out | Out-String) }
}
function Get-RawPath { (Get-Item $envKey).GetValue("Path", $null, "DoNotExpandEnvironmentNames") }

try {
    if (Test-Path $sandbox) { Remove-Item -Recurse -Force $sandbox }
    New-Item -Path $envKey -Force | Out-Null
    New-Item -Path $classes -Force | Out-Null
    New-ItemProperty -Path $envKey -Name Path -Value "C:\keep" -PropertyType ExpandString | Out-Null

    Run-Install @()
    Assert-That (Test-Path "$prefix\nyathon.exe") "nyathon.exe exists in Prefix"
    Assert-That (Test-Path "$prefix\nyathon.ico") "nyathon.ico exists in Prefix"
    Assert-That (Test-Path "$prefix\lib") "lib folder exists in Prefix"
    Assert-That ((Get-RawPath) -eq "C:\keep;$prefix") "sandbox Path is C:\keep;<Prefix> (got '$(Get-RawPath)')"
    $pe = (Get-Item $envKey).GetValue("PATHEXT")
    Assert-That ($pe -and $pe.EndsWith(";.NYA")) "sandbox PATHEXT ends with ;.NYA (got '$pe')"
    $sysPe = (Get-Item "HKLM:\SYSTEM\CurrentControlSet\Control\Session Manager\Environment").GetValue("PATHEXT")
    Assert-That ($pe -eq "$sysPe;.NYA") "PATHEXT is system PATHEXT plus ;.NYA"
    Assert-That ((Get-Item "$classes\.nya").GetValue("") -eq "Nyathon.File") ".nya maps to Nyathon.File"
    Assert-That ((Get-Item "$classes\.nya").GetValue("Content Type") -eq "text/x-nyathon") ".nya content type"
    Assert-That ((Get-Item "$classes\Nyathon.File").GetValue("") -eq "Nyathon Program") "Nyathon.File description"
    Assert-That ((Get-Item "$classes\Nyathon.File\DefaultIcon").GetValue("") -eq "`"$prefix\nyathon.ico`",0") "DefaultIcon value"
    $want = "`"$prefix\nyathon.exe`" --pause-on-exit `"%1`" %*"
    Assert-That ((Get-Item "$classes\Nyathon.File\shell\open\command").GetValue("") -eq $want) "open command value"

    Run-Install @()
    $parts = (Get-RawPath) -split ";" | Where-Object { $_ -eq $prefix }
    Assert-That (@($parts).Count -eq 1) "Path has exactly one <Prefix> after a second install"
    Assert-That ((Get-Item $envKey).GetValue("PATHEXT") -eq $pe) "PATHEXT unchanged after a second install"

    Run-Install @("-Uninstall")
    Assert-That ((Get-RawPath) -eq "C:\keep") "sandbox Path is C:\keep after uninstall (got '$(Get-RawPath)')"
    Assert-That ($null -eq (Get-Item $envKey).GetValue("PATHEXT")) "no PATHEXT value after uninstall"
    Assert-That (-not (Test-Path "$classes\.nya")) ".nya key removed"
    Assert-That (-not (Test-Path "$classes\Nyathon.File")) "Nyathon.File key removed"
    Assert-That (-not (Test-Path $prefix)) "Prefix removed"

    # user files and foreign registry entries survive an uninstall
    Run-Install @()
    Assert-That (Test-Path "$prefix\.nyathon-install") "install wrote the marker"
    Set-Content "$prefix\lib\mine.nya" "keep me"
    Set-Content "$prefix\notes.txt" "keep me too"
    New-Item -Path "$classes\.nya\OpenWithProgids" -Force | Out-Null
    Run-Install @("-Uninstall")
    Assert-That (Test-Path "$prefix\lib\mine.nya") "user file in lib survives uninstall"
    Assert-That (Test-Path "$prefix\notes.txt") "user file in Prefix survives uninstall"
    Assert-That (-not (Test-Path "$prefix\nyathon.exe")) "nyathon.exe removed even when user files remain"
    Assert-That (-not (Test-Path "$prefix\.nyathon-install")) "marker removed"
    Assert-That (Test-Path "$classes\.nya\OpenWithProgids") "pre-existing .nya\OpenWithProgids subkey survives uninstall"
    Assert-That ($null -eq (Get-Item "$classes\.nya").GetValue("")) ".nya default value removed"
    Remove-Item -Recurse -Force $prefix
    Remove-Item -Recurse -Force "$classes\.nya"

    # uninstall refuses a folder without the marker
    New-Item -ItemType Directory -Force "$prefix\lib" | Out-Null
    Set-Content "$prefix\lib\precious.txt" "precious"
    Set-Content "$prefix\nyathon.exe" "not ours"
    Assert-That ((Run-InstallCode @("-Uninstall")).Code -ne 0) "uninstall without marker fails"
    Assert-That ((Get-Content "$prefix\lib\precious.txt") -eq "precious") "files survive a refused uninstall"
    Assert-That (Test-Path "$prefix\nyathon.exe") "nyathon.exe survives a refused uninstall"
    Remove-Item -Recurse -Force $prefix

    # drive root, home and its ancestors are refused (and would be refused anyway: no marker)
    $out = Run-InstallCode @("-Uninstall") ([IO.Path]::GetPathRoot($prefix))
    Assert-That ($out.Code -ne 0 -and ($out.Text -match "drive root")) "drive-root prefix refused (got: $($out.Text))"
    $out = Run-InstallCode @("-Uninstall") $env:USERPROFILE
    Assert-That ($out.Code -ne 0 -and ($out.Text -match "user folder")) "USERPROFILE prefix refused (got: $($out.Text))"
    $out = Run-InstallCode @("-Uninstall") (Split-Path $env:USERPROFILE -Parent)
    Assert-That ($out.Code -ne 0 -and ($out.Text -match "parent of your user folder")) "parent of USERPROFILE refused (got: $($out.Text))"
    Assert-That (Test-Path $env:USERPROFILE) "USERPROFILE still exists"
}
catch {
    if (-not $failed) { $failed = "$_ at line $($_.InvocationInfo.ScriptLineNumber)" }
}
finally {
    if (Test-Path $sandbox) { Remove-Item -Recurse -Force $sandbox }
    if (Test-Path $prefix) { Remove-Item -Recurse -Force $prefix }
}
if ($failed) { Write-Host "install test: FAIL - $failed"; exit 1 }
Write-Host "install test: PASS"
exit 0
