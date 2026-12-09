"""Inventory of the texture formats in UT3's cooked packages.

    python tools/texture_formats.py GAME_DIR [--report FILE]

Reads every UE3 package below GAME_DIR (.upk, .ut3, .u) with its own header, name, import and export
tables and each Texture2D / TextureCube-face export's tagged properties: the pixel format (EPixelFormat
name), SRGB (the class default is true; a cooked package stores only a false), the compression settings
and the mip count. Packages with compressed chunks are expanded first (tools/ue3_package.py).
The result is what android/port.json's textures.formats states and what the launcher compares with the
selected driver.
"""
import argparse
import collections
import json
from pathlib import Path
import struct
import sys

sys.path.insert(0, str(Path(__file__).resolve().parent))
import ue3_package

TAG = 0x9E2A83C1


class Reader:
    def __init__(self, data):
        self.data, self.at = data, 0

    def u32(self):
        value, = struct.unpack_from("<I", self.data, self.at)
        self.at += 4
        return value

    def i32(self):
        value, = struct.unpack_from("<i", self.data, self.at)
        self.at += 4
        return value

    def fstring(self):
        size = self.i32()
        if size >= 0:
            text = self.data[self.at:self.at + size].split(b"\0")[0].decode("latin-1")
            self.at += size
        else:
            text = self.data[self.at:self.at - 2 * size].decode("utf-16-le").split("\0")[0]
            self.at -= 2 * size
        return text


def package(data):
    r = Reader(data)
    if r.u32() != TAG:
        return None
    version = r.u32()
    r.u32()                       # header size
    r.fstring()                   # folder
    flags = r.u32()
    name_count, name_offset, export_count, export_offset, import_count, import_offset = (r.u32() for _ in range(6))
    r.u32()                       # depends offset
    r.at += 16                    # guid
    generations = r.u32()
    r.at += 12 * generations
    r.u32(), r.u32()              # engine and cooker versions
    compression = r.u32()
    chunks = r.u32()
    info = {"version": version & 0xFFFF, "licensee": version >> 16, "flags": flags,
            "compression": compression, "chunks": chunks}
    r.at = name_offset
    names = []
    for _ in range(name_count):
        names.append(r.fstring())
        r.at += 8                 # object flags
    r.at = import_offset
    imports = []
    for _ in range(import_count):
        r.at += 16                # class package, class name
        r.at += 4                 # outer
        imports.append(names[r.u32()])
        r.at += 4
    r.at = export_offset
    exports = []
    for _ in range(export_count):
        class_index = r.i32()
        r.i32()                   # super
        r.i32()                   # outer
        name = names[r.u32()]
        r.u32()                   # name number
        r.u32()                   # archetype
        r.at += 8                 # object flags
        size, offset = r.u32(), r.u32()
        components = r.u32()
        r.at += 12 * components
        r.u32()                   # export flags
        net_objects = r.u32()
        r.at += 4 * net_objects
        r.at += 16                # guid
        r.u32()                   # package flags
        class_name = imports[-class_index - 1] if class_index < 0 else "Class" if class_index == 0 else "(local)"
        exports.append((class_name, name, offset, size))
    info["names"], info["exports"] = names, exports
    return info


def properties(data, names, offset, size):
    """Tagged properties of an object: {name: value} for the kinds a texture uses."""
    r = Reader(data)
    r.at = offset + 4             # net index
    end = offset + size
    values = {}
    while r.at + 8 <= end:
        name = names[r.u32()]
        r.u32()
        if name == "None":
            break
        kind = names[r.u32()]
        r.u32()
        length, _array = r.u32(), r.u32()
        if kind == "StructProperty":
            r.at += 8
        if kind == "BoolProperty":
            values[name] = bool(r.u32())
            continue
        if kind == "ByteProperty" and length == 8:
            values[name] = names[struct.unpack_from("<I", data, r.at)[0]]
        elif kind == "IntProperty" and length == 4:
            values[name] = struct.unpack_from("<i", data, r.at)[0]
        r.at += length
    return values


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("game", type=Path)
    parser.add_argument("--report", type=Path)
    args = parser.parse_args()
    formats = collections.Counter()
    pixels = collections.Counter()
    settings = collections.Counter()
    compressed, unread, read = 0, [], 0
    classes = collections.Counter()
    codec = {}
    for path in sorted(p for p in args.game.rglob("*") if p.suffix.lower() in (".upk", ".ut3", ".u")):
        relative = path.relative_to(args.game).as_posix()
        data = path.read_bytes()
        try:
            stored = len(data)
            data = ue3_package.expand(data, codec)
            info = package(data) if data is not None else None
        except (struct.error, IndexError, UnicodeDecodeError, ValueError) as error:
            unread.append(f"{relative}: {error}")
            continue
        if info is None:
            unread.append(relative + ": not a UE3 package")
            continue
        compressed += len(data) != stored
        read += 1
        for class_name, name, offset, size in info["exports"]:
            if class_name not in ("Texture2D", "TextureCube", "LightMapTexture2D", "ShadowMapTexture2D", "TextureMovie",
                                  "TextureRenderTarget2D", "TextureFlipBook", "TerrainWeightMapTexture"):
                continue
            classes[class_name] += 1
            if class_name in ("TextureCube", "TextureMovie", "TextureRenderTarget2D"):
                continue
            try:
                values = properties(data, info["names"], offset, size)
            except (struct.error, IndexError) as error:
                unread.append(f"{relative}:{name}: {error}")
                continue
            pixel = values.get("Format", "PF_Unknown(default)")
            srgb = values.get("SRGB", True)
            pixels[pixel] += 1
            formats[pixel.replace("PF_", "") + ("_SRGB" if srgb else "")] += 1
            settings[(values.get("CompressionSettings", "TC_Default"), pixel, srgb)] += 1
    report = {
        "game": str(args.game), "packages_read": read, "compressed_packages_expanded": compressed, "decoded": codec,
        "unread": unread,
        "texture_classes": dict(classes.most_common()),
        "pixel_formats": dict(pixels.most_common()),
        "sampling_formats": dict(formats.most_common()),
        "by_compression_setting": [{"setting": key[0], "format": key[1], "srgb": key[2], "textures": count}
                                   for key, count in settings.most_common()],
    }
    text = json.dumps(report, indent=2)
    if args.report:
        args.report.parent.mkdir(parents=True, exist_ok=True)
        args.report.write_text(text + "\n", encoding="utf-8")
    print(text)
    return 0


if __name__ == "__main__":
    sys.exit(main())
