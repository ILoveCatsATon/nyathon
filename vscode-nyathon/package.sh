#!/bin/sh
# Builds build/vscode-nyathon-<version>.vsix with `zip` (no vsce, no downloads).
# Usage: sh vscode-nyathon/package.sh [outdir]      (default outdir: build)
set -e
here=$(cd "$(dirname "$0")" && pwd)
repo=$(dirname "$here")
outdir=${1:-"$repo/build"}
mkdir -p "$outdir"
outdir=$(cd "$outdir" && pwd)
version=$(sed -n 's/^  "version": "\([^"]*\)".*/\1/p' "$here/package.json" | head -n 1)
engine=$(sed -n 's/^  "engines": { "vscode": "\([^"]*\)".*/\1/p' "$here/package.json" | head -n 1)
out="$outdir/vscode-nyathon-$version.vsix"
stage=$(mktemp -d "$outdir/vsix-stage.XXXXXX")
trap 'rm -rf "$stage"' EXIT
mkdir "$stage/extension"
(cd "$here" && find . -type f ! -path './test/*' ! -name package.ps1 ! -name package.sh ! -name .vscodeignore \
  | while read -r f; do mkdir -p "$stage/extension/$(dirname "$f")"; cp "$f" "$stage/extension/$f"; done)
cat > "$stage/extension.vsixmanifest" <<EOF
<?xml version="1.0" encoding="utf-8"?>
<PackageManifest Version="2.0.0" xmlns="http://schemas.microsoft.com/developer/vsx-schema/2011" xmlns:d="http://schemas.microsoft.com/developer/vsx-schema-design/2011">
  <Metadata>
    <Identity Language="en-US" Id="vscode-nyathon" Version="$version" Publisher="nyathon" />
    <DisplayName>Nyathon</DisplayName>
    <Description xml:space="preserve">Nyathon language support: highlighting, snippets, run commands and live error checking.</Description>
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
EOF
cat > "$stage/[Content_Types].xml" <<EOF
<?xml version="1.0" encoding="utf-8"?>
<Types>
  <Default Extension=".js" ContentType="application/javascript" />
  <Default Extension=".json" ContentType="application/json" />
  <Default Extension=".md" ContentType="text/markdown" />
  <Default Extension=".png" ContentType="image/png" />
  <Default Extension=".svg" ContentType="image/svg+xml" />
  <Default Extension=".vsixmanifest" ContentType="text/xml" />
</Types>
EOF
rm -f "$out"
(cd "$stage" && zip -q -r -D -nw "$out" extension.vsixmanifest '[Content_Types].xml' extension)
echo "wrote $out"
