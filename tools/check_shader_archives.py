"""Check that the stock shader archives cover every SM3 program of the game's cooked packages.

    python tools/check_shader_archives.py GAME_DIR [--archives build/shader-library] [--apk APK] [--report FILE]

The renderers look a shader up by the FNV-1a hash and size of its Direct3D 9 bytecode
(android/host/shader_archive.inc); a program without a variant-0 entry would be translated on the device.
The tool walks every file below GAME_DIR, expands packages with compressed chunks (tools/ue3_package.py),
takes the length-framed SM3 programs the same way as tools/extract_sm3_corpus.py, and looks each one up in stock-shaders.utsl (GLSL ES) and stock-shaders.utsp
(SPIR-V). With --apk the archive indexes are read from the APK's assets instead, so the check is of what is
shipped. Exit code 1 when a program is missing from an archive.
"""
import argparse
import json
from pathlib import Path
import struct
import sys
import zipfile

sys.path.insert(0, str(Path(__file__).resolve().parent))
from extract_sm3_corpus import programs
import ue3_package

ROOT = Path(__file__).resolve().parents[1]
ARCHIVES = {"stock-shaders.utsl": b"UT3GLSL1", "stock-shaders.utsp": b"UT3SPRV3"}
ENTRY = struct.Struct("<QIIII")
MASK = (1 << 64) - 1


def fnv1a(data):
    value = 1469598103934665603
    for byte in data:
        value = ((value ^ byte) * 1099511628211) & MASK
    return value


def index(stream, magic, name):
    signature, count, _flags = struct.unpack("<8sII", stream.read(16))
    if signature != magic or not count:
        raise ValueError(f"Invalid shader archive: {name}")
    table = stream.read(ENTRY.size * count)
    keys = {}
    for key, size, variant, _offset, _bytes in ENTRY.iter_unpack(table):
        keys.setdefault((key, size), set()).add(variant)
    return keys


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("game", type=Path)
    parser.add_argument("--archives", type=Path, default=ROOT / "build/shader-library")
    parser.add_argument("--apk", type=Path, help="Read the archive indexes from this APK's assets")
    parser.add_argument("--report", type=Path)
    args = parser.parse_args()
    indexes = {}
    if args.apk:
        with zipfile.ZipFile(args.apk) as apk:
            for name, magic in ARCHIVES.items():
                with apk.open("assets/" + name) as stream:
                    indexes[name] = index(stream, magic, name)
    else:
        for name, magic in ARCHIVES.items():
            with (args.archives / name).open("rb") as stream:
                indexes[name] = index(stream, magic, name)
    unique = {}
    files = {}
    codec = {}
    packages = compressed = 0
    for path in sorted(p for p in args.game.rglob("*") if p.is_file()):
        if path.suffix.lower() in (".bik", ".ogg", ".txt", ".ini", ".int", ".exe", ".dll", ".tvt", ".bmp"):
            continue
        found = 0
        data = path.read_bytes()
        expanded = ue3_package.expand(data, codec)
        if expanded is not None:
            packages += 1
            compressed += len(expanded) != len(data)
            data = expanded
        for program in programs(data):
            unique.setdefault(program, []).append(path)
            found += 1
        if found:
            files[path.relative_to(args.game).as_posix()] = found
    missing = {name: {} for name in ARCHIVES}
    variants = {name: 0 for name in ARCHIVES}
    for program, sources in unique.items():
        key = (fnv1a(program), len(program))
        for name, keys in indexes.items():
            have = keys.get(key)
            if not have or 0 not in have:
                for source in set(sources):
                    relative = source.relative_to(args.game).as_posix()
                    missing[name][relative] = missing[name].get(relative, 0) + 1
            else:
                variants[name] += len(have)
    report = {
        "game": str(args.game), "source": "APK assets of " + str(args.apk) if args.apk else str(args.archives),
        "packages": packages, "compressed_packages_expanded": compressed, "decoded": codec,
        "files_with_programs": len(files), "program_instances": sum(files.values()), "unique_programs": len(unique),
        "vertex_programs": sum(1 for p in unique if p[2] == 0xFE), "pixel_programs": sum(1 for p in unique if p[2] == 0xFF),
        "archives": {name: {"keys": len(keys), "entries": sum(map(len, keys.values())),
                            "covered_entries": variants[name],
                            "missing_programs": sum(1 for p in unique
                                                    if 0 not in keys.get((fnv1a(p), len(p)), ())),
                            "missing_by_file": dict(sorted(missing[name].items()))}
                     for name, keys in indexes.items()},
        "files": files,
    }
    text = json.dumps(report, indent=2)
    if args.report:
        args.report.parent.mkdir(parents=True, exist_ok=True)
        args.report.write_text(text + "\n", encoding="utf-8")
    summary = {key: value for key, value in report.items() if key != "files"}
    for value in summary["archives"].values():
        value["missing_by_file"] = dict(list(value["missing_by_file"].items())[:20])
    print(json.dumps(summary, indent=2))
    return 1 if any(info["missing_programs"] for info in report["archives"].values()) else 0


if __name__ == "__main__":
    sys.exit(main())
