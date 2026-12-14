#!/bin/sh
# Forced non-Win32 syntax pass (no Linux machine needed): runs gcc -fsyntax-only over every file
# the POSIX build compiles, with _WIN32 and the other Windows/MinGW macros undefined, __linux__
# defined, and -nostdinc so that only the stub headers in include/ are seen. The stubs declare
# the C and POSIX names Nyathon uses and hide POSIX names unless a file asks for them, like
# glibc does under -std=c11. Run from anywhere: sh tools/posix_syntax/check.sh
# The X11 backend is checked against hand-written stubs (include/X11), not the real libX11 headers.
# NOT covered: linking, LP64 widths (long is 32 bits on this compiler), real glibc semantics.
here=$(cd "$(dirname "$0")" && pwd)
cd "$here/../.." || exit 1
D="$here/include"
FL="-std=c11 -Wall -Wextra -Wpedantic -Werror -Wno-unused-parameter -O2 -fsyntax-only -nostdinc -isystem $D -Isrc -Itests/unit"
FL="$FL -U_WIN32 -UWIN32 -U_WIN64 -UWIN64 -U__WIN32__ -U__WIN64__ -U__WIN32 -U__WIN64 -U__WINNT -U__WINNT__ -UWINNT"
FL="$FL -U__MINGW32__ -U__MINGW64__ -U__MSVCRT__ -U__SEH__ -D__linux__=1 -D__linux=1 -D__unix__=1 -D__unix=1 -D__gnu_linux__=1 -D__ELF__=1"
FILES="$(ls src/*.c | grep -v platform_win.c) $(ls src/modules/*.c) $(ls src/help/*.c) $(ls tests/unit/test_*.c) tests/runner.c tests/runner_util.c tests/runner_docs.c"
n=0
bad=0
for f in $FILES; do
    n=$((n + 1))
    out=$(gcc $FL "$f" 2>&1)
    if [ -n "$out" ]; then
        bad=$((bad + 1))
        echo "== $f"
        echo "$out" | head -20
    fi
done
# Second pass: the same files that care about the X11 backend, built as the Makefile does when pkg-config
# finds x11 (-DNYA_HAVE_X11). Checked against the hand-written X11 stubs in include/X11, NOT real Xlib.
for f in src/gui_backend_x11.c src/gui_backend_none.c src/gui_backend_win.c src/modules/gui.c tests/unit/test_gui_win.c; do
    n=$((n + 1))
    out=$(gcc $FL -DNYA_HAVE_X11 "$f" 2>&1)
    if [ -n "$out" ]; then
        bad=$((bad + 1))
        echo "== $f (-DNYA_HAVE_X11)"
        echo "$out" | head -20
    fi
done
# Third pass: the files with sanitizer-build-only code (NYA_ASAN or PLAT_STACK_HERE, platform.h), as `make SAN=1` builds them with
# gcc (__SANITIZE_ADDRESS__). Checked against the stub sanitizer headers in include/sanitizer.
# Headers other than platform.h that use those macros (src/call.h: the inline stack_low) pull in every .c file that includes them.
sanhdrs=$(grep -l -E 'NYA_ASAN|PLAT_STACK_HERE' src/*.h | grep -v 'src/platform.h' | sed 's|.*/||' | paste -sd'|' -)
sanfiles=$( { grep -l -E 'NYA_ASAN|PLAT_STACK_HERE' src/*.c src/modules/*.c tests/unit/test_*.c
              [ -n "$sanhdrs" ] && grep -l -E "#include \"($sanhdrs)\"" src/*.c src/modules/*.c tests/unit/test_*.c; } | sort -u | grep -v platform_win.c)
for f in $sanfiles; do
    n=$((n + 1))
    out=$(gcc $FL -D__SANITIZE_ADDRESS__=1 "$f" 2>&1)
    if [ -n "$out" ]; then
        bad=$((bad + 1))
        echo "== $f (-D__SANITIZE_ADDRESS__)"
        echo "$out" | head -20
    fi
done
echo "posix syntax pass: $n files, $bad with diagnostics"
[ "$bad" -eq 0 ]
