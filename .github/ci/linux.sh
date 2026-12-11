#!/bin/sh
# CI (.github/workflows/test.yml): one Linux test run inside a fresh archlinux container, run as root there.
# usage: sh /src/.github/ci/linux.sh gcc|clang|san     (/src is the checkout, mounted read-only)
# The packages are the VM's (tools/linux/vm_notes.md). The tests run as an ordinary user, not root, because
# root ignores file permissions and the filesystem refusal tests expect a normal user's view.
set -eu
mode=${1:-}
case $mode in
    gcc)   cmd='xvfb-run -a -s "-noreset" make test && make fuzz-check' ;;
    clang) cmd='xvfb-run -a -s "-noreset" make CC=clang test' ;;
    san)   cmd='xvfb-run -a -s "-noreset" make SAN=1 test' ;;
    *) echo "usage: linux.sh gcc|clang|san" >&2; exit 2 ;;
esac
pacman -Syu --noconfirm --needed base-devel gcc clang make pkgconf libx11 xorg-server-xvfb xorg-xauth nodejs git
useradd -m ci
cp -r /src /home/ci/nyathon
chown -R ci:ci /home/ci/nyathon
echo "== $mode: gcc $(gcc -dumpversion), clang $(clang -dumpversion)"
exec su ci -c "cd /home/ci/nyathon && $cmd"
