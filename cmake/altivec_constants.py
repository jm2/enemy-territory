#!/usr/bin/env python3
"""Fail the build if AltiVec code loads or stores a vector at an address from the TOC.

GCC puts a vector constant it can't build in registers in the constant pool, and
loads it with lvx through an address from the TOC. lvx ignores the low four bits
of the address, and the XCOFF data section is only aligned to 8 bytes, so such a
constant can come from the wrong 16 bytes. That happened once in Quake III's
port: every fourth vertex lost its alpha (src/qcommon/q_altivec.h). A static
vector has the same problem. Taken from Quake III's port (its #593).

  altivec_constants.py OBJDUMP OBJECT_DIR

checks every *_altivec.c object under OBJECT_DIR, and fails if there are none.
"""
import re
import subprocess
import sys
from pathlib import Path

VECTOR_MEMORY = {"lvx", "lvxl", "lvebx", "lvehx", "lvewx", "stvx", "stvxl", "stvebx", "stvehx", "stvewx"}
# instructions whose first operand is a register they read, not one they write
NO_WRITE = ("cmp", "mt", "dc", "icbi", "tw", "sync", "isync", "eieio")
# branches that never go on to the next instruction
ENDS = {"b", "ba", "blr", "bctr"}
INSTRUCTION = re.compile(r"^\s*([0-9a-f]+):\s+(?:[0-9a-f]{2} ){4}\s*(\S+)\s*(.*)$")
FUNCTION = re.compile(r"^[0-9a-f]+ <(.*)>:$")
TARGET = re.compile(r"\b([0-9a-f]+) <")
MEMORY = re.compile(r"^(-?\d+)\((r\d+)\)$")
REGISTER = re.compile(r"r\d+")


def parse(listing):
    """The instructions, as (address, mnemonic, operands, function), and the indexes functions start at."""
    code, starts, function = [], [], "?"
    for line in listing.splitlines():
        start = FUNCTION.match(line)
        if start:
            function = start.group(1)
            starts.append(len(code))
            continue
        instruction = INSTRUCTION.match(line)
        if instruction:
            address, mnemonic, operands = instruction.groups()
            code.append((int(address, 16), mnemonic.rstrip("+-"), operands, function))
    return code, starts


def successors(code, index, at):
    """Where instruction index can go next. A computed jump could go anywhere."""
    _, mnemonic, operands, _ = code[index]
    if mnemonic == "bctr":
        return range(len(code))
    following = [] if mnemonic in ENDS or index + 1 == len(code) else [index + 1]
    if mnemonic.startswith("b"):
        target = TARGET.search(operands)
        if target and int(target.group(1), 16) in at:
            following.append(at[int(target.group(1), 16)])
    return following


def transfer(marks, mnemonic, args):
    """The registers and stack slots that hold a TOC address after an instruction."""
    if mnemonic in VECTOR_MEMORY or mnemonic.startswith("b"):
        return marks
    memory = MEMORY.match(args[1]) if len(args) == 2 else None
    if mnemonic.startswith("st"):
        if memory and memory.group(2) == "r1":
            slot = "stack" + memory.group(1)
            return marks | {slot} if args[0] in marks else marks - {slot}
        return marks
    if not args or not REGISTER.fullmatch(args[0]) or mnemonic.startswith(NO_WRITE):
        return marks
    if mnemonic == "la" and memory:
        holds = memory.group(2) in marks
    elif mnemonic.startswith("l"):
        # what a load from the TOC or from a marked stack slot gets; other loads get data
        holds = bool(memory) and ((mnemonic == "lwz" and memory.group(2) == "r2") or
                                  (memory.group(2) == "r1" and "stack" + memory.group(1) in marks))
    else:
        # arithmetic passes an address on
        holds = any(a in marks for a in args[1:])
    return marks | {args[0]} if holds else marks - {args[0]}


def toc_vector_accesses(listing):
    """(function, offset, instruction) for each vector load or store that may go through a TOC address.

    A register holds a TOC address from `lwz rN,d(r2)` until it is written with
    something else. Arithmetic passes it on, and so does a stack slot it is
    stored in. Branches and calls are followed, without their conditions, and
    the marks of every path that reaches an instruction are joined: a false
    alarm is possible. An address that comes back from a call, or out of memory
    other than the stack, is not followed.
    """
    code, starts = parse(listing)
    at = {address: index for index, (address, _, _, _) in enumerate(code)}
    marks = [frozenset() for _ in code]
    reached = [False] * len(code)
    work = list(starts)
    for index in starts:
        reached[index] = True
    while work:
        index = work.pop()
        _, mnemonic, operands, _ = code[index]
        args = [a.strip() for a in operands.split(",")] if operands else []
        after = transfer(marks[index], mnemonic, args)
        for following in successors(code, index, at):
            joined = marks[following] | after
            if not reached[following] or joined != marks[following]:
                reached[following] = True
                marks[following] = joined
                work.append(following)
    found = []
    for index, (address, mnemonic, operands, function) in enumerate(code):
        args = [a.strip() for a in operands.split(",")] if operands else []
        if reached[index] and mnemonic in VECTOR_MEMORY and len(args) == 3 and (
                args[1] in marks[index] or args[2] in marks[index]):
            offset = address - code[max(s for s in starts if s <= index)][0] if starts else address
            found.append((function, f"{offset:x}", f"{mnemonic} {operands}"))
    return found


def main(argv):
    if len(argv) != 3:
        print(__doc__, file=sys.stderr)
        return 2
    objdump, directory = argv[1], Path(argv[2])
    objects = sorted(p for p in directory.rglob("*_altivec.c.o*")
                     if p.is_file() and p.name.endswith((".c.o", ".c.obj")))
    if not objects:
        print(f"altivec_constants.py: no *_altivec.c objects under {directory}", file=sys.stderr)
        return 1
    failed = False
    for path in objects:
        try:
            listing = subprocess.run([objdump, "-d", "-Mppc,altivec", str(path)], check=True,
                                     capture_output=True, text=True).stdout
        except (OSError, subprocess.CalledProcessError) as error:
            output = getattr(error, "stderr", None) or str(error)
            print(f"altivec_constants.py: {objdump} could not read {path}:\n{output.rstrip()}\n"
                  "bash check_retro68.sh says whether the toolchain still runs on this host.",
                  file=sys.stderr)
            return 1
        for function, offset, text in toc_vector_accesses(listing):
            print(f"{path}: {function}+0x{offset}: {text} reads or writes through an address "
                  "from the TOC; build the constant in registers (src/qcommon/q_altivec.h)",
                  file=sys.stderr)
            failed = True
    return 1 if failed else 0


if __name__ == "__main__":
    sys.exit(main(sys.argv))
