#!/usr/bin/env bash
# package_mac.sh must refuse missing or wrong game data before a long build starts; and the
# toolchain setup and image tools.
set -uo pipefail
ROOT=$(cd "$(dirname "$0")/../.." && pwd)
export TMPDIR="${TMPDIR:-/var/tmp}"
T=$(mktemp -d)
trap 'rm -rf "$T"' EXIT
fails=0
refuses() { # what, text to expect
    local out
    if out=$(ET_DATA_DIR=$T/data "$ROOT/scripts/package_mac.sh" --check 2>&1); then
        echo "FAIL: $1 was accepted"; fails=1
    elif ! grep -q "$2" <<<"$out"; then
        echo "FAIL: $1: $out"; fails=1
    fi
}
mkdir -p "$T/data/etmain" "$T/data/legacy"
refuses "an empty folder" "pak0.pk3 is missing"
# a demo pak has the right name and the wrong bytes
echo demo > "$T/data/etmain/pak0.pk3"
refuses "another pak0" "not the expected file"
# partition arithmetic against the sources
python3 "$ROOT/cmake/mac_partition.py" host --root "$ROOT" >/dev/null || { echo "FAIL: partition"; fails=1; }
sed 's/#define DEF_COMHUNKMEGS "72"/#define DEF_COMHUNKMEGS "120"/' "$ROOT/src/qcommon/common.c" > "$T/common.c"
mkdir -p "$T/tree/src/qcommon" "$T/tree/src/client" "$T/tree/src/mac9"
cp "$T/common.c" "$T/tree/src/qcommon/common.c"
cp "$ROOT/src/client/snd_mem.c" "$ROOT/src/client/snd_local.h" "$T/tree/src/client/"
cp "$ROOT/src/mac9/mac_resources.r" "$T/tree/src/mac9/"
if python3 "$ROOT/cmake/mac_partition.py" host --root "$T/tree" >/dev/null 2>&1; then
    echo "FAIL: a 120 MB hunk fits a partition sized for 72"; fails=1
fi
# the install image Disk Copy mounts
python3 -I -B "$ROOT/tests/package/test_ndif_image.py" 2>"$T/ndif.log" || { cat "$T/ndif.log"; echo "FAIL: ndif image"; fails=1; }
# the OpenGL SDK's disk image, which setup_retro68.sh extracts when it has the alternate
python3 -I -B "$ROOT/tests/package/test_ndif_extract.py" 2>"$T/ndifx.log" || { cat "$T/ndifx.log"; echo "FAIL: ndif extract"; fails=1; }
# setup_retro68.sh with each SDK's original or alternate, cached or not, with no real download
bash "$ROOT/tests/package/setup_offline.sh" >"$T/setup.log" 2>&1 || { cat "$T/setup.log"; echo "FAIL: setup offline"; fails=1; }
# the same build at two times, and in two directories
python3 -I -B "$ROOT/tests/package/test_reproducible.py" 2>"$T/dates.log" || { cat "$T/dates.log"; echo "FAIL: reproducible dates"; fails=1; }
probe() { # source dir, build dir: compile a file that names itself, with EtPrefixMap.cmake's options
    mkdir -p "$1/code" "$2"
    printf 'cmake_minimum_required(VERSION 3.12)\nproject(probe NONE)\ninclude("%s/cmake/EtPrefixMap.cmake")\nget_property(o DIRECTORY PROPERTY COMPILE_OPTIONS)\nstring(REPLACE ";" "\\n" o "${o}")\nfile(WRITE "${CMAKE_BINARY_DIR}/options" "${o}\\n")\n' "$ROOT" > "$1/CMakeLists.txt"
    printf '#include <assert.h>\nconst char *f(void) { return __FILE__; }\nint g(int v) { assert(v > 0); return v; }\n' > "$1/code/probe.c"
    cmake -S "$1" -B "$2" >/dev/null && mapfile -t map < "$2/options" &&
        (cd "$2" && "${CC:-cc}" "${map[@]}" -g -c "$1/code/probe.c" -o with.o && "${CC:-cc}" -g -c "$1/code/probe.c" -o without.o)
}
for layout in src/build out; do
    a=$T/one/$layout b=$T/another/longer/checkout/$layout
    if ! probe "$T/one/src" "$a" || ! probe "$T/another/longer/checkout/src" "$b"; then
        echo "FAIL: prefix map probe ($layout)"; fails=1
    elif ! cmp -s "$a/with.o" "$b/with.o" || grep -qaF "$T" "$a/with.o"; then
        echo "FAIL: an object names its checkout ($layout)"; fails=1
    elif cmp -s "$a/without.o" "$b/without.o"; then
        echo "FAIL: the prefix map probe proves nothing ($layout)"; fails=1
    fi
done
grep -q '^ *include(cmake/EtPrefixMap.cmake)' "$ROOT/CMakeLists.txt" || { echo "FAIL: CMakeLists.txt has no prefix map"; fails=1; }
# build_mac.sh, in a checkout of its own: a stub check_retro68.sh notes the toolchain it was
# given and exits with $CHECK, and a stub cmake notes SOURCE_DATE_EPOCH and stops the build
F=$T/checkout
mkdir -p "$F" "$T/bin" "$T/r68/bin"
cp "$ROOT/build_mac.sh" "$F/"
printf '#!/bin/bash\necho "$1" > "%s/checked"\nexit "${CHECK:-0}"\n' "$T" > "$F/check_retro68.sh"
printf '#!/bin/sh\necho "${SOURCE_DATE_EPOCH-unset}" > "%s/epoch"\nexit 3\n' "$T" > "$T/bin/cmake"
printf '#!/bin/sh\nexit 0\n' > "$T/r68/bin/powerpc-apple-macos-gcc"
chmod +x "$T/bin/cmake" "$T/r68/bin/powerpc-apple-macos-gcc"
git -C "$F" init -q && git -C "$F" add -A &&
    GIT_COMMITTER_DATE='1234567890 +0000' GIT_AUTHOR_DATE='1234567890 +0000' \
    git -C "$F" -c user.name=test -c user.email=test@example.invalid -c commit.gpgsign=false commit -q -m fixture
F=$(cd "$F" && pwd)
# a Retro68 the host has on PATH must not decide which toolchain is checked
HOST_PATH=$(printf '%s\n' "$PATH" | tr ':' '\n' | while read -r d; do [ -x "$d/powerpc-apple-macos-gcc" ] || printf '%s:' "$d"; done)
HOST_PATH=${HOST_PATH%:}
build() { rm -f "$T/epoch" "$T/checked"; (cd "$T" && env "$@" "$F/build_mac.sh" > "$T/out" 2>&1); }
nopath=PATH=$T/bin:$HOST_PATH
build -u SOURCE_DATE_EPOCH "$nopath"
[ "$(cat "$T/epoch" 2>/dev/null)" = 1234567890 ] || { echo "FAIL: build_mac.sh does not use the commit's time"; fails=1; }
[ "$(cat "$T/checked" 2>/dev/null)" = "$F/tools/Retro68-build" ] ||
    { echo "FAIL: build_mac.sh does not check tools/Retro68-build when there is no other Retro68"; fails=1; }
build SOURCE_DATE_EPOCH=12345 "$nopath"
[ "$(cat "$T/epoch" 2>/dev/null)" = 12345 ] || { echo "FAIL: build_mac.sh ignores SOURCE_DATE_EPOCH"; fails=1; }
# the toolchain cmake/Retro68.toolchain.cmake takes: the Retro68 on PATH only when tools/ has none
build "PATH=$T/bin:$T/r68/bin:$HOST_PATH"
[ "$(cat "$T/checked" 2>/dev/null)" = "$T/r68" ] || { echo "FAIL: build_mac.sh does not check the Retro68 on PATH"; fails=1; }
[ -e "$T/epoch" ] || { echo "FAIL: build_mac.sh stops before cmake when the Retro68 on PATH passes"; fails=1; }
mkdir -p "$F/tools/Retro68-build/bin"
cp "$T/r68/bin/powerpc-apple-macos-gcc" "$F/tools/Retro68-build/bin/"
build "PATH=$T/bin:$T/r68/bin:$HOST_PATH"
[ "$(cat "$T/checked" 2>/dev/null)" = "$F/tools/Retro68-build" ] ||
    { echo "FAIL: build_mac.sh checks the Retro68 on PATH, not tools/Retro68-build"; fails=1; }
[ -e "$T/epoch" ] || { echo "FAIL: build_mac.sh stops before cmake when tools/Retro68-build passes"; fails=1; }
# a broken toolchain, or a check that could not run, stops the build before cmake
for status in 1 3; do
    if build CHECK=$status "$nopath" || [ -e "$T/epoch" ] || ! grep -q "^Stopping before CMake" "$T/out"; then
        echo "FAIL: build_mac.sh goes on to cmake when check_retro68.sh exits $status"; fails=1
    fi
done
grep -q "could not check.*exit status 3" <(tr '\n' ' ' < "$T/out") ||
    { echo "FAIL: build_mac.sh does not say the check could not run"; fails=1; }
[ "$fails" = 0 ] && echo "package checks passed"
exit "$fails"
