# Building for Mac OS 9

The build makes one PowerPC Classic application with Retro68: the engine and the
`legacy` modules in a single PEF.

## Toolchain

The same pinned Retro68 as the Quake III port (`retro68-versions.txt`, GCC 12.2.0).
`./setup_retro68.sh` builds it into `tools/`. A copy of a finished `tools/Retro68-build`
works too, with `tools/Retro68-src/Console` and
`tools/Retro68-src/InterfacesAndLibraries/SharedLibraries` beside it.

`setup_retro68.sh` and `retro68-versions.txt` are Quake III's, unchanged (through its #607), and so is
`ndif_extract.py` but for one check: it also refuses a name that Windows would read as on another
drive (`D:name`), which would land outside the folder it extracts to. The
file pins the Retro68 commit, its submodules and the SHA-256 of each SDK archive. Each SDK comes
from either of two archives, each with its own pin, in any mix:

| SDK | Original (Macintosh Garden) | Alternate (Macintosh Repository) |
| --- | --- | --- |
| MPW Universal Interfaces 3.4 | `MPW_fully_updated.sit` | `InterfacesAndLibraries.zip` (item 20277) |
| OpenGL SDK 1.2 | `OpenGL_SDK_1.2.sit` | `OpenGL_SDK_1.2.img_.bin` (item 20119) |

Quake III found the Macintosh Garden URLs answering 404 in December 2026. The alternates are not
the same bytes: the zip is MPW's `Interfaces&Libraries` folder, and the `.img_.bin` is Apple's
Disk Copy 6 (NDIF) image of the OpenGL SDK volume. Quake III accepts them because a toolchain set
up from them builds its products with no new warnings; no toolchain has been set up from them
for this tree. unar extracts the zip, and `ndif_extract.py` lays out the disk image's files and
resource forks as unar would, which needs `python3` for that image only.

For each SDK, setup looks for the original in `tools/`, then at the repository root, then for
the alternate in the same places. Otherwise it downloads the original, then, if that fails or
does not match, the alternate, each to `tools/<name>.part`. A Macintosh Repository URL is that
site's download page, and setup posts its download form as a browser does. Neither SDK is
extracted until both match their pins, and each archive is hashed again right before it is
extracted. A copy in `tools/` that matches no pin stops setup before anything is downloaded; a
download that does not match is discarded. `tests/package/setup_offline.sh` runs these cases with
stubs and no network.

## Checking and rebuilding the toolchain

`check_retro68.sh` checks that the toolchain still runs on this host, as Quake III's does. Finding
the programs is not enough: after a host OS upgrade `powerpc-apple-macos-gcc --version` can still
work while `cc1`, `ar`, Rez or MakeImport can no longer load their shared libraries, and CMake
then reports only that the compiler identification is unknown. In a scratch directory under
`${TMPDIR:-/var/tmp}`, the check runs `gcc --version`, compiles a C file with the build's C flags
and a C++ file with `-fsigned-char` alone, archives the object, and runs `ld --version` and
`objdump --version`, since the AltiVec check below reads objects with objdump. It also starts
MakePEF, MakeImport and Rez. Without `--tools-only` it then links a small program with
`-lm -lInterfaceLib`, converts it with MakePEF and has Rez make an application of it.

- Exit status 1: the toolchain is broken. The message names the step and quotes the tool's
  output, and on hosts with `ldd` lists every library the toolchain cannot find.
- Exit status 3: the check itself could not run, for example in a missing, read-only or full
  `TMPDIR`, or after a signal. That says nothing about the toolchain.

`build_mac.sh` runs it before CMake, as Quake III's does, on the toolchain that
`cmake/Retro68.toolchain.cmake` will use: `tools/Retro68-build`, or else the Retro68 whose
`powerpc-apple-macos-gcc` is on `PATH`. On any status but 0 the build stops there, with the
check's message. A `build-mac` that CMake has configured keeps the compiler it found then, so the
check can then pass on one toolchain while the build uses another: after switching toolchains, or
building `tools/Retro68-build` where a Retro68 on `PATH` was used before, remove `build-mac`. `setup_retro68.sh` runs it with `--tools-only` before resuming a build into an
existing `tools/`, and if it reports status 1, moves that toolchain aside and rebuilds it all. Run
`bash check_retro68.sh [tools/Retro68-build]` by hand when the AltiVec check says objdump could
not read an object.

## Build

```sh
./build_mac.sh                  # -O2, the default
./build_mac.sh --bringup        # -O0, easier to read in MacsBug, as Quake III's --bringup
```

`-fwrapv -fno-delete-null-pointer-checks -ffp-contract=off` go with any `-O`, as in Quake III's
port: id's code assumes wrapping overflow, low memory is mapped on Mac OS 9 so NULL checks must
stay, and no fused multiply-add keeps movement matching x86 servers. The renderer is built with
`-ffp-contract=fast` instead, as in Quake III's port, since nothing it computes has to match a
peer bit for bit (see `cmake/EtMac.cmake`). ET adds
`-fno-aggressive-loop-optimizations`, after GCC dropped a loop's bound that id tested just after
the array it guards, which crashed map changes. build_mac.sh sets
`ET_OPT` on every run, `-O0` with `--bringup` and `-O2` without, so the CMake cache never keeps
the last one. An `-DET_OPT=` among the options wins over both.

`src/client/snd_altivec.c` and `src/renderer/tr_altivec.c` alone are built with
`-maltivec -mabi=altivec -mvrsave`, as in Quake III's port (its #593): the mixer's inner loop
and the MD3 and MDC model positions. A G3 never runs them: `Sys_HasAltiVec` asks Gestalt and
checks that data and the stack are at multiples of 16, and `com_altivec 0` leaves them out.
Before MakePEF, `cmake/altivec_constants.py` fails the build if their code loads or stores a
vector through an address from the TOC: GCC puts vector constants it can't build in registers
there, XCOFF data is only aligned to 8, and AltiVec loads ignore an address's low four bits.
`tests/altivec/run.sh` checks both loops against the C ones under qemu-user, in the `et-ppc`
image (`scripts/ppc.sh`). Quake III's diffuse light and dlight loops are not here: ET looks
diffuse colors up in a table, and its dlight passes are other loops.

| Output, in `build-mac/` | Use |
| --- | --- |
| `ET.bin` | MacBinary, for the Mac |
| `ET.xcoff` | Symbols for crash reports. Keep the one from the same build |
| `ET.ad`, `%ET.ad` | AppleDouble pair |
| `ET.static-modules.txt` | The module reset ranges and duplicate-symbol check |

## Things that differ from Quake III's build

- **Symbols.** Each module's globals are renamed by `legacy/static/rename_<module>.h`.
- **TOC.** The image needs about 85 KB of TOC and XCOFF allows 64 KB, so modules build
  with `-mminimal-toc`. Module code pays one extra load for its first global access
  in each function.
- **Platform header.** `legacy/static/mac_platform.h` stands in for the parts of
  `q_platform.h` that do not know Classic Mac OS, so that file stays as released.
- **Warnings.** Engine and platform code build with no warnings. The vendored modules
  build with `-w`.
- **Partition.** The SIZE resource in `src/mac9/mac_resources.r` is 264 MiB minimum and
  293 MiB preferred. Do not raise it casually: OpenGL's texture copies live in
  temporary memory outside the partition, and a Mac needs RAM left for them.
- **Changes to the mod.** `MAX_ANIMSCRIPT_MODELS` is 8, not 32, which saves 54 MB. The
  fixes in `scripts/legacy-patches/*.patch` are to the mod's own code, for what a server's pk3
  can reach (see `docs/security-provenance.md`). `scripts/sync_legacy.sh` applies them all after
  copying a release, and stops if a patch no longer applies. A patch that adds a global needs
  `scripts/gen_static_renames.py` re-run.

## Packaging

```sh
./build_mac.sh package             # -O2, a package that starts the game normally
./build_mac.sh package --bringup   # -O0, with the stage 1 files of docs/target-run.md
```

This needs `genisoimage` or `mkisofs`, and the game data in `$ET_DATA_DIR`, which holds `etmain/`
and `legacy/` and defaults to `~/et-data/run/base`. The data is never committed. Each file must
match `mac-data/game-data.sha256`, so a demo pak or another mod release is refused before the
build starts. The paks are at `https://mirror.etlegacy.com/etmain/`, and the mod pk3 is in the
ET: Legacy v2.86.2 release.

The image is a genisoimage HFS/ISO hybrid, wrapped by `ndif_image.py` as a Disk Copy read/write
(NDIF) image typed `dimg`/`ddsk`, so the Disk Copy in Mac OS 9 mounts it. The script is Quake
III's (`4aee5454`), copied verbatim; keep the two the same. Its docstring has the layout, which was
read back from images Disk Copy 6.3.3 made.

`release_mac/` is rebuilt from nothing each time, and the image is read back:
the application must match the build, and the data must match the checksums. `docs/target-run.md` lists the
output. A plain build needs no game data.

Every build also writes `build-mac/ET.manifest.txt` with the PEF's SHA-256 and the toolchain,
and `cmake/mac_partition.py` fails it if the SIZE minimum cannot hold the linked image and the
engine's fixed demand with headroom. `retro68_commit` reads `unknown` when `tools/Retro68-src`
has no git checkout, as it does here, and `retro68_pinned` is then `no`.

`tests/package/run.sh` checks the refusals, the partition arithmetic, the Disk Copy image and the
reproducible dates and paths. There is no CI, so run it
by hand after changing a memory default.

A clean build of one commit gives the same bytes in any directory and on any day, the PEF,
`ET.bin` and the install image alike, as Quake III's does (its #578). `cmake/EtPrefixMap.cmake`
keeps the checkout path out of the PEF, and `build_mac.sh` sets `SOURCE_DATE_EPOCH`
to the commit's time, unless the caller set it, for `__DATE__` and every date in the
containers. `ET.xcoff` still names the checkout. An incremental build can differ: objects compiled for an earlier commit keep its
`__DATE__`. `mac_app.py set-dates` also zeroes the image's slack, where genisoimage leaves
uninitialized memory; `package_mac.sh` then checks the volume's
header and catalog records, the application's forks and the data.

`package.txt` records the commit (`commit=`), whether the tree was modified (`tree=`), `ET_OPT`
(`opt=`), whether it has the stage 1 files (`bringup=`), the PEF's SHA-256 and each file's.
`./build_mac.sh package --bringup -DET_OPT=-O2` is an optimized build with the stage 1 files; it
needs the `-DET_OPT=-O2` on every run, or the next `--bringup` is `-O0` again. The next package deletes `release_mac/`, including the symbols
of the image already on the Mac, so copy `symbols/` somewhere first if that image is still in use.
