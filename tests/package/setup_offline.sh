#!/usr/bin/env bash
# setup_retro68.sh offline, as Quake III's tests/run_setup_retro68_offline_tests.sh at
# aa58a1bb (unchanged since its #607): setup needs wget only when an SDK archive must be
# downloaded, and never needs hfsutils.
#
# Every case runs setup_retro68.sh in a scratch copy of the repository with a
# controlled PATH: stub cmake, git, bison, flex, makeinfo, unar, python3,
# ruby, sleep, g++ and uname, then links to the host's other programs except
# wget, wget2, curl and every hfsutils program (hmount, hcopy, hformat, ...).
# Retro68 is checked out at the pinned commit (stub git), its
# build-toolchain.bash is a stub that installs MakeImport and the prepared
# include directory, and the SDK archives are small fixtures whose SHA-256s
# replace the pinned ones in the scratch retro68-versions.txt. Their URLs
# point at downloads.invalid.
#
#   - Both archives cached (in tools/ or at the repository root): setup runs
#     to the end and says nothing about wget or hfsutils.
#   - One archive cached: setup stops before extracting anything and names
#     the missing archive, only that one, in the wget diagnostic.
#   - Neither archive cached: the same, for the first archive it needs.
#   - With a stub wget (it copies a fixture; nothing real is downloaded),
#     wget is called only for the archives that are not cached.
#
# Each SDK may come from its original archive or its alternate (MPW_ALT_*,
# OPENGL_ALT_*), each with its own fixture and pin, in any mix:
#   - An alternate cached in place of its original is used; the OpenGL one
#     goes to ndif_extract.py (a stub python3 here), the MPW one to unar.
#   - With both cached, the original is used.
#   - A tools/ copy of either that matches no pin stops setup before any
#     download.
#   - When the original cannot be downloaded, its alternate is, and both
#     names appear in the wget diagnostic when neither is cached.
#   - An alternate on a Macintosh Repository download page is fetched by
#     posting the page's form, with its token escaped and its cookie; a page
#     with no form stops setup before anything is extracted. (These two cases
#     are this tree's. Quake III's #608 put its own in its readiness tests,
#     which this tree does not have.)
#
# ET_SCRIPTS_UNDER_TEST (default: the repository root) names the directory
# whose setup_retro68.sh is tested, so a modified copy can be checked against
# these cases.
set -uo pipefail
export TMPDIR="${TMPDIR:-/var/tmp}"
export LC_ALL=C
ET_TEST_ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/../.." && pwd)"
ET_SCRIPTS="${ET_SCRIPTS_UNDER_TEST:-$ET_TEST_ROOT}"
ET_TEST_WORK="$(mktemp -d "${TMPDIR:-/var/tmp}/et-setup-offline.XXXXXX")"
trap 'chmod -R u+w "$ET_TEST_WORK" 2> /dev/null; rm -rf -- "$ET_TEST_WORK"' EXIT

ET_OUT="$ET_TEST_WORK/output.log"
ET_STATUS=0
ET_FAILED=0

ET_VERSIONS="$ET_TEST_ROOT/retro68-versions.txt"
et_version() {
    sed -n "s/^$1=//p" "$ET_VERSIONS"
}
ET_PIN="$(et_version RETRO68_COMMIT)"
ET_PIN_SUBMODULES="$(et_version RETRO68_SUBMODULE)"
ET_MPW_FILE="$(et_version MPW_FILE)"
ET_OPENGL_FILE="$(et_version OPENGL_FILE)"
ET_MPW_URL="https://downloads.invalid/mpw/$ET_MPW_FILE"
ET_OPENGL_URL="https://downloads.invalid/opengl/$ET_OPENGL_FILE"
ET_MPW_ALT_FILE="$(et_version MPW_ALT_FILE)"
ET_OPENGL_ALT_FILE="$(et_version OPENGL_ALT_FILE)"
ET_MPW_ALT_URL="https://downloads.invalid/mpw-alt/$ET_MPW_ALT_FILE"
ET_OPENGL_ALT_URL="https://downloads.invalid/opengl-alt/$ET_OPENGL_ALT_FILE"

et_sha256() {
    if command -v sha256sum > /dev/null 2>&1; then
        sha256sum < "$1" | cut -d ' ' -f 1
    else
        shasum -a 256 < "$1" | cut -d ' ' -f 1
    fi
}

# Programs the controlled PATH leaves out: the downloaders and hfsutils.
ET_LEFT_OUT="wget wget2 curl hattrib hcd hcopy hdel hdir hformat hfs hfsck hfssh
    hls hmkdir hmount hpwd hrename hrmdir humount hvol xhfs"

# A directory of links to every program on $PATH except $ET_LEFT_OUT.
ET_HOST_PATH="$ET_TEST_WORK/host-path"
mkdir -p "$ET_HOST_PATH"
while IFS= read -r -d : entry; do
    [ -d "$entry" ] || continue
    for program in "$entry"/*; do
        name="${program##*/}"
        [ -x "$program" ] && [ ! -d "$program" ] || continue
        [ -e "$ET_HOST_PATH/$name" ] && continue
        case " $(echo $ET_LEFT_OUT) " in *" $name "*) continue ;; esac
        ln -s "$program" "$ET_HOST_PATH/$name"
    done
done <<< "$PATH:"

pass() { echo "PASS: $1"; }
fail() {
    echo "FAIL: $1"
    [ -z "${2:-}" ] || echo "  $2"
    echo "  output:"
    sed 's/^/    /' "$ET_OUT"
    ET_FAILED=1
}

# make_setup_root ROOT: the scratch repository described above, with no SDK
# archive cached yet.
make_setup_root() {
    local root="$1" tool
    rm -rf "$root"
    mkdir -p "$root/stubs" "$root/wget-stub" "$root/logs" "$root/fixtures" \
        "$root/tools/Retro68-src/.git"
    cp "$ET_SCRIPTS/setup_retro68.sh" "$root/"
    chmod +x "$root/setup_retro68.sh"
    # No toolchain is installed, so the check must not run.
    printf '#!/bin/bash\necho "check ran" >> %q\nexit 3\n' "$root/logs/check.log" \
        > "$root/check_retro68.sh"

    echo "MPW Golden Master fixture" > "$root/fixtures/$ET_MPW_FILE"
    echo "OpenGL SDK fixture" > "$root/fixtures/$ET_OPENGL_FILE"
    echo "MPW Interfaces&Libraries alternate fixture" > "$root/fixtures/$ET_MPW_ALT_FILE"
    echo "OpenGL SDK disk image alternate fixture" > "$root/fixtures/$ET_OPENGL_ALT_FILE"
    sed -e "s|^MPW_SHA256=.*|MPW_SHA256=$(et_sha256 "$root/fixtures/$ET_MPW_FILE")|" \
        -e "s|^OPENGL_SHA256=.*|OPENGL_SHA256=$(et_sha256 "$root/fixtures/$ET_OPENGL_FILE")|" \
        -e "s|^MPW_URL=.*|MPW_URL=$ET_MPW_URL|" \
        -e "s|^OPENGL_URL=.*|OPENGL_URL=$ET_OPENGL_URL|" \
        -e "s|^MPW_ALT_SHA256=.*|MPW_ALT_SHA256=$(et_sha256 "$root/fixtures/$ET_MPW_ALT_FILE")|" \
        -e "s|^OPENGL_ALT_SHA256=.*|OPENGL_ALT_SHA256=$(et_sha256 "$root/fixtures/$ET_OPENGL_ALT_FILE")|" \
        -e "s|^MPW_ALT_URL=.*|MPW_ALT_URL=$ET_MPW_ALT_URL|" \
        -e "s|^OPENGL_ALT_URL=.*|OPENGL_ALT_URL=$ET_OPENGL_ALT_URL|" \
        "$ET_VERSIONS" > "$root/retro68-versions.txt"

    for tool in cmake bison flex makeinfo ruby sleep; do
        printf '#!/bin/sh\nexit 0\n' > "$root/stubs/$tool"
    done
    printf '#!/bin/sh\necho Linux\n' > "$root/stubs/uname"
    printf '#!/bin/sh\ncat > /dev/null\necho 201703L\n' > "$root/stubs/g++"

    # git: Retro68 is checked out at the pinned commit and submodules.
    printf '%s\n' "$ET_PIN_SUBMODULES" > "$root/pinned-gitlinks"
    {
        printf '#!/bin/bash\nroot=%q pin=%q\n' "$root" "$ET_PIN"
        cat <<'STUB'
echo "git $*" >> "$root/logs/git.log"
while :; do
    case "$1" in
        -C|-c) shift 2 ;;
        *) break ;;
    esac
done
case "$1" in
    rev-parse) echo "$pin" ;;
    submodule)
        [ "$2" = status ] || exit 1
        while read -r path link; do echo " $link $path (heads/master)"; done < "$root/pinned-gitlinks"
        ;;
    *) echo "stub git: unexpected git $*" >&2; exit 1 ;;
esac
STUB
    } > "$root/stubs/git"

    # unar -q -f ARCHIVE -o DEST: the layout of each SDK.
    {
        printf '#!/bin/bash\necho "unar $*" >> %q\n' "$root/logs/unar.log"
        cat <<'STUB'
out="" prev=""
for arg; do [ "$prev" = "-o" ] && out="$arg"; prev="$arg"; done
case "$out" in
    *mpw*) mkdir -p "$out/MPW/Interfaces&Libraries/Interfaces/CIncludes"
           : > "$out/MPW/Interfaces&Libraries/Interfaces/CIncludes/Types.h" ;;
    *) mkdir -p "$out/OpenGL SDK/Libraries" "$out/OpenGL SDK/Headers"
       : > "$out/OpenGL SDK/Libraries/OpenGLLibraryStub"
       : > "$out/OpenGL SDK/Libraries/OpenGLLibraryStub.rsrc"
       echo gl > "$out/OpenGL SDK/Headers/gl.h"
       echo agl > "$out/OpenGL SDK/Headers/agl.h" ;;
esac
STUB
    } > "$root/stubs/unar"

    # python3 ndif_extract.py IMAGE DEST: the OpenGL SDK's layout, as the
    # real ndif_extract.py writes it from the disk image.
    {
        printf '#!/bin/bash\necho "python3 $*" >> %q\n' "$root/logs/python.log"
        cat <<'STUB'
[ "$1" = ndif_extract.py ] || exit 1
out="$3"
mkdir -p "$out/OpenGL_SDK_1.2/Libraries" "$out/OpenGL_SDK_1.2/Headers"
: > "$out/OpenGL_SDK_1.2/Libraries/OpenGLLibraryStub"
: > "$out/OpenGL_SDK_1.2/Libraries/OpenGLLibraryStub.rsrc"
echo gl > "$out/OpenGL_SDK_1.2/Headers/gl.h"
echo agl > "$out/OpenGL_SDK_1.2/Headers/agl.h"
STUB
    } > "$root/stubs/python3"

    # build-toolchain.bash --prefix=DIR installs MakeImport and the prepared
    # include directory.
    {
        printf '#!/bin/bash\necho "build-toolchain $*" >> %q\n' "$root/logs/build-toolchain.log"
        cat <<'STUB'
prefix=""
for arg; do case "$arg" in --prefix=*) prefix="${arg#--prefix=}" ;; esac; done
[ -n "$prefix" ] || exit 1
mkdir -p "$prefix/bin" "$prefix/powerpc-apple-macos/include"
printf '#!/bin/sh\necho "import library" > "$2"\n' > "$prefix/bin/MakeImport"
chmod +x "$prefix/bin/MakeImport"
STUB
    } > "$root/tools/Retro68-src/build-toolchain.bash"

    # wget -O OUT URL: copies the fixture named like the URL. Only on PATH
    # when a case adds ROOT/wget-stub. A Macintosh Repository URL is a
    # download page: fetched with --save-cookies, it is fixtures/form-page.html
    # and the cookie "session=fixture"; posted to with --post-data, it is
    # fixtures/form-file, only with that cookie loaded and the post data in
    # fixtures/form-post. Each post's data goes to logs/post.log.
    {
        printf '#!/bin/bash\nroot=%q\n' "$root"
        cat <<'STUB'
out="" prev="" save="" load="" post=""
for arg; do
    case "$prev" in
        -O) out="$arg" ;;
        --save-cookies) save="$arg" ;;
        --load-cookies) load="$arg" ;;
        --post-data) post="$arg" ;;
    esac
    prev="$arg"
done
url="${!#}"
echo "wget $url" >> "$root/logs/wget.log"
case "$url" in
    https://www.macintoshrepository.org/*)
        if [ -n "$post" ]; then
            echo "$post" >> "$root/logs/post.log"
            [ -n "$load" ] && grep -q -x -F "session=fixture" "$load" 2> /dev/null &&
                [ "$post" = "$(cat "$root/fixtures/form-post" 2> /dev/null)" ] || exit 8
            cp "$root/fixtures/form-file" "$out" 2> /dev/null || exit 8
        else
            [ -n "$save" ] && echo "session=fixture" > "$save"
            cp "$root/fixtures/form-page.html" "$out" 2> /dev/null || exit 8
        fi
        exit 0
        ;;
esac
cp "$root/fixtures/${url##*/}" "$out" 2> /dev/null || exit 8
STUB
    } > "$root/wget-stub/wget"
    chmod +x "$root/stubs/"* "$root/wget-stub/wget" "$root/tools/Retro68-src/build-toolchain.bash"
}

# cache ROOT WHERE FILE...: copy each fixture archive to ROOT/tools (WHERE is
# tools) or to the repository root (WHERE is root).
cache() {
    local root="$1" where="$2" file dest
    shift 2
    case "$where" in tools) dest="$root/tools" ;; *) dest="$root" ;; esac
    for file; do
        cp "$root/fixtures/$file" "$dest/$file"
    done
}

# run_setup ROOT [wget]: setup_retro68.sh with the controlled PATH, and with
# the stub wget on it when asked.
run_setup() {
    local root="$1" path="$1/stubs:$ET_HOST_PATH"
    [ "${2:-}" != wget ] || path="$1/stubs:$1/wget-stub:$ET_HOST_PATH"
    ET_STATUS=0
    (cd "$root" && unset CXXFLAGS && PATH="$path" bash ./setup_retro68.sh) \
        > "$ET_OUT" 2>&1 || ET_STATUS=$?
}

# expect_complete NAME ROOT WGET_URL...: setup ran to the end, without a
# word about wget or hfsutils, extracted both SDKs (from the archives
# $ET_EXTRACTED names, if set: the MPW one with unar, the OpenGL one with
# unar or, for its alternate, ndif_extract.py), and called wget for exactly
# the URLs given.
expect_complete() {
    local name="$1" root="$2" problems="" url want got mpw opengl
    shift 2
    [ "$ET_STATUS" -eq 0 ] || problems="$problems; exit status $ET_STATUS"
    grep -q -F "Retro68 Re-Build Complete!" "$ET_OUT" || problems="$problems; setup did not finish"
    if grep -q -i -e wget -e hfsutils -e hmount "$ET_OUT"; then
        problems="$problems; output mentions wget or hfsutils:$(grep -i -e wget -e hfsutils -e hmount "$ET_OUT" |
            sed 's/^/ [/; s/$/]/' | tr -d '\n')"
    fi
    got="$(cat "$root/logs/unar.log" "$root/logs/python.log" 2> /dev/null | grep -c -e '^unar ' -e '^python3 ')"
    [ "$got" = 2 ] || problems="$problems; $got extractions, expected 2"
    if [ -n "${ET_EXTRACTED:-}" ]; then
        read -r mpw opengl <<< "$ET_EXTRACTED"
        grep -q -x -F "unar -q -f $mpw -o tools/temp_mpw" "$root/logs/unar.log" 2> /dev/null ||
            problems="$problems; MPW was not extracted from $mpw"
        if [ "${opengl##*/}" = "$ET_OPENGL_ALT_FILE" ]; then
            grep -q -x -F "python3 ndif_extract.py $opengl tools/temp_opengl" "$root/logs/python.log" 2> /dev/null
        else
            grep -q -x -F "unar -q -f $opengl -o tools/temp_opengl" "$root/logs/unar.log" 2> /dev/null
        fi || problems="$problems; the OpenGL SDK was not extracted from $opengl"
    fi
    [ -s "$root/tools/Retro68-build/powerpc-apple-macos/include/gl.h" ] &&
        [ -s "$root/tools/Retro68-src/InterfacesAndLibraries/SharedLibraries/libOpenGLLibraryStub.a" ] ||
        problems="$problems; the prepared OpenGL files were not installed"
    want=""
    for url; do want="$want wget $url"; done
    got="$(cat "$root/logs/wget.log" 2> /dev/null | tr '\n' ' ' | sed 's/ $//')"
    [ "$got" = "${want# }" ] || problems="$problems; wget calls were [${got}], expected [${want# }]"
    [ ! -e "$root/logs/check.log" ] || problems="$problems; check_retro68.sh ran"
    if [ -z "$problems" ]; then
        pass "$name"
    else
        fail "$name" "${problems#; }"
    fi
}

# expect_needs_wget NAME ROOT FILE ALT_FILE: setup stopped without wget,
# naming FILE and its alternate ALT_FILE (and no other SDK) as the ones to
# cache, and changed nothing.
expect_needs_wget() {
    local name="$1" root="$2" file="$3" alt="$4" problems="" other
    [ "$ET_STATUS" -eq 1 ] || problems="$problems; exit status $ET_STATUS, expected 1"
    grep -q -F "No local copy of $file or $alt; attempting download..." "$ET_OUT" ||
        problems="$problems; no 'No local copy of $file or $alt' message"
    grep -q -F "Error: wget is required only when neither $file nor $alt is cached." "$ET_OUT" ||
        problems="$problems; no wget diagnostic for $file and $alt"
    grep -q -F "Place either at the repo root or in tools/, or install wget." "$ET_OUT" ||
        problems="$problems; no hint to cache $file or $alt, or install wget"
    for other in "$ET_MPW_FILE" "$ET_OPENGL_FILE"; do
        [ "$other" = "$file" ] && continue
        if grep -q -F -e "only when neither $other" -e "No local copy of $other" "$ET_OUT"; then
            problems="$problems; the cached $other was reported as missing"
        fi
    done
    [ "$(grep -c -i wget "$ET_OUT")" -eq 2 ] ||
        problems="$problems; wget is mentioned other than in the diagnostic for $file"
    if grep -q -i -e hfsutils -e hmount "$ET_OUT"; then
        problems="$problems; output mentions hfsutils"
    fi
    [ ! -e "$root/logs/unar.log" ] && [ ! -e "$root/logs/python.log" ] ||
        problems="$problems; an archive was extracted"
    [ ! -e "$root/logs/build-toolchain.log" ] || problems="$problems; the toolchain build started"
    [ ! -e "$root/tools/$file.part" ] && [ ! -e "$root/tools/$alt.part" ] ||
        problems="$problems; a .part file was left behind"
    if [ -z "$problems" ]; then
        pass "$name"
    else
        fail "$name" "${problems#; }"
    fi
}

ROOT="$ET_TEST_WORK/root"
make_setup_root "$ROOT"

# The controlled PATH really lacks the left-out programs.
ET_FOUND=""
for name in $ET_LEFT_OUT; do
    found="$(PATH="$ROOT/stubs:$ET_HOST_PATH" command -v "$name" 2> /dev/null)" &&
        ET_FOUND="$ET_FOUND $name=$found"
done
if [ -z "$ET_FOUND" ]; then
    pass "the controlled PATH has no wget, curl or hfsutils program"
else
    : > "$ET_OUT"
    fail "the controlled PATH has no wget, curl or hfsutils program" "found:$ET_FOUND"
fi

# --- Fully cached: neither wget nor hfsutils is needed. ---
make_setup_root "$ROOT"
cache "$ROOT" tools "$ET_MPW_FILE" "$ET_OPENGL_FILE"
run_setup "$ROOT"
expect_complete "both archives cached in tools/: setup completes without wget or hfsutils" "$ROOT"

make_setup_root "$ROOT"
cache "$ROOT" root "$ET_MPW_FILE" "$ET_OPENGL_FILE"
run_setup "$ROOT"
expect_complete "both archives cached at the repository root: setup completes without wget or hfsutils" "$ROOT"

make_setup_root "$ROOT"
cache "$ROOT" tools "$ET_MPW_FILE"
cache "$ROOT" root "$ET_OPENGL_FILE"
run_setup "$ROOT"
expect_complete "archives cached in tools/ and at the repository root: setup completes without wget" "$ROOT"

make_setup_root "$ROOT"
cache "$ROOT" tools "$ET_MPW_FILE" "$ET_OPENGL_FILE"
run_setup "$ROOT" wget
expect_complete "both archives cached, wget installed: wget is never called" "$ROOT"

# --- Partly cached: the missing archive, and only it, needs wget. ---
make_setup_root "$ROOT"
cache "$ROOT" tools "$ET_MPW_FILE"
run_setup "$ROOT"
expect_needs_wget "only the MPW archive cached: setup asks for wget or $ET_OPENGL_FILE" "$ROOT" \
    "$ET_OPENGL_FILE" "$ET_OPENGL_ALT_FILE"

make_setup_root "$ROOT"
cache "$ROOT" root "$ET_OPENGL_FILE"
run_setup "$ROOT"
expect_needs_wget "only the OpenGL archive cached: setup asks for wget or $ET_MPW_FILE" "$ROOT" \
    "$ET_MPW_FILE" "$ET_MPW_ALT_FILE"

make_setup_root "$ROOT"
cache "$ROOT" tools "$ET_MPW_FILE"
run_setup "$ROOT" wget
expect_complete "only the MPW archive cached, wget installed: only the OpenGL archive is downloaded" \
    "$ROOT" "$ET_OPENGL_URL"

make_setup_root "$ROOT"
cache "$ROOT" root "$ET_OPENGL_FILE"
run_setup "$ROOT" wget
expect_complete "only the OpenGL archive cached, wget installed: only the MPW archive is downloaded" \
    "$ROOT" "$ET_MPW_URL"

# --- Uncached: wget is needed. ---
make_setup_root "$ROOT"
run_setup "$ROOT"
expect_needs_wget "no archive cached: setup asks for wget or $ET_MPW_FILE" "$ROOT" \
    "$ET_MPW_FILE" "$ET_MPW_ALT_FILE"

make_setup_root "$ROOT"
run_setup "$ROOT" wget
expect_complete "no archive cached, wget installed: both archives are downloaded" \
    "$ROOT" "$ET_MPW_URL" "$ET_OPENGL_URL"

# --- The alternates: either archive of each SDK will do. ---
ET_EXTRACTED="tools/$ET_MPW_ALT_FILE tools/$ET_OPENGL_ALT_FILE"
make_setup_root "$ROOT"
cache "$ROOT" tools "$ET_MPW_ALT_FILE" "$ET_OPENGL_ALT_FILE"
run_setup "$ROOT"
expect_complete "both alternates cached in tools/: setup completes from them" "$ROOT"

ET_EXTRACTED="$ET_MPW_ALT_FILE $ET_OPENGL_ALT_FILE"
make_setup_root "$ROOT"
cache "$ROOT" root "$ET_MPW_ALT_FILE" "$ET_OPENGL_ALT_FILE"
run_setup "$ROOT"
expect_complete "both alternates cached at the repository root: setup completes from them" "$ROOT"

ET_EXTRACTED="tools/$ET_MPW_FILE $ET_OPENGL_ALT_FILE"
make_setup_root "$ROOT"
cache "$ROOT" tools "$ET_MPW_FILE"
cache "$ROOT" root "$ET_OPENGL_ALT_FILE"
run_setup "$ROOT"
expect_complete "MPW original and OpenGL alternate cached: setup mixes the sets" "$ROOT"

ET_EXTRACTED="tools/$ET_MPW_ALT_FILE tools/$ET_OPENGL_FILE"
make_setup_root "$ROOT"
cache "$ROOT" tools "$ET_MPW_ALT_FILE" "$ET_OPENGL_FILE"
run_setup "$ROOT"
expect_complete "MPW alternate and OpenGL original cached: setup mixes the sets" "$ROOT"

ET_EXTRACTED="$ET_MPW_FILE tools/$ET_OPENGL_FILE"
make_setup_root "$ROOT"
cache "$ROOT" tools "$ET_MPW_ALT_FILE" "$ET_OPENGL_ALT_FILE" "$ET_OPENGL_FILE"
cache "$ROOT" root "$ET_MPW_FILE"
run_setup "$ROOT"
expect_complete "an original and its alternate both cached: the original is used" "$ROOT"

# A tools/ copy that matches no pin is reported and stops setup, as for the
# original archives, even when the other archive could be downloaded.
make_setup_root "$ROOT"
cache "$ROOT" tools "$ET_OPENGL_FILE"
echo "damaged" > "$ROOT/tools/$ET_MPW_ALT_FILE"
run_setup "$ROOT" wget
ET_PROBLEMS=""
[ "$ET_STATUS" -eq 1 ] || ET_PROBLEMS="$ET_PROBLEMS; exit status $ET_STATUS, expected 1"
grep -q -F "tools/$ET_MPW_ALT_FILE does not match the SHA-256 pinned in retro68-versions.txt" "$ET_OUT" ||
    ET_PROBLEMS="$ET_PROBLEMS; the damaged copy was not reported"
grep -q -F "Error: no copy of $ET_MPW_FILE or $ET_MPW_ALT_FILE matches its pinned SHA-256." "$ET_OUT" ||
    ET_PROBLEMS="$ET_PROBLEMS; no 'no copy matches' error"
[ ! -e "$ROOT/logs/wget.log" ] || ET_PROBLEMS="$ET_PROBLEMS; wget was called"
[ ! -e "$ROOT/logs/unar.log" ] && [ ! -e "$ROOT/logs/python.log" ] ||
    ET_PROBLEMS="$ET_PROBLEMS; an archive was extracted"
[ "$(cat "$ROOT/tools/$ET_MPW_ALT_FILE")" = damaged ] || ET_PROBLEMS="$ET_PROBLEMS; the damaged copy was changed"
if [ -z "$ET_PROBLEMS" ]; then
    pass "a damaged alternate in tools/: setup stops before downloading anything"
else
    fail "a damaged alternate in tools/: setup stops before downloading anything" "${ET_PROBLEMS#; }"
fi

# The originals cannot be downloaded (the stub wget has no fixture for them).
ET_EXTRACTED="tools/$ET_MPW_ALT_FILE tools/$ET_OPENGL_ALT_FILE"
make_setup_root "$ROOT"
rm "$ROOT/fixtures/$ET_MPW_FILE" "$ROOT/fixtures/$ET_OPENGL_FILE"
run_setup "$ROOT" wget
expect_complete "no archive cached, originals not downloadable: the alternates are downloaded" \
    "$ROOT" "$ET_MPW_URL" "$ET_MPW_ALT_URL" "$ET_OPENGL_URL" "$ET_OPENGL_ALT_URL"
grep -q -F "Could not download $ET_MPW_FILE from $ET_MPW_URL." "$ET_OUT" &&
    grep -q -F "Could not download $ET_OPENGL_FILE from $ET_OPENGL_URL." "$ET_OUT" &&
    pass "a failed download of an original is reported before its alternate is tried" ||
    fail "a failed download of an original is reported before its alternate is tried"

ET_EXTRACTED="tools/$ET_MPW_ALT_FILE tools/$ET_OPENGL_FILE"
make_setup_root "$ROOT"
cache "$ROOT" tools "$ET_OPENGL_FILE"
echo "another archive" > "$ROOT/fixtures/$ET_MPW_FILE"
run_setup "$ROOT" wget
expect_complete "a download of an original that does not match: its alternate is downloaded" \
    "$ROOT" "$ET_MPW_URL" "$ET_MPW_ALT_URL"
grep -q -F "The download of $ET_MPW_FILE from $ET_MPW_URL was discarded." "$ET_OUT" &&
    [ ! -e "$ROOT/tools/$ET_MPW_FILE" ] && [ ! -e "$ROOT/tools/$ET_MPW_FILE.part" ] &&
    pass "the download that did not match was discarded" ||
    fail "the download that did not match was discarded"

make_setup_root "$ROOT"
rm "$ROOT/fixtures/$ET_MPW_FILE" "$ROOT/fixtures/$ET_MPW_ALT_FILE"
cache "$ROOT" tools "$ET_OPENGL_FILE"
run_setup "$ROOT" wget
grep -q -F "Error: could not obtain $ET_MPW_FILE or $ET_MPW_ALT_FILE." "$ET_OUT" && [ "$ET_STATUS" -eq 1 ] &&
    [ ! -e "$ROOT/logs/unar.log" ] && [ ! -e "$ROOT/logs/build-toolchain.log" ] &&
    [ -z "$(find "$ROOT/tools" -maxdepth 1 -name '*.part*')" ] &&
    pass "neither MPW archive downloadable: setup stops before extracting anything" ||
    fail "neither MPW archive downloadable: setup stops before extracting anything"
ET_EXTRACTED=""

# --- A Macintosh Repository alternate comes through its download page's form. ---
# The page's token has the characters setup must escape (+, / and =), and its
# action URL an &amp;.
ET_FORM_URL="https://www.macintoshrepository.org/download.php?id=20277"
ET_FORM_ACTION="https://www.macintoshrepository.org/download.php?id=20277&t=1"
form_root() { # ROOT: the MPW original cannot be downloaded; its alternate is on a download page
    local root="$1"
    make_setup_root "$root"
    rm "$root/fixtures/$ET_MPW_FILE"
    sed -i "s|^MPW_ALT_URL=.*|MPW_ALT_URL=$ET_FORM_URL|" "$root/retro68-versions.txt"
    cp "$root/fixtures/$ET_MPW_ALT_FILE" "$root/fixtures/form-file"
    printf '%s\n' "d=ab%2Bc%2Fd%3D&via_http=1" > "$root/fixtures/form-post"
    cache "$root" tools "$ET_OPENGL_FILE"
}

ET_EXTRACTED="tools/$ET_MPW_ALT_FILE tools/$ET_OPENGL_FILE"
form_root "$ROOT"
cat > "$ROOT/fixtures/form-page.html" <<'PAGE'
<html><body>
<form id="d_form1" action="https://www.macintoshrepository.org/download.php?id=20277&amp;t=1" method="post">
<input type="hidden" name="d" value="ab+c/d=">
<input type="submit" value="Download">
</form>
</body></html>
PAGE
run_setup "$ROOT" wget
expect_complete "an alternate on a Macintosh Repository page: setup posts its form with the page's cookie" \
    "$ROOT" "$ET_MPW_URL" "$ET_FORM_URL" "$ET_FORM_ACTION"
[ "$(cat "$ROOT/logs/post.log" 2> /dev/null)" = "d=ab%2Bc%2Fd%3D&via_http=1" ] &&
    [ -z "$(find "$ROOT/tools" -maxdepth 1 \( -name '*.cookies' -o -name '*.page' \))" ] &&
    pass "the form's token is escaped, and the page and cookie are removed" ||
    fail "the form's token is escaped, and the page and cookie are removed" \
        "posted [$(cat "$ROOT/logs/post.log" 2> /dev/null)]; left: $(find "$ROOT/tools" -maxdepth 1 \( -name '*.cookies' -o -name '*.page' \) | tr '\n' ' ')"
ET_EXTRACTED=""

form_root "$ROOT"
printf '<html><body>No form today.</body></html>\n' > "$ROOT/fixtures/form-page.html"
run_setup "$ROOT" wget
grep -q -F "$ET_FORM_URL showed no download form" "$ET_OUT" && [ "$ET_STATUS" -eq 1 ] &&
    [ ! -e "$ROOT/logs/post.log" ] && [ ! -e "$ROOT/logs/unar.log" ] && [ ! -e "$ROOT/logs/build-toolchain.log" ] &&
    pass "a download page with no form: setup posts nothing and stops before extracting anything" ||
    fail "a download page with no form: setup posts nothing and stops before extracting anything"

if [ "$ET_FAILED" -ne 0 ]; then
    echo "setup_retro68.sh offline tests FAILED"
    exit 1
fi
echo "All setup_retro68.sh offline tests passed."
