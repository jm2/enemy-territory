#!/usr/bin/env bash
# The AltiVec loops against the C they stand in for, as in Quake III's port (its #593).
# They need a big-endian PowerPC with AltiVec: the et-ppc image's cross compiler, run
# under qemu-user as a 7447A (scripts/ppc.sh). Started anywhere else, this runs itself
# there, and only skips if there is no image to run in.
set -euo pipefail
export TMPDIR="${TMPDIR:-/var/tmp}"
ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/../.." && pwd)"
CC="${CC:-powerpc-linux-gnu-gcc}"
# qemu-user's default processor has no AltiVec
RUN="${RUN:-qemu-ppc-static -cpu 7447a -L /usr/powerpc-linux-gnu}"

# the build's check for vector constants, on the host
if [ -z "${ET_ALTIVEC_IN_IMAGE:-}" ]; then
    python3 -I -B "$ROOT/tests/altivec/test_altivec_constants.py"
fi

if ! command -v "$CC" > /dev/null; then
    if [ -n "${ET_ALTIVEC_IN_IMAGE:-}" ]; then
        echo "FAIL: the et-ppc image has no $CC"
        exit 1
    fi
    if command -v podman > /dev/null && podman image exists et-ppc; then
        exec "$ROOT/scripts/ppc.sh" env ET_ALTIVEC_IN_IMAGE=1 bash tests/altivec/run.sh
    fi
    echo "SKIP: no big-endian PowerPC compiler, and no et-ppc image to run one in (scripts/ppc.sh)"
    exit 0
fi

# The macros are read whole before they are matched: piped into grep -q, the compiler
# could die of SIGPIPE when grep stopped early, and pipefail turned that into a skip
# (Quake III's runner skipped that way in its ppc32 job).
macros="$("$CC" -maltivec -dM -E - < /dev/null)" || true
if [[ "$macros" != *"#define __BIG_ENDIAN__ "* || "$macros" != *"#define __powerpc__ "* ||
      "$macros" != *"#define __ALTIVEC__ "* ]]; then
    echo "FAIL: $CC is not a big-endian PowerPC compiler with AltiVec"
    exit 1
fi

binary="$(mktemp "$TMPDIR/et-altivec.XXXXXX")"
trap 'rm -f -- "$binary"' EXIT

for part in snd renderer; do
    sources=()
    flags=()
    # snd_local.h has no include guard, so the test can't include snd_altivec.c as well
    if [ "$part" = snd ]; then
        sources=("$ROOT/src/client/snd_altivec.c")
    else
        # ASan would keep every global, and with them all of tr_surface.c and the GL calls
        # it makes. The test keeps tess's arrays on the heap, where ASan still sees them.
        flags=(--param asan-globals=0)
    fi
    # -I/hostinc: the GL headers tr_surface.c includes (scripts/ppc.sh mounts them)
    "$CC" -std=gnu99 -fgnu89-inline -O2 -maltivec -mabi=altivec -DQ3_ALTIVEC -DC_ONLY -I/hostinc \
        -fno-strict-aliasing -fno-omit-frame-pointer -ffunction-sections -fdata-sections \
        -fsanitize=address,undefined -fno-sanitize-recover=all "${flags[@]}" \
        "$ROOT/tests/altivec/altivec_${part}_regression.c" "${sources[@]}" \
        "$ROOT/src/game/q_shared.c" "$ROOT/src/game/q_math.c" \
        -Wl,--gc-sections -lm -latomic -o "$binary"
    ASAN_OPTIONS=detect_leaks=0:halt_on_error=1 \
    UBSAN_OPTIONS=halt_on_error=1:print_stacktrace=1 $RUN "$binary"
done
