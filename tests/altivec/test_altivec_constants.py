"""cmake/altivec_constants.py finds vector loads and stores through TOC addresses.

Quake III's test (its #593), for ET's build."""
from pathlib import Path
import importlib.util
import stat
import subprocess
import sys
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[2]
SCRIPT = ROOT / "cmake/altivec_constants.py"
spec = importlib.util.spec_from_file_location("altivec_constants", SCRIPT)
altivec_constants = importlib.util.module_from_spec(spec)
spec.loader.exec_module(altivec_constants)

# Retro68's objdump, as the build runs it; a constant from the pool
POOL = """
00000194 <.RB_DiffuseColors_AltiVec>:
 194:\t94 21 ff 40 \tstwu    r1,-192(r1)
 268:\t81 02 00 00 \tlwz     r8,0(r2)
 26c:\t39 28 00 10 \taddi    r9,r8,16
 280:\t7c 80 48 ce \tlvx     v4,0,r9
 2e4:\t7c 03 41 ce \tstvx    v0,r3,r8
"""
# the TOC register written again first, and a vector from the stack
CLEAN = """
00000000 <.S_PaintSamples_AltiVec>:
   0:\t94 21 ff c0 \tstwu    r1,-64(r1)
  10:\t81 62 00 04 \tlwz     r11,4(r2)
  14:\tc0 2b 00 00 \tlfs     f1,0(r11)
  18:\t39 60 00 20 \tli      r11,32
  28:\t7d 41 58 0e \tlvewx   v10,r1,r11
  dc:\t7c 00 50 ce \tlvx     v0,0,r10
"""

# the address reaches the load when the branch is taken (CodeRabbit on #593)
BRANCH = """
00000000 <.f>:
   0:\t81 02 00 00 \tlwz     r8,0(r2)
   4:\t41 82 00 08 \tbeq     c <.f+0xc>
   8:\t39 00 00 20 \tli      r8,32
   c:\t7c 80 40 ce \tlvx     v4,0,r8
  10:\t4e 80 00 20 \tblr
"""
# the same, with the clean path reaching the load first
JOIN = """
00000000 <.f>:
   0:\t39 00 00 20 \tli      r8,32
   4:\t41 82 00 08 \tbeq     c <.f+0xc>
   8:\t81 02 00 00 \tlwz     r8,0(r2)
   c:\t7c 80 40 ce \tlvx     v4,0,r8
  10:\t4e 80 00 20 \tblr
"""
# kept on the stack, then rounded
SPILL = """
00000000 <.g>:
   0:\t81 22 00 04 \tlwz     r9,4(r2)
   4:\t91 21 00 18 \tstw     r9,24(r1)
   8:\t39 20 00 00 \tli      r9,0
   c:\t81 41 00 18 \tlwz     r10,24(r1)
  10:\t55 4a 00 36 \trlwinm  r10,r10,0,0,27
  14:\t7c 00 50 ce \tlvx     v0,0,r10
  18:\t4e 80 00 20 \tblr
"""
# a loop back to a load whose register was written on every way there
LOOP = """
00000000 <.h>:
   0:\t81 22 00 00 \tlwz     r9,0(r2)
   4:\tc0 29 00 00 \tlfs     f1,0(r9)
   8:\t39 20 00 10 \tli      r9,16
   c:\t7c 03 48 ce \tlvx     v0,r3,r9
  10:\t42 00 ff fc \tbdnz    c <.h+0xc>
  14:\t4e 80 00 20 \tblr
"""


def offsets(listing):
    return [(f, o) for f, o, _ in altivec_constants.toc_vector_accesses(listing)]


class AltiVecConstants(unittest.TestCase):
    def test_a_constant_from_the_pool_is_found(self):
        self.assertEqual(offsets(POOL), [(".RB_DiffuseColors_AltiVec", "ec"), (".RB_DiffuseColors_AltiVec", "150")])

    def test_registers_written_again_are_not(self):
        self.assertEqual(offsets(CLEAN), [])
        self.assertEqual(offsets(LOOP), [])

    def test_an_address_around_a_branch_is_found(self):
        self.assertEqual(offsets(BRANCH), [(".f", "c")])
        self.assertEqual(offsets(JOIN), [(".f", "c")])

    def test_an_address_through_the_stack_is_found(self):
        self.assertEqual(offsets(SPILL), [(".g", "14")])

    def run_script(self, listing, objects, objdump_script=None):
        with tempfile.TemporaryDirectory() as work:
            work = Path(work)
            objdump = work / "objdump"
            (work / "listing.txt").write_text(listing)
            # it fails on anything but an object, as the real one does
            objdump.write_text(objdump_script or
                               f"#!/bin/sh\ncase \"$3\" in *.d) exit 1;; esac\ncat '{work / 'listing.txt'}'\n")
            objdump.chmod(objdump.stat().st_mode | stat.S_IEXEC)
            for name in objects:
                path = work / "CMakeFiles/ET.dir/src" / name
                path.parent.mkdir(parents=True, exist_ok=True)
                path.write_bytes(b"")
            return subprocess.run([sys.executable, str(SCRIPT), str(objdump), str(work / "CMakeFiles/ET.dir")],
                                  capture_output=True, text=True)

    def test_the_build_fails_on_one(self):
        result = self.run_script(POOL, ["renderer/tr_altivec.c.obj"])
        self.assertEqual(result.returncode, 1)
        self.assertIn("tr_altivec.c.obj: .RB_DiffuseColors_AltiVec+0xec: lvx v4,0,r9", result.stderr)

    def test_the_build_passes_clean_objects(self):
        # with CMake's dependency files beside them, which objdump can't read
        result = self.run_script(CLEAN, ["client/snd_altivec.c.obj", "client/snd_altivec.c.obj.d",
                                         "renderer/tr_altivec.c.obj"])
        self.assertEqual((result.returncode, result.stderr), (0, ""))

    def test_the_build_fails_without_the_objects(self):
        result = self.run_script(CLEAN, ["renderer/tr_shade.c.obj"])
        self.assertEqual(result.returncode, 1)
        self.assertIn("no *_altivec.c objects", result.stderr)

    def test_an_objdump_that_cannot_run_is_reported(self):
        # as after a host upgrade: objdump can't load a shared library (Quake III's #594)
        result = self.run_script(CLEAN, ["renderer/tr_altivec.c.obj"], "#!/bin/sh\n"
                                 "echo 'objdump: error while loading shared libraries: libzstd.so.1' >&2\nexit 127\n")
        self.assertEqual(result.returncode, 1)
        self.assertIn("libzstd.so.1", result.stderr)
        self.assertIn("check_retro68.sh", result.stderr)
        self.assertNotIn("Traceback", result.stderr)

    def test_cmake_runs_it_before_makepef(self):
        cmake = (ROOT / "cmake/EtMac.cmake").read_text()
        pef = cmake.index("add_custom_command(OUTPUT ET.pef")
        check = cmake.index('"${CMAKE_SOURCE_DIR}/cmake/altivec_constants.py" "${RETRO68_OBJDUMP}"', pef)
        self.assertLess(check, cmake.index('COMMAND "${RETRO68_MAKEPEF}"', pef))


if __name__ == "__main__":
    unittest.main()
