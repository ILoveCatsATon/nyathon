#!/bin/sh
# The fuzz hunt. Run it in the Linux VM as the user `nya` (passwordless sudo) from the repo folder,
# after `sh tools/fuzz/build.sh` and `sh tools/fuzz/make_corpus.sh`. Generated programs run ONLY as the
# unprivileged user `fuzz`, in a fresh folder /home/fuzz/hunt/hunt.XXXXXX that this script creates (nothing else is
# written, nothing is deleted). Never run it on Windows.
#
#   sh tools/fuzz/hunt.sh TARGET SECONDS [CORPUS_FOLDER]
#       TARGET = parse | check | run | diff (or fuzz_parse ...; diff compares the two engines, give it the run corpus); the corpus folder defaults to a fresh
#       make_corpus.sh folder. Prints the hunt folder; crashes are kept in <hunt folder>/crashes/TARGET/.
#   sh tools/fuzz/hunt.sh minimize HUNT_FOLDER TARGET CRASH_FILE
#       Minimizes one crash input (-minimize_crash=1) and prints the stack of the minimized input; the
#       result is <hunt folder>/min/NAME and NAME.stack.txt. Compare the first frames to dedupe.
#
# Budgets: NYA_FUZZ_STEPS (default 200000) and NYA_FUZZ_BYTES (default 67108864) may be overridden with a number
# > 0; 0 means "unlimited" in the sandbox, so this script refuses it.
set -eu
HERE=$(cd "$(dirname "$0")" && pwd)
ROOT=$(cd "$HERE/../.." && pwd)
BASE=/home/fuzz/hunt

die() { echo "hunt: $*" >&2; exit 2; }

positive() { case $2 in ''|*[!0-9]*|0|0[0-9]*) die "$1 must be a whole number greater than 0 (got '$2')" ;; esac; }

target_name() {
    case $1 in
        parse|check|run|diff) echo "$1" ;;
        fuzz_parse|fuzz_check|fuzz_run|fuzz_diff) echo "${1#fuzz_}" ;;
        *) die "unknown target '$1' (parse, check, run or diff)" ;;
    esac
}

STEPS=${NYA_FUZZ_STEPS:-200000}
BYTES=${NYA_FUZZ_BYTES:-67108864}
positive NYA_FUZZ_STEPS "$STEPS"
positive NYA_FUZZ_BYTES "$BYTES"

# The environment of the fuzzer (sudo drops ours, so it is passed with env). Leaks are checked; the known
# makecontext noise is suppressed with the copy of tools/linux/lsan.supp in the hunt folder.
# detect_stack_use_after_return=0: with it on, ASan keeps a fake stack for every coroutine stack that is freed while
# its generator or task is still suspended and never releases it: RSS grew ~1 GB per 100k runs and hit
# -rss_limit_mb (a harness artifact, found in the smoke run). Off, RSS stays flat. quarantine/release keep the heap small.
fuzz_env() { # $1 = hunt folder
    echo "NYA_FUZZ_STEPS=$STEPS NYA_FUZZ_BYTES=$BYTES" \
        "ASAN_OPTIONS=detect_leaks=1:halt_on_error=1:max_uar_stack_size_log=16:symbolize=1:detect_stack_use_after_return=0:quarantine_size_mb=16:allocator_release_to_os_interval_ms=200" \
        "UBSAN_OPTIONS=halt_on_error=1:print_stacktrace=1" \
        "LSAN_OPTIONS=suppressions=$1/lsan.supp:print_suppressions=0"
}

# Runs a command as `fuzz` with the sandbox environment, with the hunt folder ($1) as its working directory (not
# the repo that `nya` runs from).
fz_exec() {
    fz_h=$1
    shift
    sudo -u fuzz sh -c 'cd "$1" && shift && exec "$@"' _ "$fz_h" env $(fuzz_env "$fz_h") "$@"
}

# The libFuzzer limits of the brief, kept exactly.
LIMITS="-max_len=4096 -timeout=10 -rss_limit_mb=2048"

if [ "${1:-}" = minimize ]; then
    [ $# -eq 4 ] || die "usage: hunt.sh minimize HUNT_FOLDER TARGET CRASH_FILE"
    H=$2
    T=$(target_name "$3")
    C=$4
    case $H in "$BASE"/hunt.??????) ;; *) die "not a hunt folder: $H" ;; esac
    case $C in "$H"/crashes/"$T"/*) ;; *) die "crash file must be inside $H/crashes/$T/" ;; esac
    NAME=$(basename "$C")
    sudo -u fuzz mkdir -p "$H/min"
    echo "== minimizing $NAME"
    fz_exec "$H" "$H/fuzz_$T" $LIMITS -minimize_crash=1 -runs=5000 \
        -exact_artifact_path="$H/min/$NAME" "$C" </dev/null >"/dev/null" 2>&1 || true
    if ! sudo -u fuzz test -s "$H/min/$NAME"; then
        echo "no smaller input was written; using the original"
        sudo -u fuzz cp "$C" "$H/min/$NAME"
    fi
    echo "== stack of $H/min/$NAME"
    fz_exec "$H" "$H/fuzz_$T" $LIMITS "$H/min/$NAME" </dev/null 2>&1 \
        | sudo -u fuzz tee "$H/min/$NAME.stack.txt" | head -60
    echo "== input:"
    sudo -u fuzz head -c 4096 "$H/min/$NAME" | cat -v
    exit 0
fi

[ $# -ge 2 ] && [ $# -le 3 ] || die "usage: hunt.sh TARGET SECONDS [CORPUS_FOLDER]   |   hunt.sh minimize HUNT_FOLDER TARGET CRASH_FILE"
T=$(target_name "$1")
positive SECONDS "$2"
SECS=$2
BIN=$ROOT/build-libfuzzer/fuzz_$T
[ -x "$BIN" ] || die "$BIN is missing: run sh tools/fuzz/build.sh first"
if [ $# -eq 3 ]; then
    CORPUS=$3
    [ -d "$CORPUS" ] || die "corpus folder $CORPUS does not exist"
else
    CORPUS=$(sh "$HERE/make_corpus.sh" | tail -n 1)
fi

# The fresh hunt folder, owned by `fuzz`; files are handed over through pipes, so `fuzz` needs no access to ours.
sudo -u fuzz mkdir -p "$BASE"
H=$(sudo -u fuzz mktemp -d "$BASE/hunt.XXXXXX")
case $H in "$BASE"/hunt.??????) ;; *) die "odd hunt folder: $H" ;; esac
sudo -u fuzz mkdir "$H/corpus" "$H/crashes" "$H/crashes/$T"
sudo -u fuzz tee "$H/fuzz_$T" <"$BIN" >/dev/null
sudo -u fuzz chmod 755 "$H/fuzz_$T"
sudo -u fuzz tee "$H/nyathon.dict" <"$HERE/nyathon.dict" >/dev/null
sudo -u fuzz tee "$H/lsan.supp" <"$ROOT/tools/linux/lsan.supp" >/dev/null
tar -C "$CORPUS" -cf - . | sudo -u fuzz tar -xf - -C "$H/corpus" -m
echo "hunt folder: $H"
echo "target: fuzz_$T, $SECS s, corpus: $(sudo -u fuzz ls "$H/corpus" | wc -l) files, steps $STEPS, bytes $BYTES"

# One target at a time (the VM has 1 CPU): no -jobs and no -fork.
fz_exec "$H" "$H/fuzz_$T" $LIMITS -max_total_time="$SECS" -dict="$H/nyathon.dict" \
    -artifact_prefix="$H/crashes/$T/" "$H/corpus" </dev/null 2>&1 | sudo -u fuzz tee "$H/hunt_$T.log" | tail -n 40 || true
echo "crashes in $H/crashes/$T/:"
sudo -u fuzz ls -l "$H/crashes/$T/"
echo "hunt folder: $H"
