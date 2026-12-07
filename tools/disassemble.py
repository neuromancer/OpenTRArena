"""Disassemble a range of a DOS MZ load module with Capstone (16-bit x86)."""

import argparse
import hashlib
from pathlib import Path
import struct

from capstone import Cs, CS_ARCH_X86, CS_GRP_BRANCH_RELATIVE, CS_MODE_16
from capstone.x86_const import X86_OP_IMM


def integer(value):
    return int(value, 0)


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("exe", type=Path)
    parser.add_argument("offset", nargs="?", type=integer, help="linear load-module offset (default: entry point)")
    parser.add_argument("--cs", type=integer, help="code segment for the range, relative to the module")
    parser.add_argument("--size", type=integer, default=128, help="maximum bytes to disassemble")
    args = parser.parse_args()
    data = args.exe.read_bytes()
    if data[:2] != b"MZ" or len(data) < 28:
        parser.error("expected a DOS MZ executable")
    last, pages = struct.unpack_from("<HH", data, 2)
    header = 16 * struct.unpack_from("<H", data, 8)[0]
    ip, cs = struct.unpack_from("<HH", data, 20)
    end = (pages - 1) * 512 + (last or 512)
    if not 28 <= header < end <= len(data):
        parser.error("invalid MZ load-module extent")
    module = data[header:end]
    start = ((cs * 16 + ip) & 0xFFFFF) if args.offset is None else args.offset
    if not (0 <= start < len(module) and args.size > 0):
        parser.error("range falls outside the load module")
    segment = args.cs if args.cs is not None else (cs if args.offset is None else 0)
    offset = (start - 16 * segment) & 0xFFFFF
    if not 0 <= segment <= 0xFFFF or offset > 0xFFFF:
        parser.error("supply --cs with the real-mode code segment containing this offset")
    print(f"module SHA-256 {hashlib.sha256(module).hexdigest()}   entry {cs:04x}:{ip:04x}")
    engine = Cs(CS_ARCH_X86, CS_MODE_16)
    engine.detail = True
    size = min(args.size, 0x10000 - offset)
    for insn in engine.disasm(module[start:start + size], offset):
        operands = insn.op_str
        if insn.group(CS_GRP_BRANCH_RELATIVE) and insn.operands[0].type == X86_OP_IMM and insn.imm_size < 4:
            # A near branch wraps IP inside the current 16-bit code segment.
            operands = f"0x{insn.operands[0].imm & 0xffff:04x}"
        address = (segment * 16 + insn.address) & 0xFFFFF
        print(f"{address:05x}  {segment:04x}:{insn.address:04x}  {insn.mnemonic:8} {operands}")
