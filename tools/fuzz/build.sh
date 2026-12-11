#!/bin/sh
# Builds the three libFuzzer targets fuzz_parse, fuzz_check and fuzz_run (clang, ASan + UBSan,
# -DNYA_FUZZ, -Werror) into build-libfuzzer/ (never mixed with build/ or build-fuzz/). Run it in the Linux VM
# from anywhere: sh tools/fuzz/build.sh. The interpreter's source list and flags come from the Makefile
# (its FUZZ=1 section); this script only adds libFuzzer's coverage instrumentation and links.
set -eu
cd "$(dirname "$0")/../.."
OUT=build-libfuzzer
COV=-fsanitize=fuzzer-no-link
make -s FUZZ=1 CC=clang BUILD=$OUT FUZZ_COV=$COV fuzz-lib
LIBS=$(make -s FUZZ=1 CC=clang fuzz-libs)
OBJS=$(find $OUT/obj -name '*.o' | sort)
# The same compile flags as the Makefile's fuzz build.
CF="-std=c11 -Wall -Wextra -Wpedantic -Werror -Wno-unused-parameter -O1 -g -Isrc -Itools/fuzz -DNYA_FUZZ"
CF="$CF -fsanitize=address,undefined -fno-sanitize-recover=undefined -fno-omit-frame-pointer $COV"
clang $CF -c tools/fuzz/fuzz_core.c -o $OUT/fuzz_core.o
for m in "parse 0" "check 1" "run 2"; do
    set -- $m
    clang $CF -DFUZZ_MODE=$2 -c tools/fuzz/fuzz_target.c -o $OUT/fuzz_target_$1.o
    # shellcheck disable=SC2086
    clang -fsanitize=fuzzer,address,undefined -fno-sanitize-recover=undefined \
        $OUT/fuzz_target_$1.o $OUT/fuzz_core.o $OBJS -o $OUT/fuzz_$1 $LIBS
    echo "built $OUT/fuzz_$1"
done
