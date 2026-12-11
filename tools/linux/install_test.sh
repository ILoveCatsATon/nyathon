#!/bin/sh
# Install test: `make install` / `make uninstall` into throwaway folders only.
# Run from the repo root after a build:  sh tools/linux/install_test.sh
# Everything lives in one fresh mktemp -d folder that this script creates and removes; the real
# /usr/local and $HOME are never touched and no sudo is used.
set -u
repo=$(cd "$(dirname "$0")/../.." && pwd)
cd "$repo" || exit 1
tmp=$(mktemp -d "${TMPDIR:-/tmp}/nya_install_test.XXXXXX") || exit 1
case $tmp in /*) ;; *) echo "install_test: odd temp folder $tmp" >&2; exit 1 ;; esac
trap 'rm -rf "$tmp"' EXIT
fails=0
fail() { echo "  FAIL: $*"; fails=$((fails + 1)); }
ok() { echo "  ok: $*"; }

# Builds nothing new if the binary is current.
make build/nyathon >/dev/null || { echo "install_test: build failed"; exit 1; }
want=$(build/nyathon --version)

check_form() { # $1 label, $2 DESTDIR (may be empty), $3 PREFIX, $4 root the files land under
    label=$1; dest=$2; prefix=$3; root=$4
    echo "== $label (DESTDIR='$dest' PREFIX=$prefix)"
    if ! make install DESTDIR="$dest" PREFIX="$prefix" >/dev/null; then fail "make install"; return; fi
    bin=$root/bin/nyathon
    [ -x "$bin" ] && ok "binary installed and executable" || { fail "no executable $bin"; return; }
    [ "$("$bin" --version)" = "$want" ] && ok "--version: $want" || fail "--version differs"

    # adopt a module found next to the installed binary (../lib/nyathon)
    mkdir -p "$root/lib/nyathon"
    printf 'think meow() => "installed meow"\n' > "$root/lib/nyathon/instmod.nya"
    printf 'adopt instmod\npurr(instmod.meow())\n' > "$tmp/use_instmod.nya"
    out=$("$bin" "$tmp/use_instmod.nya" 2>&1)
    [ "$out" = "installed meow" ] && ok "adopt from installed lib" || fail "adopt from installed lib gave: $out"

    # a shebang script runs directly with the install's bin on PATH
    printf '#!/usr/bin/env nyathon\npurr("shebang ok")\n' > "$tmp/shebang_script"
    chmod +x "$tmp/shebang_script"
    out=$(PATH="$root/bin:$PATH" "$tmp/shebang_script" 2>&1)
    [ "$out" = "shebang ok" ] && ok "shebang script" || fail "shebang script gave: $out"

    # uninstall keeps a user module in lib/nyathon (and so the folder); a second one removes the folder
    if ! make uninstall DESTDIR="$dest" PREFIX="$prefix" >/dev/null; then fail "make uninstall"; return; fi
    [ ! -e "$bin" ] && ok "uninstall removed the binary" || fail "binary left after uninstall"
    [ -f "$root/lib/nyathon/instmod.nya" ] && ok "user module survives uninstall" || fail "user module was deleted by uninstall"
    rm -f "$root/lib/nyathon/instmod.nya"
    if ! make uninstall DESTDIR="$dest" PREFIX="$prefix" >/dev/null; then fail "make uninstall (2)"; return; fi
    left=$(find "$root" -type f 2>/dev/null)
    [ -z "$left" ] && ok "uninstall leaves no files" || fail "files left after uninstall: $left"
}

d1=$tmp/destdir
mkdir -p "$d1"
check_form "DESTDIR + PREFIX=/usr/local" "$d1" /usr/local "$d1/usr/local"

h=$tmp/home
mkdir -p "$h"
check_form "PREFIX under a home folder" "" "$h/.local" "$h/.local"

if [ "$fails" -eq 0 ]; then echo "install test: PASS"; exit 0; fi
echo "install test: $fails FAILED"
exit 1
