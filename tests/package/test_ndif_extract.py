"""ndif_extract.py, as Quake III's tests/test_packaging_tools.py NdifExtractTests at 3a7768c
(its #607): the OpenGL SDK's disk image laid out as unar lays out an archive. This tree adds
the drive-name refusal and the ADC copies from past 256 bytes back."""
import contextlib
import io
import struct
import sys
import tempfile
import unittest
from pathlib import Path

REPO = Path(__file__).resolve().parent.parent.parent
sys.path.insert(0, str(REPO))
import ndif_extract  # noqa: E402
import ndif_image  # noqa: E402


class HfsPlusVolume:
    """A small HFS+ volume of 512-byte blocks, as ndif_extract.py reads one:
    blocks 0-1 boot, 2 the volume header, 8-23 the extents overflow file,
    24-39 the catalog file (both B-trees of a header node and one leaf node),
    then the forks."""

    NODE = 4096

    def __init__(self, name="Test SDK"):
        self.folders = [(2, 1, name)]
        self.files = []
        self.next_id = 16

    def folder(self, parent, name):
        self.next_id += 1
        self.folders.append((self.next_id, parent, name))
        return self.next_id

    def file(self, parent, name, data=b"", resource_fork=b"", finder_info=b"",
             fragmented=False):
        """fragmented: one block per extent, a block apart."""
        self.next_id += 1
        self.files.append((self.next_id, parent, name, data, resource_fork,
                           finder_info, fragmented))
        return self.next_id

    @staticmethod
    def key(parent, name):
        raw = name.encode("utf-16-be")
        return struct.pack(">IH", parent, len(raw) // 2) + raw

    @classmethod
    def btree(cls, records):
        leaf = bytearray(cls.NODE)
        struct.pack_into(">IIbBHH", leaf, 0, 0, 0, -1, 1, len(records), 0)
        offsets = [14]
        for key, data in records:
            body = struct.pack(">H", len(key)) + key + data
            leaf[offsets[-1]:offsets[-1] + len(body)] = body
            offsets.append(offsets[-1] + len(body))
        for index, value in enumerate(offsets):
            struct.pack_into(">H", leaf, cls.NODE - 2 - 2 * index, value)
        header = bytearray(cls.NODE)
        struct.pack_into(">IIbBHH", header, 0, 0, 0, 1, 0, 3, 0)
        struct.pack_into(">HIIIIHHII", header, 14, 1, 1, len(records), 1, 1,
                         cls.NODE, 516, 2, 0)
        return bytes(header) + bytes(leaf)

    def volume(self, blocks=128, signature=b"H+"):
        image = bytearray(blocks * 512)
        state = {"next": 40}
        overflow = []

        def place(file_id, fork_type, content, fragmented):
            count = -(-len(content) // 512)
            if not count:
                return []
            step = 2 if fragmented else 1
            extents = ([(state["next"] + 2 * i, 1) for i in range(count)]
                       if fragmented else [(state["next"], count)])
            for index in range(count):
                block = state["next"] + step * index
                image[block * 512:block * 512 + 512] = \
                    content[index * 512:(index + 1) * 512].ljust(512, b"\0")
            state["next"] += step * count
            for first in range(8, len(extents), 8):
                more = extents[first:first + 8]
                start = sum(n for _, n in extents[:first])
                overflow.append((struct.pack(">BBII", fork_type, 0, file_id, start),
                                 b"".join(struct.pack(">II", *e) for e in more).ljust(64, b"\0")))
            return extents

        def fork_data(extents, logical):
            first = (extents[:8] + [(0, 0)] * 8)[:8]
            return (struct.pack(">QII", logical, 0, sum(n for _, n in extents))
                    + b"".join(struct.pack(">II", *e) for e in first))

        records = []
        for folder_id, parent, name in self.folders:
            records.append((self.key(parent, name),
                            struct.pack(">hHII", 1, 0, 0, folder_id).ljust(88, b"\0")))
        for file_id, parent, name, data, resources, finder_info, fragmented in self.files:
            record = bytearray(248)
            struct.pack_into(">hHII", record, 0, 2, 0, 0, file_id)
            record[48:48 + len(finder_info)] = finder_info
            record[88:168] = fork_data(place(file_id, 0x00, data, fragmented), len(data))
            record[168:248] = fork_data(place(file_id, 0xFF, resources, False), len(resources))
            records.append((self.key(parent, name), bytes(record)))
        image[8 * 512:24 * 512] = self.btree(overflow)
        image[24 * 512:40 * 512] = self.btree(records)
        header = bytearray(512)
        header[0:2] = signature
        struct.pack_into(">H", header, 2, 4)
        struct.pack_into(">II", header, 0x28, 512, blocks)
        header[0xC0:0xC0 + 80] = fork_data([(8, 16)], 2 * self.NODE)
        header[0x110:0x110 + 80] = fork_data([(24, 16)], 2 * self.NODE)
        image[1024:1536] = header
        return bytes(image)


def adc_compress(data):
    """Apple Data Compression with all three codes: literals, and copies of
    the byte before (3 bytes: a short copy; 4 to 67: a long copy)."""
    out, literal, position = bytearray(), bytearray(), 0

    def flush():
        if literal:
            out.append(0x80 | (len(literal) - 1))
            out.extend(literal)
            literal.clear()

    while position < len(data):
        run = 0
        while (position and position + run < len(data) and run < 67
               and data[position + run] == data[position - 1]):
            run += 1
        if run >= 4:
            flush()
            out.extend((0x40 | (run - 4), 0, 0))
            position += run
        elif run == 3:
            flush()
            out.extend((0, 0))
            position += 3
        else:
            literal.append(data[position])
            position += 1
            if len(literal) == 128:
                flush()
    flush()
    return bytes(out)


def ndif_macbinary(volume, name="Test SDK", chunks=None):
    """A MacBinary Disk Copy 6 image of volume. chunks: [(first sector, kind)]
    (default: zeros, ADC, copied); each runs to the next, or to the end. The
    word after the sector count is 514, as in Apple's OpenGL SDK image."""
    sectors = len(volume) // 512
    chunks = chunks or [(0, 0), (2, 0x83), (40, 2)]
    data, table = b"", b""
    for (first, kind), (end, _) in zip(chunks, chunks[1:] + [(sectors, None)]):
        packed = volume[first * 512:end * 512]
        packed = {0: b"", 2: packed, 0x83: adc_compress(packed)}[kind]
        table += struct.pack(">I", first)[1:] + bytes([kind]) + struct.pack(">II", len(data), len(packed))
        data += packed
    table += struct.pack(">I", sectors)[1:] + b"\xff" + struct.pack(">II", len(data), 0)
    raw = name.encode("mac_roman")
    bcem = (struct.pack(">HH", 10, 0) + bytes([len(raw)]) + raw.ljust(63, b"\0")
            + struct.pack(">II", sectors, 514)).ljust(0x7C, b"\0")
    bcem += struct.pack(">I", len(chunks) + 1) + table
    fork = ndif_image.resource_fork([(b"bcem", 128, raw, bcem)])
    header = bytearray(128)
    header[1] = len(b"OpenGL_SDK_1.2.img")
    header[2:2 + header[1]] = b"OpenGL_SDK_1.2.img"
    header[65:73] = b"rohdddsk"
    struct.pack_into(">II", header, 83, len(data), len(fork))
    return (bytes(header) + data + bytes(-len(data) % 128)
            + fork + bytes(-len(fork) % 128))


def appledouble_entries(blob):
    magic, version = struct.unpack_from(">II", blob, 0)
    count = struct.unpack_from(">H", blob, 24)[0]
    entries = {}
    for index in range(count):
        entry_id, offset, length = struct.unpack_from(">III", blob, 26 + 12 * index)
        entries[entry_id] = blob[offset:offset + length]
    return (magic, version), entries


class NdifExtractTests(unittest.TestCase):
    """ndif_extract.py lays out the OpenGL SDK disk image as unar lays out an
    archive (setup_retro68.sh uses it)."""

    STUB = b"Joy!peffpwpc" + bytes(range(256)) * 3
    FINDER_INFO = b"shlbOGPL" + bytes(8) + bytes(16)

    def sdk(self):
        sdk = HfsPlusVolume()
        libraries = sdk.folder(2, "Libraries")
        headers = sdk.folder(2, "Headers")
        sdk.file(libraries, "OpenGLLibraryStub", self.STUB, b"cfrg resources", self.FINDER_INFO)
        sdk.file(headers, "GL/gl.h", b"/* gl.h */\n")
        sdk.file(headers, "agl.h", b"", b"", b"TEXTCWIE")
        sdk.file(libraries, "fragmented", bytes(range(250)) * 18, fragmented=True)
        sdk.file(2, "Icon\r", b"", b"icns")
        private = sdk.folder(2, "\0\0\0\0HFS+ Private Data")
        sdk.file(private, "iNode42", b"hidden")
        return sdk

    def extract(self, image_bytes):
        temp = Path(self.enterContext(tempfile.TemporaryDirectory()))
        image = temp / "OpenGL_SDK_1.2.img_.bin"
        image.write_bytes(image_bytes)
        out, err = io.StringIO(), io.StringIO()
        with contextlib.redirect_stdout(out), contextlib.redirect_stderr(err):
            status = ndif_extract.main([str(image), str(temp / "out")])
        files = {}
        if (temp / "out").exists():
            files = {path.relative_to(temp / "out").as_posix(): path.read_bytes()
                     for path in sorted((temp / "out").rglob("*")) if path.is_file()}
        return status, files, out.getvalue() + err.getvalue()

    def check_sdk(self, files):
        self.assertEqual(sorted(files), [
            "Test SDK/Headers/GL_gl.h",
            "Test SDK/Headers/agl.h",
            "Test SDK/Headers/agl.h.rsrc",
            "Test SDK/Libraries/OpenGLLibraryStub",
            "Test SDK/Libraries/OpenGLLibraryStub.rsrc",
            "Test SDK/Libraries/fragmented",
        ])
        self.assertEqual(files["Test SDK/Libraries/OpenGLLibraryStub"], self.STUB)
        self.assertEqual(files["Test SDK/Headers/GL_gl.h"], b"/* gl.h */\n")
        self.assertEqual(files["Test SDK/Libraries/fragmented"], bytes(range(250)) * 18)
        header, entries = appledouble_entries(files["Test SDK/Libraries/OpenGLLibraryStub.rsrc"])
        self.assertEqual(header, (0x00051607, 0x00020000))
        self.assertEqual(entries, {9: self.FINDER_INFO, 2: b"cfrg resources"})
        # Finder info only: no resource fork entry
        _, entries = appledouble_entries(files["Test SDK/Headers/agl.h.rsrc"])
        self.assertEqual(entries, {9: b"TEXTCWIE".ljust(32, b"\0")})

    def test_extracts_every_chunk_kind_and_fork(self):
        status, files, output = self.extract(ndif_macbinary(self.sdk().volume()))
        self.assertEqual(status, 0, output)
        self.assertIn("4 files from", output)
        self.check_sdk(files)

    def test_reads_what_ndif_image_writes(self):
        temp = Path(self.enterContext(tempfile.TemporaryDirectory()))
        volume = temp / "sdk.img"
        volume.write_bytes(self.sdk().volume())
        ndif_image.write_image(str(volume), str(temp / "sdk.img.bin"), "Test SDK", 16)
        status, files, output = self.extract((temp / "sdk.img.bin").read_bytes())
        self.assertEqual(status, 0, output)
        self.check_sdk(files)

    def test_adc_codes(self):
        self.assertEqual(ndif_extract.adc_decompress(adc_compress(b"")), b"")
        for data in (b"abc", b"aaaa", b"abbbb", b"x" * 1000, bytes(range(256)) * 3 + b"zzzz"):
            with self.subTest(data=data[:8]):
                self.assertEqual(ndif_extract.adc_decompress(adc_compress(data)), data)
        # a copy whose distance reaches before the chunk's start
        with self.assertRaisesRegex(ndif_extract.ImageError, "before the chunk"):
            ndif_extract.adc_decompress(b"\x80a\x40\x00\x05")

    def test_adc_distances_past_256(self):
        # Hand-encoded, as adc_compress only copies from one byte back: 300
        # literal bytes in runs of up to 128, then a copy from 300 back, whose
        # distance needs the high byte of a long copy and the low two bits of a
        # short copy's code. Bytes 0 and 256 differ, so a decoder that dropped
        # either high part would copy the wrong bytes.
        data = bytes((i * 7 + 3) % 251 for i in range(300))
        literals = b"".join(bytes([0x80 | len(data[i:i + 128]) - 1]) + data[i:i + 128]
                            for i in range(0, len(data), 128))
        self.assertNotEqual(data[0], data[256])
        # long copy: 0x40 | count - 4, then the distance - 1 in two bytes
        self.assertEqual(ndif_extract.adc_decompress(literals + b"\x40\x01\x2b"),
                         data + data[0:4])
        # short copy: count - 3 in bits 2-5, the distance - 1's top two bits in 0-1
        self.assertEqual(ndif_extract.adc_decompress(literals + b"\x05\x2b"),
                         data + data[0:4])
        # one byte further back is before the chunk's start, in both forms
        for code in (b"\x40\x01\x2c", b"\x05\x2c"):
            with self.subTest(code=code), \
                    self.assertRaisesRegex(ndif_extract.ImageError, "before the chunk"):
                ndif_extract.adc_decompress(literals + code)

    def test_refuses_what_it_cannot_lay_out(self):
        def collide():
            sdk = HfsPlusVolume()
            sdk.file(2, "glut", b"lib", b"resources")
            sdk.file(2, "glut.rsrc", b"a file of that name")
            return ndif_macbinary(sdk.volume())

        def unsafe():
            sdk = HfsPlusVolume()
            sdk.file(sdk.folder(2, ".."), "escape", b"x")
            return ndif_macbinary(sdk.volume())

        def drive():
            # Windows reads "D:escape" as relative to drive D:, and os.path.join
            # there would drop the destination folder
            sdk = HfsPlusVolume()
            sdk.file(2, "D:escape", b"x")
            return ndif_macbinary(sdk.volume())

        def outside():
            volume = bytearray(self.sdk().volume())
            struct.pack_into(">II", volume, 1024 + 0x110 + 16, 120, 16)
            return ndif_macbinary(bytes(volume))

        cases = {
            "not MacBinary": (lambda: b"PK\x03\x04" + bytes(200), "not MacBinary"),
            "an HFS volume": (lambda: ndif_macbinary(self.sdk().volume(signature=b"BD")),
                              "not an HFS+ volume"),
            "an extent outside the volume": (outside, "outside the volume"),
            "a fork's .rsrc over a file": (collide, "two files would be written"),
            "a folder named ..": (unsafe, "unsafe file name"),
            "a drive-qualified name": (drive, "unsafe file name"),
        }
        for label, (make, message) in cases.items():
            with self.subTest(label):
                status, files, output = self.extract(make())
                self.assertEqual(status, 1, output)
                self.assertIn(message, output)
                if label in ("a fork's .rsrc over a file", "a folder named ..", "a drive-qualified name"):
                    self.assertEqual(files, {})

    def test_names_windows_would_resolve_elsewhere(self):
        # checked with Windows' rules on every host
        for name in ("D:escape", "c:", "\\\\server\\share"):
            with self.subTest(name=name), \
                    self.assertRaisesRegex(ndif_extract.ImageError, "unsafe file name"):
                ndif_extract.output_name(name)
        self.assertEqual(ndif_extract.output_name("OpenGL:1.2"), "OpenGL:1.2")

    def test_a_chunk_fills_its_sectors(self):
        def bcem(length):
            """Two sectors, one copied chunk of length bytes."""
            table = (struct.pack(">I", 0)[1:] + b"\x02" + struct.pack(">II", 0, length)
                     + struct.pack(">I", 2)[1:] + b"\xff" + struct.pack(">II", length, 0))
            return ((bytes(0x44) + struct.pack(">I", 2)).ljust(0x7C, b"\0")
                    + struct.pack(">I", 2) + table)

        with self.assertRaisesRegex(ndif_extract.ImageError, "unpacks to 512 bytes for 2 sectors"):
            ndif_extract.ndif_volume(bytes(512), bcem(512))
        self.assertEqual(ndif_extract.ndif_volume(bytes(range(256)) * 4, bcem(1024)),
                         bytes(range(256)) * 4)

    def test_usage(self):
        with contextlib.redirect_stderr(io.StringIO()):
            self.assertEqual(ndif_extract.main([]), 2)

    def test_setup_script_extracts_the_opengl_alternate_with_it(self):
        # this tree has no setup_retro68.ps1
        self.assertIn('python3 ndif_extract.py "$2" "$4"',
                      (REPO / "setup_retro68.sh").read_text())


if __name__ == "__main__":
    unittest.main()
