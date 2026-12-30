# Enemy Territory for Mac OS 9

id's Wolfenstein: Enemy Territory 2.60 GPL engine (`src/`) with the ET: Legacy v2.86.2 `legacy`
mod linked in (`legacy/`), built as one PowerPC Classic application with Retro68. The Mac layer
(`src/mac9`) comes from the Quake III Arena port, github.com/jm2/Quake-III-Arena.

## Where things are written down

- `docs/port-plan.md`: what the port is, what was verified and how, and open items.
- `docs/building-mac-os9.md`: the toolchain, the build, packaging, and how this build differs
  from Quake III's.
- `docs/target-run.md`: installing on a Mac, the logs, and the bring-up stages.
- `docs/security-provenance.md`: every fix taken from ET: Legacy or Quake III, what proves it,
  what is not done, and every Quake III commit and PR checked against this tree.
- `tests/compat/README.md`: the runs against retail ET and an ET: Legacy server.

Keep them current in the same change as the code. There is no CI, so the tests are run by hand.

## Taking work from Quake III

The two ports are kept in step. For each Quake III PR, merged or draft:

1. Find the same code here. It often differs: the renderer has MDC, MDS and MDM models and
   Ridah's image cache, and the world load has a hunk and zone preflight.
2. Port what applies, with a test in this tree's style. Commit messages name the PR and its
   commits, for example "Quake III's port did this in its #593 (8212d9e1, merged as 4149a957)".
3. Add a row to "Quake III engine commits since the copy point" in
   `docs/security-provenance.md` (Ported, Taken, Already here, or Does not apply, and why), and
   move that section's "checked through" commit.

`src/mac9` follows Quake III's `code/mac` separately: copy the changes so the files stay the
same as Quake III's, line endings aside, and update the sync commit in that section and in
`docs/port-plan.md`.

Facts that decide many of these:

- No QVM ever runs. `qagame`, `cgame` and `ui` are the `legacy` modules, linked in
  (`src/qcommon/sys_static_modules.c`) and created with `VMI_NATIVE`.
- `legacy` never starts botlib (its `BOTLIB_SETUP` trap is a dummy), so no AAS, chat or weight
  file is read. Only botlib's script preprocessor runs, for the menus.
- `legacy` is kept as released, apart from `MAX_ANIMSCRIPT_MODELS` and the fixes in
  `scripts/legacy-patches`, which `scripts/sync_legacy.sh` applies, and builds with `-w`. A change
  to its code goes in a patch there, and `scripts/gen_static_renames.py` is re-run when it adds a
  global. Engine and Mac code build with no warnings.

## Tests

| Runner | Needs |
| --- | --- |
| `tests/security/run.sh` | gcc with ASan and UBSan, make, python3, and the OpenGL headers (`libgl-dev`) |
| `tests/mac/run.sh` | gcc with ASan and UBSan |
| `tests/altivec/run.sh` | `powerpc-linux-gnu-gcc`, `qemu-ppc-static` and `libgl-dev` (Ubuntu's cross compiler reads `/usr/include`), or the `et-ppc` podman image (`scripts/ppc.sh`); it skips with neither |
| `tests/package/run.sh` | python3, cmake, git, and `genisoimage` or `mkisofs` |
| `tests/compat/*.sh`, `tests/host/ppc_connect.sh` | game data in `~/et-data`, which is never committed (see their docs) |

In a fresh Ubuntu container, `apt-get install gcc make python3 cmake git libgl-dev genisoimage
gcc-powerpc-linux-gnu gcc-12-powerpc-linux-gnu libc6-dev-powerpc-cross qemu-user-static` provides
the first four.
On 2026-12-29 those four passed in such a container, the security runner in under three minutes.
`tests/package/setup_offline.sh`, added later that day, links the host's programs into a PATH of
its own, so an `rm` wrapper first on PATH (Claude Code's cloud sessions have one) leaves setup
with no `rm`: 17 of its 25 checks then fail with status 127 or for files that `rm` would have
removed. Quake III's own copy, without this tree's two download-form cases, fails 15 of 22 there.
`powerpc-linux-gnu-gcc-12` with the Mac build's flags is also the closest stand-in for Retro68's
GCC 12.2 when checking for warnings. The Mac build itself needs Retro68 in `tools/`
(`./setup_retro68.sh`, then `./build_mac.sh`).
