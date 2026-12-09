"""Whole UT3 (UE3 v512) packages for the PC tools: compressed chunks are decoded with the port's own
LZO1X block decoder.

The decoder is the text of android/host/lzo_native.c between its `lzo_length` and `lzo_overlaps`
functions, compiled for Windows into build/host-tools/ut3lzo.dll: the offline tools exercise the same
code the game runs, on every block of the real packages (expand() checks each block's size against the
package's own tables).
"""
import ctypes
import hashlib
from pathlib import Path
import struct
import subprocess
import sys
import zlib

ROOT = Path(__file__).resolve().parents[1]
TAG = 0x9E2A83C1
COMPRESS_ZLIB, COMPRESS_LZO = 1, 2
_decoder = None


def lzo_decoder():
    """ctypes handle of the host build of the game's LZO1X block decoder."""
    global _decoder
    if _decoder is not None:
        return _decoder
    source = (ROOT / "android/host/lzo_native.c").read_text(encoding="utf-8")
    start, end = source.index("static int lzo_length("), source.index("static int lzo_overlaps(")
    text = ("#include <stdint.h>\n#include <stddef.h>\n#include <string.h>\n#define LZO_BLOCK_MAX 0x20000u\n" +
            source[start:end] +
            "__declspec(dllexport) int ut3_lzo_block(const uint8_t *input, size_t size, uint8_t *output, size_t capacity,"
            " size_t *written)\n{ return lzo_block(input, size, output, capacity, written); }\n")
    out = ROOT / "build/host-tools"
    out.mkdir(parents=True, exist_ok=True)
    digest = hashlib.sha256(text.encode()).hexdigest()[:16]
    library = out / f"ut3lzo-{digest}.dll"
    if not library.is_file():
        sys.path.insert(0, str(ROOT / "tests"))
        from host_environment import CLANG, environment
        env, linker = environment("x64")
        unit = out / f"ut3lzo-{digest}.c"
        unit.write_text(text, encoding="utf-8", newline="\n")
        obj = unit.with_suffix(".obj")
        subprocess.run([str(CLANG), "/nologo", "/O2", "/c", str(unit), f"/Fo{obj}"], env=env, check=True)
        subprocess.run([str(linker), "/nologo", "/DLL", str(obj), f"/OUT:{library}"], env=env, check=True)
    handle = ctypes.CDLL(str(library))
    handle.ut3_lzo_block.argtypes = [ctypes.c_char_p, ctypes.c_size_t, ctypes.c_char_p, ctypes.c_size_t,
                                     ctypes.POINTER(ctypes.c_size_t)]
    handle.ut3_lzo_block.restype = ctypes.c_int
    _decoder = handle
    return handle


def header(data):
    """(compression flags, [(uncompressed offset, uncompressed size, stored offset, stored size)]) or None."""
    if len(data) < 64 or struct.unpack_from("<I", data, 0)[0] != TAG:
        return None
    at = 12
    size, = struct.unpack_from("<i", data, at)
    at += 4 + (size if size >= 0 else -2 * size)
    at += 4 + 6 * 4 + 4 + 16
    generations, = struct.unpack_from("<I", data, at)
    at += 4 + 12 * generations + 8
    compression, count = struct.unpack_from("<II", data, at)
    at += 8
    if count > 4096:
        raise ValueError("too many package chunks")
    return compression, [struct.unpack_from("<IIII", data, at + 16 * index) for index in range(count)]


def expand(data, stats=None):
    """The package as the engine sees it after loading: the header followed by the decoded chunks.

    stats, when given, receives the number of blocks and bytes decoded per codec."""
    parsed = header(data)
    if parsed is None:
        return None
    compression, chunks = parsed
    if not chunks:
        return data
    total = max(offset + size for offset, size, _, _ in chunks)
    out = bytearray(total)
    first = chunks[0][0]
    out[:first] = data[:first]
    decoder = lzo_decoder() if compression & COMPRESS_LZO else None
    for offset, size, stored_at, stored in chunks:
        tag, block, packed, unpacked = struct.unpack_from("<IIII", data, stored_at)
        if tag != TAG or unpacked != size or not block:
            raise ValueError("invalid compressed chunk header")
        count = (unpacked + block - 1) // block
        table = stored_at + 16
        source = table + 8 * count
        written = 0
        for index in range(count):
            c, u = struct.unpack_from("<II", data, table + 8 * index)
            if compression & COMPRESS_LZO:
                buffer = ctypes.create_string_buffer(u)
                produced = ctypes.c_size_t(0)
                if not decoder.ut3_lzo_block(bytes(data[source:source + c]), c, buffer, u, ctypes.byref(produced)) or \
                        produced.value != u:
                    raise ValueError(f"LZO block {index} of the chunk at {stored_at} did not decode to {u} bytes")
                decoded = buffer.raw
            elif compression & COMPRESS_ZLIB:
                decoded = zlib.decompress(data[source:source + c])
                if len(decoded) != u:
                    raise ValueError("zlib block size mismatch")
            else:
                raise ValueError(f"unsupported package compression {compression}")
            out[offset + written:offset + written + u] = decoded
            written += u
            source += c
            if stats is not None:
                key = "lzo" if compression & COMPRESS_LZO else "zlib"
                stats[key + "_blocks"] = stats.get(key + "_blocks", 0) + 1
                stats[key + "_bytes"] = stats.get(key + "_bytes", 0) + u
        if written != size or source != stored_at + stored:
            raise ValueError("compressed chunk size mismatch")
    return bytes(out)
