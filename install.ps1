# Nyathon installer (Windows, per-user, no admin).
#   install.ps1                install
#   install.ps1 -Uninstall     remove exactly what install added
# -ClassesKey and -EnvKey exist so tests can use a sandbox registry; when either
# is non-default no system-wide notifications are sent. A custom -Prefix alone
# is a real install. Install writes a marker file (.nyathon-install) in the
# prefix, and uninstall refuses a folder without it, so it can never delete
# someone else's folder.
param(
    [string]$Prefix = (Join-Path $env:LOCALAPPDATA "Nyathon"),
    [string]$ClassesKey = "HKCU:\Software\Classes",
    [string]$EnvKey = "HKCU:\Environment",
    [switch]$Uninstall
)
$ErrorActionPreference = "Stop"
$Prefix = [IO.Path]::GetFullPath($Prefix)
$Prefix = if ($Prefix -eq [IO.Path]::GetPathRoot($Prefix)) { $Prefix } else { $Prefix.TrimEnd("\") }
$sandbox = ($ClassesKey -ne "HKCU:\Software\Classes") -or ($EnvKey -ne "HKCU:\Environment")
$markerName = ".nyathon-install"

function Test-UnsafePrefix([string]$p) {
    $t = $p.TrimEnd("\")
    if ($p -eq [IO.Path]::GetPathRoot($p)) { return "a drive root" }
    foreach ($home_ in @($env:USERPROFILE, $env:LOCALAPPDATA)) {
        if ([string]::IsNullOrEmpty($home_)) { continue }
        $h = [IO.Path]::GetFullPath($home_).TrimEnd("\")
        if ($t -ieq $h) { return "your user folder or local app data folder" }
        if ($home_ -eq $env:USERPROFILE -and $h.StartsWith($t + "\", [StringComparison]::OrdinalIgnoreCase)) {
            return "a parent of your user folder"
        }
    }
    return $null
}
$unsafe = Test-UnsafePrefix $Prefix
if ($unsafe) { throw "refusing to use '$Prefix' as the install folder: it is $unsafe. Pick a folder just for Nyathon." }
$sysEnvKey = "HKLM:\SYSTEM\CurrentControlSet\Control\Session Manager\Environment"

function Get-RegValue([string]$key, [string]$name) {
    if (-not (Test-Path -LiteralPath $key)) { return $null }
    (Get-Item -LiteralPath $key).GetValue($name, $null, "DoNotExpandEnvironmentNames")
}
function Set-RegValue([string]$key, [string]$name, [string]$value, [string]$type = "String") {
    if (-not (Test-Path -LiteralPath $key)) { New-Item -Path $key -Force | Out-Null }
    New-ItemProperty -LiteralPath $key -Name $name -Value $value -PropertyType $type -Force | Out-Null
}
function Set-DefaultValue([string]$key, [string]$value) {
    if (-not (Test-Path -LiteralPath $key)) { New-Item -Path $key -Force | Out-Null }
    Set-Item -LiteralPath $key -Value $value
}
function Get-DefaultValue([string]$key) {
    if (-not (Test-Path -LiteralPath $key)) { return $null }
    (Get-Item -LiteralPath $key).GetValue("")
}
function Same-Dir([string]$a, [string]$b) {
    $a.TrimEnd("\").Equals($b.TrimEnd("\"), [StringComparison]::OrdinalIgnoreCase)
}
function Split-List([string]$s) {
    if ([string]::IsNullOrEmpty($s)) { return @() }
    @($s -split ";" | Where-Object { $_ -ne "" })
}

function Send-Notifications {
    if ($sandbox) { return }
    try {
        Add-Type -Namespace Nya -Name Native -MemberDefinition @'
[System.Runtime.InteropServices.DllImport("user32.dll", SetLastError = true, CharSet = System.Runtime.InteropServices.CharSet.Auto)]
public static extern System.IntPtr SendMessageTimeout(System.IntPtr hWnd, uint Msg, System.UIntPtr wParam, string lParam, uint flags, uint timeout, out System.UIntPtr result);
[System.Runtime.InteropServices.DllImport("shell32.dll")]
public static extern void SHChangeNotify(int eventId, uint flags, System.IntPtr item1, System.IntPtr item2);
'@
        $r = [UIntPtr]::Zero
        [Nya.Native]::SendMessageTimeout([IntPtr]0xFFFF, 0x1A, [UIntPtr]::Zero, "Environment", 2, 5000, [ref]$r) | Out-Null
        [Nya.Native]::SHChangeNotify(0x08000000, 0, [IntPtr]::Zero, [IntPtr]::Zero)
        Write-Host "notified Explorer of the environment and file association changes"
    } catch {
        Write-Host "note: could not notify Explorer ($_); sign out and in to pick up changes"
    }
}

$sysPathExt = (Get-Item $sysEnvKey).GetValue("PATHEXT")

if (-not $Uninstall) {
    # In the release zip nyathon.exe and nyathon.ico sit beside this script; in a source checkout they are in build\ and assets\.
    $srcExe = @((Join-Path $PSScriptRoot "nyathon.exe"), (Join-Path $PSScriptRoot "build\nyathon.exe")) | Where-Object { Test-Path -LiteralPath $_ } | Select-Object -First 1
    $srcIco = @((Join-Path $PSScriptRoot "nyathon.ico"), (Join-Path $PSScriptRoot "assets\nyathon.ico")) | Where-Object { Test-Path -LiteralPath $_ } | Select-Object -First 1
    if (-not $srcExe) { throw "nyathon.exe not found beside install.ps1 or in build\; run build.ps1 first" }
    if (-not $srcIco) { throw "nyathon.ico not found beside install.ps1 or in assets\" }

    New-Item -ItemType Directory -Force (Join-Path $Prefix "lib") | Out-Null
    Set-Content -LiteralPath (Join-Path $Prefix $markerName) -Value "Nyathon install folder. Uninstall only removes what the installer put here." -Encoding ASCII
    Copy-Item -Force -LiteralPath $srcExe (Join-Path $Prefix "nyathon.exe")
    Copy-Item -Force -LiteralPath $srcIco (Join-Path $Prefix "nyathon.ico")
    Write-Host "copied nyathon.exe and nyathon.ico to $Prefix (lib folder created)"

    $path = Get-RegValue $EnvKey "Path"
    $entries = Split-List $path
    if (@($entries | Where-Object { Same-Dir $_ $Prefix }).Count -eq 0) {
        $new = (@($entries) + $Prefix) -join ";"
        Set-RegValue $EnvKey "Path" $new "ExpandString"
        Write-Host "added $Prefix to the user PATH"
    } else { Write-Host "user PATH already contains $Prefix" }

    $pe = Get-RegValue $EnvKey "PATHEXT"
    $base = if ($null -ne $pe -and $pe -ne "") { $pe } else { $sysPathExt }
    if (@(Split-List $base | Where-Object { $_ -ieq ".NYA" }).Count -eq 0) {
        Set-RegValue $EnvKey "PATHEXT" ($base.TrimEnd(";") + ";.NYA") "String"
        Write-Host "added .NYA to the user PATHEXT"
    } else { Write-Host "user PATHEXT already contains .NYA" }

    Set-DefaultValue "$ClassesKey\.nya" "Nyathon.File"
    Set-RegValue "$ClassesKey\.nya" "Content Type" "text/x-nyathon"
    Set-DefaultValue "$ClassesKey\Nyathon.File" "Nyathon Program"
    Set-DefaultValue "$ClassesKey\Nyathon.File\DefaultIcon" "`"$Prefix\nyathon.ico`",0"
    Set-DefaultValue "$ClassesKey\Nyathon.File\shell\open\command" "`"$Prefix\nyathon.exe`" --pause-on-exit `"%1`" %*"
    Write-Host "registered the .nya file type (Nyathon.File: icon and open command)"
    Send-Notifications
    Write-Host "Nyathon installed. Open a new terminal to use 'nyathon'."
}
else {
    if (-not (Test-Path -LiteralPath (Join-Path $Prefix $markerName))) {
        throw "refusing to uninstall: '$Prefix' has no $markerName marker, so Nyathon did not install it (nothing was changed)."
    }
    $path = Get-RegValue $EnvKey "Path"
    if ($null -ne $path) {
        $entries = Split-List $path
        $kept = @($entries | Where-Object { -not (Same-Dir $_ $Prefix) })
        if ($kept.Count -ne $entries.Count) {
            Set-RegValue $EnvKey "Path" ($kept -join ";") "ExpandString"
            Write-Host "removed $Prefix from the user PATH"
        } else { Write-Host "user PATH did not contain $Prefix" }
    }

    $pe = Get-RegValue $EnvKey "PATHEXT"
    if ($null -ne $pe) {
        $items = Split-List $pe
        $kept = @($items | Where-Object { $_ -ine ".NYA" })
        if ($kept.Count -ne $items.Count) {
            $newPe = $kept -join ";"
            if ($newPe -eq $sysPathExt -or $newPe -eq "") {
                Remove-ItemProperty -LiteralPath $EnvKey -Name "PATHEXT"
                Write-Host "removed .NYA from PATHEXT; the user value now equals the system one, so it was deleted"
            } else {
                Set-RegValue $EnvKey "PATHEXT" $newPe "String"
                Write-Host "removed .NYA from the user PATHEXT"
            }
        } else { Write-Host "user PATHEXT did not contain .NYA" }
    }

    if ((Get-DefaultValue "$ClassesKey\.nya") -eq "Nyathon.File") {
        $k = "$ClassesKey\.nya"
        $rk = [Microsoft.Win32.Registry]::CurrentUser.OpenSubKey(($k -replace '^HKCU:\\?', ''), $true)
        try { $rk.DeleteValue("", $false) } finally { $rk.Close() }
        if ((Get-RegValue $k "Content Type") -eq "text/x-nyathon") {
            Remove-ItemProperty -LiteralPath $k -Name "Content Type"
        }
        $item = Get-Item -LiteralPath $k
        if ($item.ValueCount -eq 0 -and $item.SubKeyCount -eq 0) {
            Remove-Item -LiteralPath $k -Force
            Write-Host "removed the .nya key"
        } else { Write-Host "removed our .nya values and left the key (it has other entries)" }
    } elseif (Test-Path -LiteralPath "$ClassesKey\.nya") {
        Write-Host "left the .nya key alone (it belongs to something else)"
    }
    if (Test-Path -LiteralPath "$ClassesKey\Nyathon.File") {
        Remove-Item -LiteralPath "$ClassesKey\Nyathon.File" -Recurse -Force
        Write-Host "removed the Nyathon.File key"
    }
    foreach ($n in @("nyathon.exe", "nyathon.ico", $markerName)) {
        Remove-Item -LiteralPath (Join-Path $Prefix $n) -Force -ErrorAction SilentlyContinue
    }
    $lib = Join-Path $Prefix "lib"
    if ((Test-Path -LiteralPath $lib) -and @(Get-ChildItem -LiteralPath $lib -Force).Count -eq 0) {
        Remove-Item -LiteralPath $lib -Force
    }
    if ((Test-Path -LiteralPath $Prefix) -and @(Get-ChildItem -LiteralPath $Prefix -Force).Count -eq 0) {
        Remove-Item -LiteralPath $Prefix -Force
        Write-Host "removed $Prefix"
    } else { Write-Host "left $Prefix in place (it still holds other files)" }
    Send-Notifications
    Write-Host "Nyathon uninstalled."
}
