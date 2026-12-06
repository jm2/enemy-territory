"""The build's reproducible dates: mac_app.py finalize and set-dates, and two
install images made from the same files at different times. From Quake III's
tests/test_packaging_tools.py (its #578), with ET's names. Run with python3 -I -B.
"""
import binascii
import contextlib
from datetime import datetime, timedelta, timezone
import filecmp
import io
import os
from pathlib import Path
import shutil
import struct
import subprocess
import sys
import tempfile
import time
import unittest
from unittest import mock

REPO = Path(__file__).resolve().parent.parent.parent
sys.path.insert(0, str(REPO))
import mac_app  # noqa: E402
import ndif_image  # noqa: E402

# package_mac.sh's
MAPPING = (REPO / "scripts" / "package_mac.sh").read_text().split("<<'M'\n", 1)[1].split("M\n", 1)[0]

PEF = b"Joy!peffpwpc" + bytes(range(256)) * 2


def build_cfrg(architecture=b"pwpc", usage=1, location=1):
    name = b"\x02ET"
    member_size = (42 + len(name) + 3) & ~3
    member = struct.pack(">4sIIIIHBBIIIIH", architecture, 0, 0, 0, 1 << 20, 0,
                         usage, location, 0, 0, 0, 0, member_size) + name
    return (struct.pack(">IIIIIIII", 0, 0, 1, 0, 0, 0, 0, 1)
            + member.ljust(member_size, b"\0"))


def build_resource_fork(resources):
    """Resource fork bytes for {type: [(id, name or None, data), ...]}."""
    data, names, references, type_entries = bytearray(), bytearray(), bytearray(), []
    type_list_length = 2 + 8 * len(resources)
    for resource_type, items in resources.items():
        type_entries.append(struct.pack(
            ">4sHH", resource_type.encode("mac_roman"), len(items) - 1,
            type_list_length + len(references)))
        for resource_id, name, body in items:
            name_offset = 0xFFFF
            if name is not None:
                name_offset = len(names)
                names += bytes([len(name)]) + name.encode("mac_roman")
            references += struct.pack(">hHII", resource_id, name_offset, len(data), 0)
            data += struct.pack(">I", len(body)) + body
    type_list = (struct.pack(">H", (len(resources) - 1) & 0xFFFF)
                 + b"".join(type_entries) + references)
    data_offset, map_offset = 256, 256 + len(data)
    map_length = 28 + len(type_list) + len(names)
    header = struct.pack(">IIII", data_offset, map_offset, len(data), map_length)
    resource_map = (header + bytes(8) + struct.pack(">HH", 28, 28 + len(type_list))
                    + type_list + names)
    return header + bytes(data_offset - 16) + data + resource_map


def launchable_resources(**overrides):
    resources = {
        "cfrg": [(0, None, build_cfrg())],
        "SIZE": [(-1, None, bytes(10))],
        "BNDL": [(128, None, b"WfET" + bytes(8))],
        "FREF": [(128, None, b"APPL" + bytes(3))],
        "ICN#": [(128, "ET", bytes(256))],
        "ics#": [(128, "ET", bytes(64))],
        "icl8": [(128, "ET", bytes(1024))],
        "ics8": [(128, "ET", bytes(256))],
    }
    for resource_type, items in overrides.items():
        if items:
            resources[resource_type] = items
        else:
            del resources[resource_type]
    return build_resource_fork(resources)


def rez_macbinary(name, data, resource_fork, flags=0):
    """A MacBinary header laid out the way Retro68's Rez writes it."""
    header = bytearray(128)
    header[1] = len(name)
    header[2:2 + len(name)] = name.encode("mac_roman")
    header[65:73] = b"APPLWfET"
    header[73] = flags >> 8
    struct.pack_into(">II", header, 83, len(data), len(resource_fork))
    struct.pack_into(">H", header, 124, binascii.crc_hqx(bytes(header[:124]), 0))
    return (bytes(header) + data.ljust((len(data) + 127) & ~127, b"\0")
            + resource_fork.ljust((len(resource_fork) + 127) & ~127, b"\0"))


def rez_appledouble(resource_fork):
    """A %Name AppleDouble header laid out the way Retro68's Rez writes it."""
    finder_offset = 50 + len(resource_fork)
    return (struct.pack(">II16sH", 0x00051607, 0x00020000, bytes(16), 2)
            + struct.pack(">III", 2, 50, len(resource_fork))
            + struct.pack(">III", 9, finder_offset, 32)
            + resource_fork + b"APPLWfET" + bytes(24))


def hfs_image(name, data, resource_fork, flags=0, parent_id=2):
    """A minimal HFS volume: one catalog leaf holding one file record."""
    block, first_sector, catalog_blocks = 512, 4, 2
    data_blocks = max(1, -(-len(data) // block))
    resource_start = catalog_blocks + data_blocks
    total_blocks = resource_start + max(1, -(-len(resource_fork) // block))
    image = bytearray(first_sector * 512 + total_blocks * block)
    struct.pack_into(">2s", image, 1024, b"BD")
    struct.pack_into(">I", image, 1024 + 0x14, block)
    struct.pack_into(">H", image, 1024 + 0x1C, first_sector)
    struct.pack_into(">IHH", image, 1024 + 0x92, catalog_blocks * block, 0,
                     catalog_blocks)

    catalog = first_sector * 512
    struct.pack_into(">IIBBHH", image, catalog, 0, 0, 1, 0, 3, 0)
    struct.pack_into(">HIIIIHHII", image, catalog + 14, 1, 1, 1, 1, 1, block, 37, 2, 0)

    encoded = name.encode("mac_roman")
    key = struct.pack(">BBIB", 6 + len(encoded), 0, parent_id, len(encoded)) + encoded
    key += b"\0" * (len(key) & 1)
    record = bytearray(102)
    record[0] = 2
    record[4:12] = b"APPLWfET"
    struct.pack_into(">H", record, 12, flags)
    struct.pack_into(">I", record, 26, len(data))
    struct.pack_into(">I", record, 36, len(resource_fork))
    struct.pack_into(">HH", record, 74, catalog_blocks, data_blocks)
    struct.pack_into(">HH", record, 86, resource_start, total_blocks - resource_start)
    leaf = catalog + block
    struct.pack_into(">IIBBHH", image, leaf, 0, 0, 0xFF, 1, 1, 0)
    image[leaf + 14:leaf + 14 + len(key) + len(record)] = key + record
    struct.pack_into(">HH", image, leaf + block - 4, 14 + len(key) + len(record), 14)

    data_offset = catalog + catalog_blocks * block
    image[data_offset:data_offset + len(data)] = data
    resource_offset = catalog + resource_start * block
    image[resource_offset:resource_offset + len(resource_fork)] = resource_fork
    return bytes(image)


def run_mac_app(*argv):
    stdout, stderr = io.StringIO(), io.StringIO()
    with contextlib.redirect_stdout(stdout), contextlib.redirect_stderr(stderr):
        status = mac_app.main([str(argument) for argument in argv])
    return status, stdout.getvalue(), stderr.getvalue()


def stamp_macbinary_dates(path, mac_time):
    """Store mac_time where Rez stores the time it ran."""
    header = bytearray(path.read_bytes())
    struct.pack_into(">II", header, 91, mac_time, mac_time)
    struct.pack_into(">H", header, 124, binascii.crc_hqx(bytes(header[:124]), 0))
    path.write_bytes(header)


def iso9660_descriptor(kind, date):
    descriptor = bytearray(2048)
    descriptor[0:7] = bytes([kind]) + b"CD001\x01"
    if kind != 255:
        for offset, value in ((813, date), (830, date), (847, b"0" * 16),
                              (864, date)):
            descriptor[offset:offset + 17] = value + b"\0"
    return descriptor


def stamped_hybrid_image(mac_time, garbage):
    """An HFS image dated mac_time, the way genisoimage leaves its hybrids.

    The master directory block, its copy 1 KB before the end, and the file
    record carry mac_time; the catalog leaf node's free space holds garbage;
    sector 16 holds an ISO 9660 volume descriptor dated mac_time.
    """
    image = bytearray(hfs_image("ET", PEF, launchable_resources()))
    struct.pack_into(">II", image, 1024 + 2, mac_time, mac_time)
    stream = io.BytesIO(bytes(image))
    volume = mac_app._HfsVolume("image", stream)
    record_offset, _ = volume.find("ET")
    struct.pack_into(">II", image, record_offset + 44, mac_time, mac_time)
    leaf_offset, leaf = next(volume.leaf_nodes())
    free_start = struct.unpack_from(">H", leaf, len(leaf) - 4)[0]
    image[leaf_offset + free_start:leaf_offset + len(leaf) - 4] = (
        garbage * len(leaf))[:len(leaf) - 4 - free_start]

    date = (datetime(1904, 1, 1, tzinfo=timezone.utc)
            + timedelta(seconds=mac_time)).strftime("%Y%m%d%H%M%S00").encode()
    image = image.ljust(16 * 2048, b"\0")
    image += iso9660_descriptor(1, date) + iso9660_descriptor(255, date)
    alternate = bytearray(1024)
    alternate[:162] = image[1024:1024 + 162]
    return bytes(image + alternate)


@contextlib.contextmanager
def with_source_date_epoch(value):
    """Set SOURCE_DATE_EPOCH to value, or remove it for None."""
    with mock.patch.dict(os.environ):
        os.environ.pop("SOURCE_DATE_EPOCH", None)
        if value is not None:
            os.environ["SOURCE_DATE_EPOCH"] = value
        yield


class ReproducibleDateTests(unittest.TestCase):
    """With SOURCE_DATE_EPOCH, the build's and package mode's
    containers carry it instead of the time Rez or genisoimage ran."""

    SOURCE_DATE_EPOCH = 1767225600
    EXPECTED = SOURCE_DATE_EPOCH + mac_app.MAC_EPOCH_OFFSET

    def write_outputs(self, directory, rez_time):
        directory.mkdir(parents=True)
        pef = directory / "ET.pef"
        pef.write_bytes(PEF)
        resource_fork = launchable_resources()
        outputs = (directory / "ET.bin", directory / "%ET.ad")
        outputs[0].write_bytes(rez_macbinary("ET", PEF, resource_fork))
        outputs[1].write_bytes(rez_appledouble(resource_fork))
        (directory / "ET.ad").write_bytes(PEF)
        stamp_macbinary_dates(outputs[0], rez_time)
        return pef, outputs

    def finalize(self, pef, outputs, source_date_epoch):
        with with_source_date_epoch(source_date_epoch):
            return run_mac_app("finalize", "--pef", pef, *outputs)

    def test_two_builds_in_different_directories_are_identical(self):
        root = Path(self.enterContext(tempfile.TemporaryDirectory()))
        runs = []
        for directory, rez_time in ((root / "a", 0xD0000000),
                                    (root / "checkout-b" / "build", 0xE0000001)):
            pef, outputs = self.write_outputs(directory, rez_time)
            status, _, stderr = self.finalize(pef, outputs, str(self.SOURCE_DATE_EPOCH))
            self.assertEqual(status, 0, stderr)
            runs.append(outputs)

        for first, second in zip(*runs):
            with self.subTest(container=first.name):
                self.assertEqual(first.read_bytes(), second.read_bytes())
        header = runs[0][0].read_bytes()[:128]
        self.assertEqual(struct.unpack_from(">II", header, 91),
                         (self.EXPECTED, self.EXPECTED))
        self.assertEqual(mac_app.load(str(runs[0][0])).flags, mac_app.K_HAS_BUNDLE)

    def test_dates_are_kept_without_source_date_epoch(self):
        root = Path(self.enterContext(tempfile.TemporaryDirectory()))
        for unset in (None, ""):
            with self.subTest(source_date_epoch=unset):
                pef, outputs = self.write_outputs(root / repr(unset), 0xD0000000)
                status, _, stderr = self.finalize(pef, outputs, unset)
                self.assertEqual(status, 0, stderr)
                header = outputs[0].read_bytes()[:128]
                self.assertEqual(struct.unpack_from(">II", header, 91),
                                 (0xD0000000, 0xD0000000))

                image = root / f"{unset!r}.img"
                original = stamped_hybrid_image(0xD0000000, b"\xAA")
                image.write_bytes(original)
                with with_source_date_epoch(unset):
                    self.assertEqual(run_mac_app("set-dates", image)[0], 0)
                self.assertEqual(image.read_bytes(), original)

    def test_invalid_source_date_epoch_fails_and_removes_outputs(self):
        root = Path(self.enterContext(tempfile.TemporaryDirectory()))
        for value, message in (("tomorrow", "is not an integer"),
                               ("-2082844801", "outside the Mac date range"),
                               ("2212122496", "outside the Mac date range")):
            with self.subTest(value=value):
                pef, outputs = self.write_outputs(root / value, 0xD0000000)
                status, _, stderr = self.finalize(pef, outputs, value)
                self.assertEqual(status, 1)
                self.assertIn(message, stderr)
                for output in outputs:
                    self.assertFalse(output.exists(), output.name)
                with with_source_date_epoch(value):
                    status, _, stderr = run_mac_app("set-dates", root)
                self.assertEqual(status, 1)
                self.assertIn(message, stderr)

    def test_set_dates_makes_install_images_identical(self):
        root = Path(self.enterContext(tempfile.TemporaryDirectory()))
        images = (root / "one.img", root / "two.img")
        images[0].write_bytes(stamped_hybrid_image(0xD0000000, b"\xAA"))
        images[1].write_bytes(stamped_hybrid_image(0xE0000001, b"\x55\x01"))
        with with_source_date_epoch(str(self.SOURCE_DATE_EPOCH)):
            status, _, stderr = run_mac_app("set-dates", *images)
        self.assertEqual(status, 0, stderr)
        self.assertEqual(images[0].read_bytes(), images[1].read_bytes())

        image = images[0].read_bytes()
        for mdb in (1024, len(image) - 1024):
            self.assertEqual(struct.unpack_from(">II", image, mdb + 2),
                             (self.EXPECTED, self.EXPECTED))
            self.assertEqual(struct.unpack_from(">I", image, mdb + 0x40)[0], 0)
        stream = io.BytesIO(image)
        volume = mac_app._HfsVolume("image", stream)
        _, record = volume.find("ET")
        self.assertEqual(struct.unpack_from(">III", record, 44),
                         (self.EXPECTED, self.EXPECTED, 0))
        _, leaf = next(volume.leaf_nodes())
        free_start = struct.unpack_from(">H", leaf, len(leaf) - 4)[0]
        self.assertEqual(leaf[free_start:len(leaf) - 4], bytes(len(leaf) - 4 - free_start))
        descriptor = image[16 * 2048:17 * 2048]
        for offset in (813, 830, 864):
            self.assertEqual(descriptor[offset:offset + 17], b"2026010100000000\0")
        self.assertEqual(descriptor[847:864], b"0" * 16 + b"\0")
        self.assertEqual(mac_app.load(str(images[0]), "ET").data, PEF)

    def test_set_dates_on_a_directory_sets_every_modification_time(self):
        root = Path(self.enterContext(tempfile.TemporaryDirectory()))
        tree = root / "content"
        (tree / "Enemy Territory" / "etmain").mkdir(parents=True)
        (tree / "Enemy Territory" / "etmain" / "pak0.pk3").write_bytes(b"pak")
        (tree / "Enemy Territory" / "%ET").write_bytes(b"ad")
        with with_source_date_epoch(str(self.SOURCE_DATE_EPOCH)):
            status, _, stderr = run_mac_app("set-dates", tree)
        self.assertEqual(status, 0, stderr)
        paths = [tree] + list(tree.rglob("*"))
        self.assertEqual(len(paths), 5)
        for path in paths:
            with self.subTest(path=path.name):
                self.assertEqual(path.stat().st_mtime, self.SOURCE_DATE_EPOCH)

    @unittest.skipUnless(hasattr(os, "symlink") and os.name == "posix",
                         "needs symbolic links")
    def test_set_dates_skips_links_where_their_own_time_cannot_be_set(self):
        """Native Windows Python has no lutimes: os.utime raises
        NotImplementedError for follow_symlinks=False there."""
        root = Path(self.enterContext(tempfile.TemporaryDirectory()))
        target = root / "outside.pk3"
        target.write_bytes(b"pak")
        os.utime(target, (1000000000, 1000000000))
        tree = root / "content"
        tree.mkdir()
        (tree / "pak0.pk3").write_bytes(b"pak")
        (tree / "link.pk3").symlink_to(target)
        real_utime = os.utime

        def windows_utime(path, times=None, *, follow_symlinks=True):
            if not follow_symlinks:
                raise NotImplementedError("utime: follow_symlinks unavailable on this platform")
            return real_utime(path, times)

        with mock.patch.object(mac_app.os, "utime", windows_utime), \
                mock.patch.object(mac_app.os, "supports_follow_symlinks", set()), \
                with_source_date_epoch(str(self.SOURCE_DATE_EPOCH)):
            status, _, stderr = run_mac_app("set-dates", tree)
        self.assertEqual(status, 0, stderr)
        self.assertEqual((tree / "pak0.pk3").stat().st_mtime, self.SOURCE_DATE_EPOCH)
        self.assertEqual(tree.stat().st_mtime, self.SOURCE_DATE_EPOCH)
        self.assertEqual(target.stat().st_mtime, 1000000000)

    def test_set_dates_neither_stamps_nor_walks_a_junction(self):
        # A Windows junction: os.path.isjunction says so, os.path.islink does
        # not, and os.walk before 3.12 would descend into it.
        root = Path(self.enterContext(tempfile.TemporaryDirectory()))
        tree = root / "content"
        (tree / "junction" / "inside").mkdir(parents=True)
        (tree / "junction" / "inside" / "file.pk3").write_bytes(b"pak")
        (tree / "pak0.pk3").write_bytes(b"pak")
        for entry in (tree / "junction", tree / "junction" / "inside",
                      tree / "junction" / "inside" / "file.pk3"):
            os.utime(entry, (1000000000, 1000000000))
        junction = str(tree / "junction")
        with mock.patch.object(mac_app.os.path, "isjunction",
                               lambda entry: os.path.normpath(entry) == junction, create=True), \
                with_source_date_epoch(str(self.SOURCE_DATE_EPOCH)):
            status, _, stderr = run_mac_app("set-dates", tree)
        self.assertEqual(status, 0, stderr)
        self.assertEqual((tree / "pak0.pk3").stat().st_mtime, self.SOURCE_DATE_EPOCH)
        for entry in (tree / "junction", tree / "junction" / "inside",
                      tree / "junction" / "inside" / "file.pk3"):
            self.assertEqual(entry.stat().st_mtime, 1000000000, entry)

    def test_set_dates_finds_junctions_without_isjunction(self):
        # Python 3.11 on Windows: no os.path.isjunction, so a junction is
        # found by its reparse point attribute in lstat.
        root = Path(self.enterContext(tempfile.TemporaryDirectory()))
        tree = root / "content"
        (tree / "junction" / "inside").mkdir(parents=True)
        (tree / "pak0.pk3").write_bytes(b"pak")
        os.utime(tree / "junction", (1000000000, 1000000000))
        os.utime(tree / "junction" / "inside", (1000000000, 1000000000))
        junction = os.path.normpath(str(tree / "junction"))
        real_lstat = os.lstat

        class Attributes:
            def __init__(self, result, attributes):
                self._result, self.st_file_attributes = result, attributes

            def __getattr__(self, name):
                return getattr(self._result, name)

        def windows_lstat(entry, *args, **kwargs):
            result = real_lstat(entry, *args, **kwargs)
            return Attributes(result, 0x400 if os.path.normpath(str(entry)) == junction else 0x10)

        saved = getattr(os.path, "isjunction", None)
        if saved is not None:
            del os.path.isjunction
        try:
            self.assertFalse(hasattr(mac_app.os.path, "isjunction"))
            with mock.patch.object(mac_app.os, "lstat", windows_lstat), \
                    with_source_date_epoch(str(self.SOURCE_DATE_EPOCH)):
                status, _, stderr = run_mac_app("set-dates", tree)
        finally:
            if saved is not None:
                os.path.isjunction = saved
        self.assertEqual(status, 0, stderr)
        self.assertEqual((tree / "pak0.pk3").stat().st_mtime, self.SOURCE_DATE_EPOCH)
        self.assertEqual((tree / "junction").stat().st_mtime, 1000000000)
        self.assertEqual((tree / "junction" / "inside").stat().st_mtime, 1000000000)


GENISOIMAGE = shutil.which("genisoimage") or shutil.which("mkisofs")


def describe_differences(first, second, limit=12):
    """The first few runs of differing bytes between two files, with 2048-byte
    sector numbers and the bytes around each, for a failure message."""
    a, b = Path(first).read_bytes(), Path(second).read_bytes()
    lines = [f"sizes {len(a)} and {len(b)}"]
    runs = []
    for offset in range(min(len(a), len(b))):
        if a[offset] != b[offset]:
            if runs and offset <= runs[-1][1] + 16:
                runs[-1][1] = offset
            else:
                if len(runs) == limit:
                    break
                runs.append([offset, offset])
    for start, end in runs:
        low = start - start % 16
        lines.append(f"  {start:#x}-{end:#x} ({end - start + 1} bytes), sector {start // 2048}"
                     f" at {start % 2048}: {a[low:low + 48]!r} / {b[low:low + 48]!r}")
    return "\n".join(lines)


@unittest.skipUnless(GENISOIMAGE, "genisoimage and mkisofs are not installed")
class InstallImageReproducibilityTests(unittest.TestCase):
    """Two install images made as package_mac.sh makes them,
    from the same files at different times, are byte-identical.

    A 200 MB sparse pak0 makes HFS allocation blocks larger than 2 KB, as the
    229 MB of retail data does. genisoimage then fills each fork's slack (its
    logical end to the end of its last block) with uninitialized memory, and
    puts the copy of the master directory block before its end padding, far
    from the end of the allocation area.
    """

    SOURCE_DATE_EPOCH = 1767225600
    EXPECTED = SOURCE_DATE_EPOCH + mac_app.MAC_EPOCH_OFFSET

    def make_image(self, directory):
        folder = directory / "content" / "Enemy Territory"
        (folder / "etmain").mkdir(parents=True)
        with open(folder / "etmain" / "pak0.pk3", "wb") as stream:
            stream.truncate(200 * 1024 * 1024 + 4321)
        for index in range(1, 9):
            (folder / "etmain" / f"pak{index}.pk3").write_bytes(
                bytes([index]) * (1000 * index + 7))
        (folder / "ET").write_bytes(PEF)
        (folder / "%ET").write_bytes(rez_appledouble(launchable_resources()))
        mapping = directory / "hfs_mapping.txt"
        mapping.write_text(MAPPING)
        image = directory / "ET_Install.img"
        with with_source_date_epoch(str(self.SOURCE_DATE_EPOCH)):
            self.assertEqual(run_mac_app("set-dates", directory / "content")[0], 0)
            subprocess.run(
                [GENISOIMAGE, "-quiet", "-hfs", "-double", "-map", str(mapping),
                 "-o", str(image), "-V", "Enemy Territory", str(directory / "content")],
                env=dict(os.environ, TZ="UTC"), check=True, capture_output=True)
            status, _, stderr = run_mac_app("set-dates", image)
            self.assertEqual(status, 0, stderr)
        return image

    # package_mac.sh's own image(), on a small tree
    def package_image(self, directory, zone, break_set_dates=None):
        directory.mkdir(parents=True)
        pef, (app, double) = ReproducibleDateTests().write_outputs(directory / "build", 0xD0000000)
        with with_source_date_epoch(str(self.SOURCE_DATE_EPOCH)):
            self.assertEqual(run_mac_app("finalize", "--pef", pef, app, double)[0], 0)
        folder = directory / "content" / "Enemy Territory"
        (folder / "etmain").mkdir(parents=True)
        (folder / "etmain" / "pak0.pk3").write_bytes(b"pak" * 5000)
        shutil.copy(directory / "build" / "ET.ad", folder / "ET")
        shutil.copy(double, folder / "%ET")
        (directory / "mapping").write_text(MAPPING)
        script = (REPO / "scripts" / "package_mac.sh").read_text()
        functions = [script[script.index(name):].split("\n}\n", 1)[0] + "\n}\n"
                     for name in ("volume_state() {", "image() {")]
        # image() calls mac_app.py where it runs: a copy, which a test may break
        tool = (REPO / "mac_app.py").read_text()
        for old, new in break_set_dates or ():
            self.assertEqual(tool.count(old), 1, old)
            tool = tool.replace(old, new)
        (directory / "mac_app.py").write_text(tool)
        return subprocess.run(
            ["bash", "-c", "set -euo pipefail\nfail() { echo \"$1\" >&2; exit 1; }\n" + "".join(functions)
             + 'image "Enemy Territory" content ET_Install.img'],
            cwd=directory, capture_output=True, text=True,
            env=dict(os.environ, TZ=zone, MKISOFS=GENISOIMAGE, MAPPING="mapping", APP="build/ET",
                     SOURCE_DATE_EPOCH=str(self.SOURCE_DATE_EPOCH)))

    def test_package_images_made_anywhere_are_identical(self):
        root = Path(self.enterContext(tempfile.TemporaryDirectory()))
        images = []
        for name, zone in (("one", "Pacific/Auckland"), ("a/second/checkout", "America/New_York")):
            result = self.package_image(root / name, zone)
            self.assertEqual(result.returncode, 0, result.stderr)
            images.append(root / name / "ET_Install.img")
            time.sleep(1.1)
        if not filecmp.cmp(*images, shallow=False):
            self.fail("package_mac.sh's images differ:\n" + describe_differences(*images))

    def test_a_bad_write_fails_the_package(self):
        root = Path(self.enterContext(tempfile.TemporaryDirectory()))
        dates = "HFS_MDB_DATES = (0x02, 0x06, 0x40)"
        records = "HFS_FILE_RECORD: (44, 48, 52)}"
        slack = "yield start + low - position, position + length - low"
        for name, change in (
                ("the volume's file count", [(dates, "HFS_MDB_DATES = (0x02, 0x06, 0x0C, 0x40)")]),
                ("a file's extents", [(records, "HFS_FILE_RECORD: (44, 48, 52, 74)}")]),
                ("a folder's item count",
                 [("HFS_DIRECTORY_RECORD: (10, 14, 18)", "HFS_DIRECTORY_RECORD: (4, 10, 14, 18)")]),
                ("a file's type", [(records, "HFS_FILE_RECORD: (4, 44, 48, 52)}")]),
                ("the resource fork's last byte",
                 [(slack, "yield start + low - position - (logical_at == 36), "
                          "position + length - low + (logical_at == 36)")])):
            with self.subTest(write=name):
                result = self.package_image(root / name.replace("'", ""), "UTC", change)
                self.assertNotEqual(result.returncode, 0, result.stdout)

    def test_every_iso9660_directory_record_gets_the_date(self):
        # Staged without set-dates, so the files' and folders' own times reach
        # the ISO side; set-dates on the image must replace every one.
        root = Path(self.enterContext(tempfile.TemporaryDirectory()))
        folder = root / "content" / "Enemy Territory"
        for sub in ("etmain", "etmain/deeper", "legacy"):
            (folder / sub).mkdir(parents=True)
        for index in range(40):
            (folder / "etmain" / f"file{index}.cfg").write_bytes(b"x" * index)
        (folder / "etmain" / "deeper" / "one.txt").write_bytes(b"one")
        (folder / "ET").write_bytes(PEF)
        (folder / "%ET").write_bytes(rez_appledouble(launchable_resources()))
        os.utime(folder / "etmain", (1000000000, 1000000000))
        mapping = root / "hfs_mapping.txt"
        mapping.write_text(MAPPING)
        image = root / "small.img"
        subprocess.run(
            [GENISOIMAGE, "-quiet", "-hfs", "-double", "-map", str(mapping),
             "-o", str(image), "-V", "Enemy Territory", str(root / "content")],
            env=dict(os.environ, TZ="UTC"), check=True, capture_output=True)
        with with_source_date_epoch(str(self.SOURCE_DATE_EPOCH)):
            status, _, stderr = run_mac_app("set-dates", image)
        self.assertEqual(status, 0, stderr)
        moment = datetime.fromtimestamp(self.SOURCE_DATE_EPOCH, timezone.utc)
        want = bytes([moment.year - 1900, moment.month, moment.day,
                      moment.hour, moment.minute, moment.second, 0])
        with open(image, "rb") as stream:
            stream.seek(0, os.SEEK_END)
            offsets = mac_app._iso9660_record_dates(stream, 16 * 2048 + 156, stream.tell())
            self.assertGreater(len(offsets), 50)
            for offset in offsets:
                stream.seek(offset)
                self.assertEqual(stream.read(7), want, f"ISO record date at {offset:#x}")
        self.assertEqual(mac_app.load(str(image), "ET").data, PEF)

    def test_large_images_made_at_different_times_are_identical(self):
        root = Path(self.enterContext(tempfile.TemporaryDirectory()))
        first = self.make_image(root / "one")
        # genisoimage stamps whole seconds.
        time.sleep(1.1)
        second = self.make_image(root / "a" / "second" / "checkout")

        with open(first, "rb") as stream:
            volume = mac_app._HfsVolume(str(first), stream)
            mdb = volume._read(1024, 0x44, "master directory block")
            self.assertGreater(struct.unpack_from(">I", mdb, 0x14)[0], 2048)
            copies = mac_app._find_alternate_mdbs(str(first), stream, mdb)
            self.assertEqual(len(copies), 1)
            stream.seek(copies[0])
            self.assertEqual(struct.unpack_from(">II", stream.read(10), 2),
                             (self.EXPECTED, self.EXPECTED))
            slack = list(mac_app._fork_slack(volume))
            self.assertGreater(sum(length for _, length in slack), 0)
            for offset, length in slack:
                stream.seek(offset)
                self.assertEqual(stream.read(length), bytes(length))
        self.assertEqual(mac_app.load(str(first), "ET").data, PEF)
        if not filecmp.cmp(first, second, shallow=False):
            self.fail("two install images with the same SOURCE_DATE_EPOCH differ:\n"
                      + describe_differences(first, second))

        # The Disk Copy image takes its MacBinary dates from SOURCE_DATE_EPOCH.
        wrapped = []
        for image in (first, second):
            output = image.with_name(image.name + ".bin")
            with with_source_date_epoch(str(self.SOURCE_DATE_EPOCH)), \
                    contextlib.redirect_stdout(io.StringIO()):
                ndif_image.write_image(str(image), str(output), "Enemy Territory")
            image.unlink()
            wrapped.append(output)
        self.assertTrue(filecmp.cmp(*wrapped, shallow=False),
                        "two Disk Copy images with the same SOURCE_DATE_EPOCH differ")


if __name__ == "__main__":
    unittest.main()
