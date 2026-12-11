#!/bin/sh
# Runs every tools/fuzz/sandbox_cases/*.nya through the NYA_FUZZ build (run_one) in a fresh
# temp folder, compares the program output with the .out file next to it, and checks that no file appeared
# in that folder. usage: sh tools/fuzz/sandbox_test.sh PATH/TO/run_one   (make fuzz-check does all of it)
RUN=$1
[ -x "$RUN" ] || { echo "usage: sandbox_test.sh PATH/TO/run_one" >&2; exit 2; }
RUN=$(cd "$(dirname "$RUN")" && pwd)/$(basename "$RUN")
HERE=$(cd "$(dirname "$0")" && pwd)
T=$(mktemp -d "${TMPDIR:-/tmp}/nya_sandbox.XXXXXX") || exit 2
case $T in /*/nya_sandbox.*) ;; *) echo "odd temp folder: $T" >&2; exit 2 ;; esac
E=$(mktemp -d "${TMPDIR:-/tmp}/nya_sandbox_err.XXXXXX") || { rm -rf "$T"; exit 2; }
trap 'rm -rf "$T" "$E"' EXIT
printf 'purr("helper ran")\n' > "$T/helper.nya"
: > "$T/case.nya"
before=$(cd "$T" && ls -A)
pass=0
fail=0
for src in "$HERE"/sandbox_cases/*.nya; do
    name=$(basename "$src" .nya)
    cp "$src" "$T/case.nya"
    actual=$(cd "$T" && timeout ${NYA_CASE_TIMEOUT:-120} "$RUN" case.nya 2>"$E/err" </dev/null)
    status=$?
    expected=$(cat "$HERE/sandbox_cases/$name.out")
    after=$(cd "$T" && ls -A)
    ok=1
    [ "$status" -ne 124 ] || { echo "FAIL $name: timed out"; ok=0; }
    [ "$status" -lt 80 ] || { echo "FAIL $name: exit status $status (sanitizer or crash)"; cat "$E/err"; ok=0; }
    [ "$actual" = "$expected" ] || { echo "FAIL $name: output differs"; echo "--- expected"; echo "$expected"; echo "--- got"; echo "$actual"; ok=0; }
    [ "$after" = "$before" ] || { echo "FAIL $name: files appeared: $after"; ok=0; }
    if [ $ok -eq 1 ]; then pass=$((pass + 1)); else fail=$((fail + 1)); fi
done
echo "sandbox: $pass passed, $fail failed"
[ $fail -eq 0 ]
