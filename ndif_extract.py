#!/usr/bin/env python3
"""Extract the files of a Disk Copy 6 (NDIF) image of an HFS+ volume.

Usage: ndif_extract.py IMAGE DEST

setup_retro68.sh and setup_retro68.ps1 use this for Apple's OpenGL SDK 1.2
disk image (OPENGL_ALT_FILE in retro68-versions.txt), which unar cannot open.
The files are laid out as unar lays out an archive on Linux and Windows:
DEST/<volume name>/<folder>/.../<file>, and, beside a file with a resource
fork or Finder info, an AppleDouble <file>.rsrc holding the Finder info
(entry 9) and the resource fork (entry 2). Data forks are copied byte for
byte; nothing is converted.

IMAGE is MacBinary whose data fork is the image and whose resource fork holds
'bcem' 128, the chunk table ndif_image.py describes: sectors of 512 bytes,
and chunks of kind 0 (zeros), 2 (copied), 0x83 (ADC compressed) or 0xff (the
end). The word after the sector count is not the sector size: Apple's image
has 514 there, and Retro68's ConvertDiskImage, which takes it as one,
misplaces every chunk of that image.

Only what such an image needs is supported: one HFS+ (or HFSX) volume that
starts at the image's first sector. Hard links are refused. Skipped: the
Finder's "Icon\\r" custom-icon files (a name Windows cannot create, and no
data) and the volume's hidden metadata folders, whose names start with NUL.
Anything that does not fit (a chunk that does not fill its sectors, an extent
outside the volume, a broken B-tree, a name that could leave DEST) stops the
extraction with an error and a nonzero exit status.
"""
import ntpath
import os
import struct
import sys
import unicodedata

SECTOR = 512
ROOT_FOLDER_ID = 2
EXTENTS_FILE_ID = 3
CATALOG_FILE_ID = 4
DATA_FORK = 0x00
RESOURCE_FORK = 0xFF


class ImageError(Exception):
    pass


def u16(data, offset):
    return struct.unpack_from(">H", data, offset)[0]


def u32(data, offset):
    return struct.unpack_from(">I", data, offset)[0]


def u64(data, offset):
    return struct.unpack_from(">Q", data, offset)[0]


def need(condition, message):
    if not condition:
        raise ImageError(message)


def macbinary_forks(blob):
    """The data and resource forks of a MacBinary file."""
    need(len(blob) >= 128, "too short for MacBinary")
    need(blob[0] == 0 and blob[74] == 0 and 1 <= blob[1] <= 63,
         "not MacBinary (bad header)")
    data_length, resource_length = u32(blob, 83), u32(blob, 87)
    resource_start = 128 + (data_length + 127) // 128 * 128
    need(128 + data_length <= len(blob) and resource_start + resource_length <= len(blob),
         "MacBinary forks run past the end of the file")
    return blob[128:128 + data_length], blob[resource_start:resource_start + resource_length]


def resource(fork, wanted_type, wanted_id):
    """The data of resource wanted_type/wanted_id in a resource fork."""
    try:
        data_offset, map_offset = u32(fork, 0), u32(fork, 4)
        type_list = map_offset + u16(fork, map_offset + 24)
        for index in range(u16(fork, type_list) + 1):
            entry = type_list + 2 + 8 * index
            count = u16(fork, entry + 4) + 1
            references = type_list + u16(fork, entry + 6)
            if fork[entry:entry + 4] != wanted_type:
                continue
            for reference in range(references, references + 12 * count, 12):
                if struct.unpack_from(">h", fork, reference)[0] == wanted_id:
                    start = data_offset + (u32(fork, reference + 4) & 0xFFFFFF)
                    length = u32(fork, start)
                    need(start + 4 + length <= len(fork), "resource data runs past the fork")
                    return fork[start + 4:start + 4 + length]
    except struct.error:
        raise ImageError("damaged resource fork") from None
    raise ImageError("no '%s' %d resource" % (wanted_type.decode("mac_roman"), wanted_id))


def adc_decompress(packed):
    """Apple Data Compression: literal runs and copies from the output."""
    out = bytearray()
    position = 0
    try:
        while position < len(packed):
            code = packed[position]
            position += 1
            if code & 0x80:
                count = (code & 0x7F) + 1
                need(position + count <= len(packed), "ADC literal runs past the chunk")
                out += packed[position:position + count]
                position += count
                continue
            if code & 0x40:
                count = (code & 0x3F) + 4
                distance = (packed[position] << 8 | packed[position + 1]) + 1
                position += 2
            else:
                count = ((code >> 2) & 0x0F) + 3
                distance = ((code & 0x03) << 8 | packed[position]) + 1
                position += 1
            need(distance <= len(out), "ADC copy from before the chunk's start")
            for _ in range(count):
                out.append(out[-distance])
    except IndexError:
        raise ImageError("ADC chunk ends inside a code") from None
    return bytes(out)


def ndif_volume(image_fork, bcem):
    """The raw volume an NDIF image describes."""
    need(len(bcem) >= 0x80, "'bcem' resource too short")
    sectors = u32(bcem, 0x44)
    count = u32(bcem, 0x7C)
    need(len(bcem) >= 0x80 + 12 * count, "'bcem' chunk table runs past the resource")
    chunks = []
    for index in range(count):
        word, offset, length = struct.unpack_from(">III", bcem, 0x80 + 12 * index)
        chunks.append((word >> 8, word & 0xFF, offset, length))
    need(chunks and chunks[-1][1] == 0xFF and chunks[-1][0] == sectors,
         "the chunk table does not end at the sector count")
    volume = bytearray(sectors * SECTOR)
    for (first, kind, offset, length), (end, _, _, _) in zip(chunks, chunks[1:]):
        need(first < end <= sectors, "chunks out of order or past the volume")
        need(offset + length <= len(image_fork), "a chunk runs past the image's data")
        packed = image_fork[offset:offset + length]
        if kind == 0:
            continue
        if kind == 2:
            unpacked = packed
        elif kind == 0x83:
            unpacked = adc_decompress(packed)
        else:
            raise ImageError("chunk kind 0x%02x is not supported" % kind)
        need(len(unpacked) == (end - first) * SECTOR,
             "a chunk unpacks to %d bytes for %d sectors" % (len(unpacked), end - first))
        volume[first * SECTOR:end * SECTOR] = unpacked
    return bytes(volume)


class HFSPlusVolume:
    def __init__(self, volume):
        need(len(volume) >= 1536, "too short for an HFS+ volume")
        header = volume[1024:1536]
        need(header[0:2] in (b"H+", b"HX"), "not an HFS+ volume (an HFS or wrapped volume?)")
        self.volume = volume
        self.block_size = u32(header, 0x28)
        self.total_blocks = u32(header, 0x2C)
        need(self.block_size >= 512 and self.block_size & (self.block_size - 1) == 0,
             "bad allocation block size %d" % self.block_size)
        need(self.total_blocks * self.block_size <= len(volume), "the volume is truncated")
        self.overflow = {}
        extents = self.fork(header, 0xC0, EXTENTS_FILE_ID, DATA_FORK)
        if extents:
            for key, record in self.leaf_records(extents):
                need(len(key) >= 10 and len(record) >= 64, "short extents record")
                fork_type, file_id, start = key[0], u32(key, 2), u32(key, 6)
                self.overflow[(file_id, fork_type, start)] = record
        self.catalog = self.fork(header, 0x110, CATALOG_FILE_ID, DATA_FORK)

    def fork(self, record, offset, file_id, fork_type):
        """The bytes of the fork whose HFSPlusForkData is at record[offset:]."""
        logical, total = u64(record, offset), u32(record, offset + 12)
        need(logical <= total * self.block_size, "a fork is longer than its blocks")
        extents = [struct.unpack_from(">II", record, offset + 16 + 8 * i) for i in range(8)]
        found = sum(count for _, count in extents)
        while found < total:
            more = self.overflow.get((file_id, fork_type, found))
            need(more is not None, "a fork's overflow extents are missing")
            extra = [struct.unpack_from(">II", more, 8 * i) for i in range(8)]
            need(sum(count for _, count in extra) > 0, "empty overflow extents record")
            extents += extra
            found += sum(count for _, count in extra)
        need(found == total, "a fork's extents do not add up to its blocks")
        parts = []
        for start, count in extents:
            if count == 0:
                continue
            need(start + count <= self.total_blocks, "an extent lies outside the volume")
            parts.append(self.volume[start * self.block_size:(start + count) * self.block_size])
        return b"".join(parts)[:logical]

    @staticmethod
    def leaf_records(tree):
        """(key, record) for every record of a B-tree's leaf nodes, in order."""
        need(len(tree) >= 512, "B-tree too short")
        node_size, first_leaf = u16(tree, 32), u32(tree, 24)
        need(node_size >= 512 and len(tree) % node_size == 0, "bad B-tree node size")
        node, seen = first_leaf, set()
        while node:
            need(node not in seen and (node + 1) * node_size <= len(tree), "broken B-tree leaf chain")
            seen.add(node)
            data = tree[node * node_size:(node + 1) * node_size]
            need(struct.unpack_from(">b", data, 8)[0] == -1, "a B-tree leaf chain node is not a leaf")
            count = u16(data, 10)
            offsets = [u16(data, node_size - 2 - 2 * i) for i in range(count + 1)]
            for start, end in zip(offsets, offsets[1:]):
                need(14 <= start < end <= node_size - 2 * (count + 1), "bad B-tree record offset")
                key_length = u16(data, start)
                need(start + 2 + key_length <= end, "B-tree key runs past its record")
                yield data[start + 2:start + 2 + key_length], data[start + 2 + key_length:end]
            node = u32(data, 0)

    def entries(self):
        """Folders and files: {folder id: (parent id, name)}, [file fields]."""
        folders, files = {}, []
        for key, record in self.leaf_records(self.catalog):
            need(len(key) >= 6 and len(record) >= 2, "short catalog record")
            parent = u32(key, 0)
            length = u16(key, 4)
            need(6 + 2 * length <= len(key), "catalog name runs past its key")
            name = key[6:6 + 2 * length].decode("utf-16-be")
            kind = struct.unpack_from(">h", record, 0)[0]
            if kind == 1:
                need(len(record) >= 88, "short folder record")
                folders[u32(record, 8)] = (parent, name)
            elif kind == 2:
                need(len(record) >= 248, "short file record")
                files.append((parent, name, u32(record, 8), record))
        return folders, files


def output_name(name):
    """The file system name unar gives an HFS+ name: a "/" becomes "_", which
    is why the SDK's GL/gl.h is GL_gl.h after setup. A name that Windows reads
    as a drive or share ("D:x", "c:", "\\\\server\\share") is refused on every
    host: os.path.join would drop the folder before it, so the file would be
    written outside the destination."""
    name = unicodedata.normalize("NFC", name).replace("/", "_")
    need(name not in ("", ".", "..") and "\0" not in name and os.sep not in name and
         (os.altsep is None or os.altsep not in name) and not ntpath.splitdrive(name)[0],
         "unsafe file name %r" % name)
    return name


def appledouble(finder_info, resource_fork):
    """unar's .rsrc: AppleDouble with Finder info and, if any, the resource fork."""
    entries = [(9, finder_info)] + ([(2, resource_fork)] if resource_fork else [])
    header = struct.pack(">II16sH", 0x00051607, 0x00020000, b"\0" * 16, len(entries))
    offset = len(header) + 12 * len(entries)
    table, body = b"", b""
    for entry_id, data in entries:
        table += struct.pack(">III", entry_id, offset + len(body), len(data))
        body += data
    return header + table + body


def extract(image_path, dest):
    """Write the volume's files under dest; returns the number written."""
    with open(image_path, "rb") as stream:
        data_fork, resource_fork = macbinary_forks(stream.read())
    volume = HFSPlusVolume(ndif_volume(data_fork, resource(resource_fork, b"bcem", 128)))
    folders, files = volume.entries()
    need(ROOT_FOLDER_ID in folders, "the volume has no root folder")

    def folder_path(folder_id):
        parts, seen = [], set()
        while folder_id != ROOT_FOLDER_ID:
            need(folder_id in folders and folder_id not in seen, "a folder's parent is missing")
            seen.add(folder_id)
            folder_id, name = folders[folder_id]
            if name.startswith("\0"):
                return None
            parts.append(output_name(name))
        parts.append(output_name(folders[ROOT_FOLDER_ID][1]))
        return list(reversed(parts))

    planned = {}
    for parent, name, file_id, record in files:
        path = folder_path(parent)
        if path is None or name.startswith("\0") or name == "Icon\r":
            continue
        finder_info = record[48:80]
        need(finder_info[0:8] != b"hlnkhfs+", "hard links are not supported")
        target = os.path.join(dest, *path, output_name(name))
        outputs = [(target, DATA_FORK)]
        if u64(record, 168) or any(finder_info):
            outputs.append((target + ".rsrc", RESOURCE_FORK))
        for output, fork_type in outputs:
            # Checked before anything is written: a fork's .rsrc must not
            # replace a file of that name (the SDK has a real glut.rsrc).
            need(os.path.normcase(output) not in planned, "two files would be written to %s" % output)
            planned[os.path.normcase(output)] = (output, fork_type, file_id, record)
    written = 0
    for output, fork_type, file_id, record in planned.values():
        os.makedirs(os.path.dirname(output), exist_ok=True)
        if fork_type == DATA_FORK:
            content = volume.fork(record, 88, file_id, DATA_FORK)
            written += 1
        else:
            content = appledouble(record[48:80], volume.fork(record, 168, file_id, RESOURCE_FORK))
        with open(output, "wb") as out:
            out.write(content)
    return written


def main(argv=None):
    argv = sys.argv[1:] if argv is None else argv
    if len(argv) != 2:
        print("Usage: ndif_extract.py IMAGE DEST", file=sys.stderr)
        return 2
    try:
        count = extract(argv[0], argv[1])
    except (ImageError, OSError, UnicodeDecodeError) as exc:
        print("ndif_extract.py: %s: %s" % (argv[0], exc), file=sys.stderr)
        return 1
    print("ndif_extract.py: %d files from %s" % (count, argv[0]))
    return 0


if __name__ == "__main__":
    sys.exit(main())
