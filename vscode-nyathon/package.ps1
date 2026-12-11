# Builds build/vscode-nyathon-<version>.vsix (a zip) without vsce or any download.
# Usage: powershell -ExecutionPolicy Bypass -File vscode-nyathon/package.ps1 [-OutDir build]
param([string]$OutDir = '')
$ErrorActionPreference = 'Stop'
Add-Type -AssemblyName System.IO.Compression
Add-Type -AssemblyName System.IO.Compression.FileSystem

$ext = Split-Path -Parent $MyInvocation.MyCommand.Path
$repo = Split-Path -Parent $ext
if ($OutDir -eq '') { $OutDir = Join-Path $repo 'build' }
elseif (-not [System.IO.Path]::IsPathRooted($OutDir)) { $OutDir = Join-Path (Get-Location) $OutDir }
if (-not (Test-Path $OutDir)) { New-Item -ItemType Directory -Path $OutDir | Out-Null }

$pkg = Get-Content (Join-Path $ext 'package.json') -Raw | ConvertFrom-Json
$id = $pkg.name
$version = $pkg.version
$publisher = $pkg.publisher
$engine = $pkg.engines.vscode
$out = Join-Path $OutDir "$id-$version.vsix"

# Files left out of the package: tests and the packaging helpers themselves.
function Test-Skipped($rel) {
    return ($rel -like 'test/*') -or ($rel -in @('package.ps1', 'package.sh', '.vscodeignore'))
}

$files = @()
Get-ChildItem -Path $ext -Recurse -File | ForEach-Object {
    $rel = $_.FullName.Substring($ext.Length + 1).Replace('\', '/')
    if (-not (Test-Skipped $rel)) { $files += $rel }
}
$files = $files | Sort-Object

$manifest = @"
<?xml version="1.0" encoding="utf-8"?>
<PackageManifest Version="2.0.0" xmlns="http://schemas.microsoft.com/developer/vsx-schema/2011" xmlns:d="http://schemas.microsoft.com/developer/vsx-schema-design/2011">
  <Metadata>
    <Identity Language="en-US" Id="$id" Version="$version" Publisher="$publisher" />
    <DisplayName>$($pkg.displayName)</DisplayName>
    <Description xml:space="preserve">$($pkg.description)</Description>
    <Categories>Programming Languages,Snippets</Categories>
    <Properties>
      <Property Id="Microsoft.VisualStudio.Code.Engine" Value="$engine" />
    </Properties>
    <Icon>extension/icons/icon.png</Icon>
  </Metadata>
  <Installation>
    <InstallationTarget Id="Microsoft.VisualStudio.Code" />
  </Installation>
  <Dependencies />
  <Assets>
    <Asset Type="Microsoft.VisualStudio.Code.Manifest" Path="extension/package.json" Addressable="true" />
    <Asset Type="Microsoft.VisualStudio.Services.Icons.Default" Path="extension/icons/icon.png" Addressable="true" />
  </Assets>
</PackageManifest>
"@

$types = @{ '.json' = 'application/json'; '.js' = 'application/javascript'; '.md' = 'text/markdown';
            '.png' = 'image/png'; '.svg' = 'image/svg+xml'; '.vsixmanifest' = 'text/xml' }
$exts = @{}
foreach ($f in $files) { $e = [System.IO.Path]::GetExtension($f); if ($e -ne '') { $exts[$e] = $true } }
$exts['.vsixmanifest'] = $true
$defaults = ($exts.Keys | Sort-Object | ForEach-Object {
    $t = if ($types.ContainsKey($_)) { $types[$_] } else { 'application/octet-stream' }
    "  <Default Extension=`"$_`" ContentType=`"$t`" />"
}) -join "`n"
$contentTypes = "<?xml version=`"1.0`" encoding=`"utf-8`"?>`n<Types>`n$defaults`n</Types>`n"

$utf8 = New-Object System.Text.UTF8Encoding($false)
if (Test-Path $out) { Remove-Item -Force $out }
$zip = [System.IO.Compression.ZipFile]::Open($out, 'Create')
try {
    function Add-Text($name, $text) {
        $entry = $zip.CreateEntry($name, [System.IO.Compression.CompressionLevel]::Optimal)
        $s = $entry.Open()
        $b = $utf8.GetBytes($text)
        $s.Write($b, 0, $b.Length)
        $s.Dispose()
    }
    Add-Text 'extension.vsixmanifest' $manifest
    Add-Text '[Content_Types].xml' $contentTypes
    foreach ($f in $files) {
        [System.IO.Compression.ZipFileExtensions]::CreateEntryFromFile($zip, (Join-Path $ext $f), "extension/$f",
            [System.IO.Compression.CompressionLevel]::Optimal) | Out-Null
    }
} finally {
    $zip.Dispose()
}
Write-Host "wrote $out"
