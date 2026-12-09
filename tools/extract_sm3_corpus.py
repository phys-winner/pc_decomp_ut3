"""Extract length-framed SM3 programs from local UE3 shader caches."""

import argparse
import hashlib
from pathlib import Path
import re
import struct
import tempfile


VERSION = re.compile(rb"\x00\x03[\xfe\xff]\xff")
U32 = struct.Struct("<I")
CTAB = int.from_bytes(b"CTAB", "little")


def programs(data):
    for candidate in VERSION.finditer(data):
        start = candidate.start()
        if start < 4:
            continue
        size = U32.unpack_from(data, start - 4)[0]
        end = start + size
        if size < 12 or size > 4 * 1024 * 1024 or size % 4 or end > len(data):
            continue
        if U32.unpack_from(data, end - 4)[0] != 0xFFFF:
            continue
        pos = start + 4
        have_ctab = False
        while pos < end:
            token = U32.unpack_from(data, pos)[0]
            if token == 0xFFFF:
                if pos + 4 == end and have_ctab:
                    yield data[start:end]
                break
            if token & 0x80000000:
                break
            if (token & 0xFFFF) == 0xFFFE:
                operands = (token >> 16) & 0x7FFF
                if operands and pos + 8 <= end and U32.unpack_from(data, pos + 4)[0] == CTAB:
                    have_ctab = True
            else:
                operands = (token >> 24) & 15
            pos += 4 * (1 + operands)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("cache", nargs="+", type=Path)
    parser.add_argument("--output", required=True, type=Path)
    parser.add_argument("--unique", action="store_true", help="Keep one copy of identical programs")
    args = parser.parse_args()
    if args.output.resolve() in {path.resolve() for path in args.cache}:
        parser.error("The output must be separate from the input caches.")
    shaders = []
    for cache in args.cache:
        data = cache.read_bytes()
        before = len(shaders)
        shaders.extend(programs(data))
        print(f"{cache.name}: {len(shaders) - before} programs, SHA-256 {hashlib.sha256(data).hexdigest()}")
    if not shaders:
        parser.error("No complete SM3 records found.")
    if args.unique:
        shaders = list(dict.fromkeys(shaders))
    args.output.parent.mkdir(parents=True, exist_ok=True)
    with tempfile.NamedTemporaryFile(dir=args.output.parent, delete=False) as output:
        temporary = Path(output.name)
        try:
            output.write(U32.pack(len(shaders)))
            for shader in shaders:
                output.write(U32.pack(len(shader)))
                output.write(shader)
            output.close()
            temporary.replace(args.output)
        finally:
            temporary.unlink(missing_ok=True)
    print(f"Extracted {len(shaders)} programs")


if __name__ == "__main__":
    main()
