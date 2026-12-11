#!/bin/sh
# Collects the seed corpus into a FRESH folder: every tests/cases/**/*.nya, every examples/*.nya
# and every ```nya and ```nya-error block of docs/**/*.md (```nya-repl blocks are not programs and are left out;
# nya-error blocks are kept because a program that fails is a fine seed). Files are copied, never moved, and
# nothing is written inside the repo. usage: sh tools/fuzz/make_corpus.sh [NEW_FOLDER]  (default: a fresh mktemp
# folder); prints the folder's path as its last line. A given folder must not exist yet or must be empty.
set -eu
cd "$(dirname "$0")/../.."
if [ $# -ge 1 ]; then
    D=$1
    if [ -e "$D" ]; then
        [ -d "$D" ] && [ -z "$(ls -A "$D")" ] || { echo "make_corpus: $D exists and is not empty" >&2; exit 2; }
    else
        mkdir -p "$D"
    fi
else
    D=$(mktemp -d "${TMPDIR:-/tmp}/nya_corpus.XXXXXX")
fi
n=0
for f in $(find tests/cases examples -name '*.nya' | sort); do
    n=$((n + 1))
    cp "$f" "$D/seed_$n.nya"
done
files=$n
for f in $(find docs -name '*.md' | sort); do
    n=$((n + 1))
    awk -v dir="$D" -v id="$n" '
        /^[ \t]*```(nya|nya-error)[ \t]*\r?$/ { inb = 1; k++; out = sprintf("%s/doc_%s_%d.nya", dir, id, k); printf "" > out; next }
        /^[ \t]*```/ { if (inb) { close(out); inb = 0 }; next }
        inb { sub(/\r$/, ""); print > out }
    ' "$f"
done
echo "corpus: $files file seeds + $(ls "$D" | grep -c '^doc_') doc blocks in $D" >&2
echo "$D"
