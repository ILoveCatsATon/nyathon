# Nyathon release builder (Windows).
#   tools\release.ps1 [-Dev] [-OutDir DIR]
#   build.ps1 release [-Dev] [-OutDir DIR]      (the same thing)
#
# Writes three files into the output folder:
#   nyathon-<version>-windows-x64.zip   ready to run: nyathon.exe, installer, docs, examples, VS Code extension
#   nyathon-<version>-source.zip        `git archive` of HEAD (for Linux: unpack, then make)
#   SHA256SUMS.txt                      checksums of both zips
# <version> is NYA_VERSION from src\common.h.
#
# Without -Dev (a real release):
#   - refuses when any tracked file has uncommitted changes, or when there are untracked files under src\
#     (nothing is built or written then);
#   - compiles a fresh nyathon.exe into its own staging folder inside the output folder
#     (build\release\work-xxxxxxxx\stage\). It never touches build\, so your test build is left alone;
#     the release exe is built without -g and stripped (no debug info, no build folder path);
#   - the output folder is build\release\ unless you pass -OutDir.
# With -Dev (a quick check of the packaging, not a release):
#   - no tree checks; the exe is compiled the same way (staging folder, release flags);
#   - the output folder is a fresh folder under %TEMP% unless you pass -OutDir, and its path is printed.
# Either way it refuses an output folder that already holds nyathon-*.zip files of another version
# (move them aside; nothing is deleted). A custom -OutDir must not exist yet or must be empty. The script
# only deletes the work-xxxxxxxx folder it created itself inside the output folder.
param(
    [switch]$Dev,
    [string]$OutDir = ""
)
$ErrorActionPreference = "Stop"
Add-Type -AssemblyName System.IO.Compression
Add-Type -AssemblyName System.IO.Compression.FileSystem

$repo = Split-Path -Parent $PSScriptRoot
Set-Location $repo

function Invoke-Native([string]$what, [scriptblock]$cmd) {
    $prev = $ErrorActionPreference
    $ErrorActionPreference = "Continue"
    $out = & $cmd 2>&1 | ForEach-Object { "$_" }
    $code = $LASTEXITCODE
    $ErrorActionPreference = $prev
    if ($code -ne 0) { throw "$what failed (exit $code): $($out -join ' ')" }
    $out
}

# 1. A real release needs a clean tree: no uncommitted changes to tracked files.
if (-not $Dev) {
    $dirty = @(Invoke-Native "git status" { git status --porcelain --untracked-files=no })
    if ($dirty.Count -gt 0) {
        Write-Host "release refused: tracked files have uncommitted changes. Commit or stash them first (or use -Dev for a packaging check):"
        $dirty | ForEach-Object { Write-Host "  $_" }
        exit 1
    }
}

# 1b. A real release compiles src\ from the working tree, so an untracked source file would be in the exe but not in the source zip.
if (-not $Dev) {
    $untracked = @(Invoke-Native "git ls-files" { git ls-files --others --exclude-standard -- src })
    if ($untracked.Count -gt 0) {
        Write-Host "release refused: untracked files under src\ would be compiled into the exe but are missing from the source zip. Commit or remove them:"
        $untracked | ForEach-Object { Write-Host "  $_" }
        exit 1
    }
}

# 2. Version, extension version, output folder.
$header = Get-Content -LiteralPath (Join-Path $repo "src\common.h") -Raw
if ($header -notmatch '#define\s+NYA_VERSION\s+"([^"]+)"') { throw "NYA_VERSION not found in src\common.h" }
$version = $Matches[1]
$extVersion = (Get-Content -LiteralPath (Join-Path $repo "vscode-nyathon\package.json") -Raw | ConvertFrom-Json).version
foreach ($v in @($version, $extVersion)) {
    if ($v -notmatch '^[0-9A-Za-z][0-9A-Za-z.+-]*$') { throw "unexpected version text '$v'" }
}

if ($OutDir -eq "") {
    if ($Dev) { $OutDir = Join-Path ([IO.Path]::GetTempPath()) ("nyathon_release_" + [guid]::NewGuid().ToString("N").Substring(0, 8)) }
    else { $OutDir = Join-Path $repo "build\release" }
    $OutDirIsDefault = $true
} else {
    if (-not [IO.Path]::IsPathRooted($OutDir)) { $OutDir = Join-Path (Get-Location) $OutDir }
    $OutDirIsDefault = $false
}
$OutDir = [IO.Path]::GetFullPath($OutDir).TrimEnd("\")
if ($OutDir -eq [IO.Path]::GetPathRoot($OutDir)) { throw "refusing to use a drive root as the output folder" }
# Zips of another version in the output folder could be uploaded by mistake: refuse (never delete them).
if (Test-Path -LiteralPath $OutDir) {
    $others = @(Get-ChildItem -LiteralPath $OutDir -Filter "nyathon-*.zip" -File -Force | Where-Object { $_.Name -ne "nyathon-$version-windows-x64.zip" -and $_.Name -ne "nyathon-$version-source.zip" })
    if ($others.Count -gt 0) {
        Write-Host "release refused: '$OutDir' already holds zips of another version:"
        $others | ForEach-Object { Write-Host "  $($_.Name)" }
        Write-Host "Move them aside (nothing is deleted for you), or pass a new -OutDir."
        exit 1
    }
}
if (-not $OutDirIsDefault -and (Test-Path -LiteralPath $OutDir) -and @(Get-ChildItem -LiteralPath $OutDir -Force).Count -gt 0) {
    throw "output folder '$OutDir' is not empty; pass a new or empty folder"
}
New-Item -ItemType Directory -Force $OutDir | Out-Null

$work = Join-Path $OutDir ("work-" + [guid]::NewGuid().ToString("N").Substring(0, 8))
New-Item -ItemType Directory $work | Out-Null
try {
    # 3. The executable.
    # Both a real release and -Dev compile into the work folder with the release flags (no -g, stripped).
    $stage = Join-Path $work "stage"
    Invoke-Native "build.ps1 build" {
        & powershell -NoProfile -ExecutionPolicy Bypass -File (Join-Path $repo "build.ps1") build -BuildDir $stage -ExeOnly
    } | ForEach-Object { Write-Host $_ }
    $exe = Join-Path $stage "nyathon.exe"
    if (-not (Test-Path -LiteralPath $exe)) { throw "the release build did not produce nyathon.exe" }

    # 4. The extension package.
    $vsixDir = Join-Path $work "vsix"
    Invoke-Native "vscode-nyathon\package.ps1" {
        & powershell -NoProfile -ExecutionPolicy Bypass -File (Join-Path $repo "vscode-nyathon\package.ps1") -OutDir $vsixDir
    } | Out-Null
    $vsixName = "vscode-nyathon-$extVersion.vsix"
    if (-not (Test-Path -LiteralPath (Join-Path $vsixDir $vsixName))) { throw "$vsixName was not written" }

    # 5. Lay out nyathon-<version>\ and zip it (forward-slash entry names).
    $top = "nyathon-$version"
    $pkg = Join-Path $work $top
    New-Item -ItemType Directory $pkg | Out-Null
    Copy-Item -LiteralPath $exe (Join-Path $pkg "nyathon.exe")
    Copy-Item -LiteralPath (Join-Path $repo "assets\nyathon.ico") (Join-Path $pkg "nyathon.ico")
    foreach ($f in @("install.ps1", "install.cmd", "README.md", "LICENSE", "STATUS.md")) {
        $src = Join-Path $repo $f
        if (-not (Test-Path -LiteralPath $src)) { throw "$f is missing from the repository" }
        Copy-Item -LiteralPath $src (Join-Path $pkg $f)
    }
    Copy-Item -LiteralPath (Join-Path $vsixDir $vsixName) (Join-Path $pkg $vsixName)
    # docs and examples come from HEAD (tracked files only), so a stray untracked file never ships.
    $arch = Join-Path $work "docs_examples.zip"
    Invoke-Native "git archive docs examples" { git archive --format=zip -o $arch HEAD docs examples } | Out-Null
    [IO.Compression.ZipFile]::ExtractToDirectory($arch, $pkg)
    # Local planning notes (docs\CHECKPOINT.md and the docs\superpowers and docs\design folders) are untracked, so
    # git archive never contains them; this is only a safety net in case one was extracted: they are never packaged.
    $cp = Join-Path (Join-Path $pkg "docs") "CHECKPOINT.md"
    if ($cp.StartsWith($pkg + "\") -and (Test-Path -LiteralPath $cp)) { Remove-Item -LiteralPath $cp -Force }
    foreach ($skip in @("superpowers", "design")) {
        $d = Join-Path (Join-Path $pkg "docs") $skip
        # only inside the package folder this run created
        if ($d.StartsWith($pkg + "\") -and (Test-Path -LiteralPath $d)) { Remove-Item -LiteralPath $d -Recurse -Force }
    }

    $winZip = Join-Path $OutDir "nyathon-$version-windows-x64.zip"
    if (Test-Path -LiteralPath $winZip) { Remove-Item -LiteralPath $winZip -Force }
    $zip = [IO.Compression.ZipFile]::Open($winZip, "Create")
    try {
        $prefixLen = $pkg.Length - $top.Length
        Get-ChildItem -LiteralPath $pkg -Recurse -File -Force | Sort-Object FullName | ForEach-Object {
            $name = $_.FullName.Substring($prefixLen).Replace("\", "/")
            [IO.Compression.ZipFileExtensions]::CreateEntryFromFile($zip, $_.FullName, $name, [IO.Compression.CompressionLevel]::Optimal) | Out-Null
        }
    } finally { $zip.Dispose() }

    # 6. The source zip: git archive of HEAD.
    $srcZip = Join-Path $OutDir "nyathon-$version-source.zip"
    if (Test-Path -LiteralPath $srcZip) { Remove-Item -LiteralPath $srcZip -Force }
    Invoke-Native "git archive" { git archive --format=zip "--prefix=nyathon-$version-source/" -o $srcZip HEAD } | Out-Null

    # 7. Checksums (sha256sum format: lowercase hash, two spaces, file name; LF line ends).
    $lines = foreach ($z in @($winZip, $srcZip)) {
        (Get-FileHash -Algorithm SHA256 -LiteralPath $z).Hash.ToLower() + "  " + (Split-Path -Leaf $z)
    }
    [IO.File]::WriteAllText((Join-Path $OutDir "SHA256SUMS.txt"), (($lines -join "`n") + "`n"), (New-Object Text.ASCIIEncoding))
}
finally {
    # Only the work folder this run created (its name starts with work- and it sits directly in $OutDir).
    if ($work -and (Split-Path -Parent $work) -eq $OutDir -and (Split-Path -Leaf $work) -like "work-*" -and (Test-Path -LiteralPath $work)) {
        Remove-Item -LiteralPath $work -Recurse -Force
    }
}
Write-Host "wrote nyathon-$version-windows-x64.zip, nyathon-$version-source.zip and SHA256SUMS.txt"
Write-Host "output folder: $OutDir"
