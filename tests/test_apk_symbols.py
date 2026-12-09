"""Stripping packaging symbols must preserve loaded ARM64 code/data and offline symbols."""
import hashlib
import os
from pathlib import Path
import struct
import subprocess
import sys
import tempfile
import unittest
import zlib

from elftools.elf.elffile import ELFFile

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / "tools"))
import build_apk


def loaded_image(path):
    with path.open("rb") as stream:
        elf = ELFFile(stream)
        sections = {s.name: (s['sh_addr'], s['sh_size'], s['sh_flags'], s['sh_type'],
                            None if s['sh_type'] == 'SHT_NOBITS' else s.data())
                    for s in elf.iter_sections() if s['sh_flags'] & 2}
        loads = [dict(s.header) for s in elf.iter_segments() if s['p_type'] == 'PT_LOAD']
        return sections, loads, elf.get_section_by_name('.symtab') is not None


class ApkSymbolsTest(unittest.TestCase):
    def test_compact_archive_preserves_records_and_variant_keys(self):
        with tempfile.TemporaryDirectory() as temporary:
            source = Path(temporary) / "stock-shaders.utsl"
            target = Path(temporary) / "packed.utsl"
            output = b"#version 310 es\nvoid main() {}\n\0"
            record = struct.pack("<6I", len(output), 0, 0, 0, 0, 2) + output
            offset = 16 + 2 * build_apk.SHADER_ENTRY.size
            padding = bytes(-len(record) % 4)
            index = b"".join(build_apk.SHADER_ENTRY.pack(*key, where, len(record))
                             for key, where in (((21, 16, 0), offset), ((21, 16, 1), offset + len(record) + len(padding))))
            data = struct.pack("<8sII", b"UT3GLSL1", 2, 0) + index + record + padding + record
            source.write_bytes(data)
            receipt = {"entries": 2, "bytes": len(data), "sha256": hashlib.sha256(data).hexdigest()}
            packed = build_apk.pack_shader_archive(source, target, receipt)
            encoded = target.read_bytes()
            self.assertEqual(struct.unpack_from("<8sII", encoded), (b"UT3GLSL1", 2, build_apk.SHADER_ARCHIVE_DEFLATE))
            rows = list(build_apk.SHADER_ENTRY.iter_unpack(encoded[16:offset]))
            self.assertEqual([row[:3] for row in rows], [(21, 16, 0), (21, 16, 1)])
            self.assertEqual(rows[0][3:], rows[1][3:])
            start, length = rows[0][3:]
            self.assertEqual(struct.unpack_from("<I", encoded, start)[0], len(record))
            self.assertEqual(zlib.decompress(encoded[start + 4:start + length]), record)
            self.assertEqual(hashlib.sha256(encoded).hexdigest(), packed["sha256"])

    def test_shader_bundle_requires_both_current_archives(self):
        with tempfile.TemporaryDirectory() as temporary:
            directory = Path(temporary)
            for name, magic in build_apk.SHADER_ARCHIVES.items():
                (directory / name).write_bytes(struct.pack("<8sII", magic, 1, 0) + bytes(24))
            receipts = build_apk.shader_archive_receipts(directory)
            self.assertEqual({name: item["entries"] for name, item in receipts.items()},
                             {"stock-shaders.utsl": 1, "stock-shaders.utsp": 1})
            spirv = directory / "stock-shaders.utsp"
            spirv.write_bytes(struct.pack("<8sII", b"UT3SPRV2", 1, 0) + bytes(24))
            with self.assertRaisesRegex(ValueError, "shader archive header"):
                build_apk.shader_archive_receipts(directory)
            spirv.unlink()
            with self.assertRaises(FileNotFoundError):
                build_apk.shader_archive_receipts(directory)

    def test_arm64_payload_keeps_loaded_image_and_unstripped_input(self):
        sdk = Path(os.environ.get('ANDROID_SDK_ROOT', Path.home() / 'AppData/Local/Android/Sdk'))
        ndk = Path(os.environ.get('ANDROID_NDK_HOME', sdk / 'ndk/27.2.12479018'))
        llvm = ndk / 'toolchains/llvm/prebuilt/windows-x86_64/bin'
        with tempfile.TemporaryDirectory() as temporary:
            directory = Path(temporary)
            source, original, packaged = directory / 'fixture.c', directory / 'original.so', directory / 'packaged.so'
            source.write_text('static volatile int value=41;\nstatic int helper(void){return value+1;}\n'
                              '__attribute__((visibility("default"))) int entry(void){return helper();}\n')
            subprocess.run([str(llvm / 'clang.exe'), '--target=aarch64-linux-android29', '-O0', '-fPIC',
                            '-shared', '-nostdlib', str(source), '-o', str(original)], check=True, capture_output=True)
            original_sha = hashlib.sha256(original.read_bytes()).hexdigest()
            before = loaded_image(original)
            self.assertTrue(before[2])
            build_apk.strip_for_apk(original, packaged, llvm / 'llvm-strip.exe')
            after = loaded_image(packaged)
            self.assertEqual(before[:2], after[:2])
            self.assertFalse(after[2])
            self.assertLess(packaged.stat().st_size, original.stat().st_size)
            self.assertEqual(original_sha, hashlib.sha256(original.read_bytes()).hexdigest())
            with self.assertRaisesRegex(ValueError, 'unstripped'):
                build_apk.strip_for_apk(original, original, llvm / 'llvm-strip.exe')
            self.assertEqual(original_sha, hashlib.sha256(original.read_bytes()).hexdigest())


if __name__ == '__main__':
    unittest.main()
