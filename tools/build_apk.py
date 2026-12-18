"""Build the local Android UT3 launcher and bundle prepared shader archives."""
import argparse
import hashlib
import json
import mmap
import os
from pathlib import Path
import shutil
import ssl
import struct
import subprocess
import sys
import tempfile
import zipfile
import zlib
from build_android import LAUNCHER, elf_has_tls, native_dependencies, sha

ROOT = Path(__file__).resolve().parents[1]
# Pinned prebuilt drivers with ELF thread-local storage, which Bionic loads from Android 10 (API 29): they
# belong to renderer modes that port.json limits by their own "minSdk". Everything else in the APK,
# OpenAL Soft included (rebuilt for API 26), must load on the manifest's minSdkVersion.
API29_LIBRARIES = ("libut3_turnip.so", "libvulkan_panfrost.so")
SHADER_ARCHIVES = {"stock-shaders.utsl": b"UT3GLSL1", "stock-shaders.utsp": b"UT3SPRV3"}
SHADER_ARCHIVE_DEFLATE = 1
SHADER_ENTRY = struct.Struct("<QIIII")


def run(*args):
    subprocess.run([str(arg) for arg in args], cwd=ROOT, check=True)


def strip_for_apk(source, target, strip):
    if source.resolve() == target.resolve():
        raise ValueError("Keep the unstripped library for offline symbols")
    run(strip, "--strip-unneeded", "-o", target, source)


def shader_archive_receipts(directory):
    receipts = {}
    for name, magic in SHADER_ARCHIVES.items():
        path = directory / name
        size = path.stat().st_size
        with path.open("rb") as stream:
            header = stream.read(16)
        if len(header) < 16 or size > 0xFFFFFFFF:
            raise ValueError(f"Invalid shader archive size: {path}")
        signature, entries, reserved = struct.unpack("<8sII", header)
        if signature != magic or reserved or not entries or 16 + SHADER_ENTRY.size * entries > size:
            raise ValueError(f"Invalid shader archive header: {path}")
        receipts[name] = {"entries": entries, "bytes": size, "sha256": sha(path)}
    return receipts


def pack_shader_archive(source, target, receipt):
    with source.open("rb") as stream, mmap.mmap(stream.fileno(), 0, access=mmap.ACCESS_READ) as raw:
        if hashlib.sha256(raw).hexdigest() != receipt["sha256"]:
            raise ValueError(f"Shader archive changed during APK packaging: {source}")
        count = receipt["entries"]
        table_end = 16 + count * SHADER_ENTRY.size
        index = bytearray(table_end - 16)
        previous = ()
        stored = {}
        with target.open("wb") as packed:
            packed.write(struct.pack("<8sII", raw[:8], count, SHADER_ARCHIVE_DEFLATE))
            packed.seek(table_end)
            for i, (key, shader_bytes, variant, offset, size) in enumerate(SHADER_ENTRY.iter_unpack(raw[16:table_end])):
                order = key, shader_bytes, variant
                if offset < table_end or offset % 4 or size < 24 or offset + size > len(raw) or order <= previous:
                    raise ValueError(f"Invalid entry {i} in shader archive: {source}")
                previous = order
                record = raw[offset:offset + size]
                digest = hashlib.sha256(record).digest()
                shared = stored.get(digest)
                if shared and size == shared[1] and record == raw[shared[0]:shared[0] + size]:
                    packed_offset, packed_size = shared[2:]
                else:
                    packed_offset = packed.tell()
                    encoded = zlib.compress(record, 6)
                    packed.write(struct.pack("<I", size))
                    packed.write(encoded)
                    packed.write(bytes((-packed.tell()) % 4))
                    packed_size = 4 + len(encoded)
                    stored[digest] = offset, size, packed_offset, packed_size
                SHADER_ENTRY.pack_into(index, i * SHADER_ENTRY.size, key, shader_bytes, variant, packed_offset, packed_size)
            packed.seek(16)
            packed.write(index)
    return {"entries": count, "bytes": target.stat().st_size, "sha256": sha(target),
            "compression": "per-record zlib", "source_bytes": receipt["bytes"], "source_sha256": receipt["sha256"]}


# The launcher lists assets/native-licenses by file name: name each text after its component.
LICENSE_TITLES = {
    "LICENSE": "DXVK.txt",
    "COPYING.MinGW-w64.txt": "MinGW-w64 headers (DXVK).txt",
    "OpenAL-COPYING.txt": "OpenAL Soft.txt",
    "OpenAL-PFFFT-LICENSE.txt": "PFFFT (OpenAL Soft).txt",
    "fmt-LICENSE.txt": "fmt (OpenAL Soft).txt",
    "GSL-LICENSE.txt": "Microsoft GSL (OpenAL Soft).txt",
    "Oboe-LICENSE.txt": "Oboe.txt",
    "SOURCE-PROVENANCE.txt": "Native audio sources.txt",
    "LLVM-NDK-NOTICE.txt": "LLVM libc++ (Android NDK).txt",
    "adrenotools.BSD-2-Clause.txt": "adrenotools.txt",
    "linkernsbypass.BSD-2-Clause.txt": "linkernsbypass.txt",
    "Turnip-LICENSE-NOTE.txt": "Mesa Turnip.txt",
    "PanVK-NOTICE.txt": "Mesa PanVK.txt",
}
# Generic file names of a component's own folder (reference/<folder>/<name>).
FOLDER_LICENSE_TITLES = {
    ("vkd3d", "COPYING"): "vkd3d-shader (LGPL-2.1).txt",
    ("vkd3d", "AUTHORS"): "vkd3d-shader authors.txt",
}


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--library", type=Path, help="Use an already built libut3.so")
    parser.add_argument("--shader-archive-dir", type=Path,
                        help="Bundle both stock shader archives from this directory (default build/shader-library, when prepared)")
    parser.add_argument("--output", type=Path, default=ROOT / "build/apk/ut3.apk")
    args = parser.parse_args()
    shader_dir = args.shader_archive_dir or ROOT / "build/shader-library"
    source_archives = {}
    if args.shader_archive_dir or any((shader_dir / name).exists() for name in SHADER_ARCHIVES):
        try:
            source_archives = shader_archive_receipts(shader_dir)
        except (OSError, ValueError) as error:
            parser.error(str(error))
    sdk = Path(os.environ.get("ANDROID_SDK_ROOT", Path.home() / "AppData/Local/Android/Sdk"))
    ndk = Path(os.environ.get("ANDROID_NDK_HOME", sdk / "ndk/27.2.12479018"))
    strip = ndk / "toolchains/llvm/prebuilt/windows-x86_64/bin/llvm-strip.exe"
    tools = sdk / "build-tools/37.0.0"
    android = sdk / "platforms/android-37.2/android.jar"
    java = Path(os.environ["JAVA_HOME"]) / "bin"
    library = args.library or ROOT / "build/android/libut3.so"
    if not args.library:
        run(sys.executable, ROOT / "tools/build_android.py", "--shared")
    library = library.resolve()
    data = library.read_bytes()
    if len(data) < 64 or data[:5] != b"\x7fELF\x02" or struct.unpack_from("<HH", data, 16) != (3, 183):
        parser.error("The APK requires an AArch64 ELF shared library")
    runtime, pinned, licenses = native_dependencies()
    native_pins = {path.relative_to(ROOT).as_posix(): digest for path, digest in pinned.items()}
    built = json.loads(library.with_suffix(".json").read_text())
    if built.get("sha256") != hashlib.sha256(data).hexdigest() or built.get("native_dependencies") != native_pins:
        parser.error("Game library receipt does not match the current native audio/DXVK bundle; rebuild it first")
    out = args.output.resolve()
    out.parent.mkdir(parents=True, exist_ok=True)
    # Release signing: a signer config (PORT_SIGNING_CONFIG, else the maintainer's machine config); without one,
    # a local debug keystore, as a debug build would use. Updates install only over the same signer.
    config = Path(os.environ.get("PORT_SIGNING_CONFIG", Path.home() / ".agents/skills/adapt-arm32-game/machine_config.json"))
    if config.is_file():
        signing = json.loads(config.read_text())["signer"]
        signer_dir = Path(signing["dir"])
        certificate = signer_dir / signing["cert"]
        key = signer_dir / signing["key"]
        for required in (certificate, key):
            if not required.is_file():
                parser.error(f"Configured portable signing input is missing: {required}")
        certificate_sha = hashlib.sha256(ssl.PEM_cert_to_DER_cert(certificate.read_text())).hexdigest()
        if certificate_sha != signing["expected_cert_sha256"]:
            parser.error("Configured signing certificate SHA256 mismatch")
        sign = ["--key", key, "--cert", certificate]
    else:
        keystore = ROOT / "build/android/debug.keystore"
        if not keystore.exists():
            keystore.parent.mkdir(parents=True, exist_ok=True)
            run(java / "keytool.exe", "-genkeypair", "-keystore", keystore, "-storepass", "android", "-keypass", "android",
                "-alias", "androiddebugkey", "-keyalg", "RSA", "-keysize", "2048", "-validity", "10000",
                "-dname", "CN=Android Debug,O=Android,C=US")
        sign = ["--ks", keystore, "--ks-pass", "pass:android", "--key-pass", "pass:android"]
        certificate_sha = None
    # Always the SDK signer: older ones do not know --alignment-preserved.
    signer = tools / "lib/apksigner.jar"
    script = ROOT / "build/uscript/AndroidPort.u"
    sources = sorted((ROOT / "android/uscript/AndroidPort/Classes").glob("*.uc"))
    script_receipt = json.loads(script.with_suffix(".json").read_text()) if script.with_suffix(".json").is_file() else {}
    source_pins = {str(path.relative_to(ROOT)): sha(path) for path in sources}
    if (not script.is_file() or sha(script) != script_receipt.get("sha256") or
            source_pins != script_receipt.get("sources") or
            sha(ROOT / "tools/build_uscript.py") != script_receipt.get("tool_sha256")):
        run(sys.executable, ROOT / "tools/build_uscript.py")
        script_receipt = json.loads(script.with_suffix(".json").read_text())
    if sha(script) != script_receipt["sha256"] or any(sha(ROOT / path) != expected for path, expected in script_receipt["sources"].items()):
        parser.error("AndroidPort script package or sources changed during compilation")
    with tempfile.TemporaryDirectory(prefix="ut3-apk-", dir=out.parent) as temporary:
        stage = Path(temporary)
        shader_archives = {name: pack_shader_archive(shader_dir / name, stage / name, info)
                           for name, info in source_archives.items()}
        packaged_library = stage / "libut3.so"
        strip_for_apk(library, packaged_library, strip)
        packaged_library_sha = sha(packaged_library)
        packaged_library_size = packaged_library.stat().st_size
        if sha(library) != built["sha256"]:
            raise ValueError("Game library changed while preparing the APK")
        classes, dex, assets = stage / "classes", stage / "dex", stage / "assets"
        for directory in (classes, dex, assets):
            directory.mkdir()
        for name, source in (("THIRD_PARTY_NOTICES.md", ROOT / "THIRD_PARTY_NOTICES.md"),
                             ("GPL-3.0.txt", ROOT / "reference/homm5/LICENSE"),
                             ("pcrecomp-license.txt", ROOT / "reference/pcrecomp/LICENSE"),
                             ("mojoshader-license.txt", ROOT / "reference/mojoshader/LICENSE.txt"),
                             ("fsr1-license.txt", ROOT / "reference/fsr1/FSR1-MIT.txt"),
                             ("sgsr1-license.txt", ROOT / "reference/sgsr1/SGSR1-BSD-3-Clause.txt"),
                             ("x87-attribution.md", ROOT / "reference/homm5/x87-attribution/README.md")):
            if source.is_file():
                shutil.copy2(source, assets / name)
        native_licenses = assets / "native-licenses"
        native_licenses.mkdir()
        for source in licenses:
            title = FOLDER_LICENSE_TITLES.get((source.parent.name, source.name))
            if not title:
                title = source.parent.name + ".txt" if source.parent.name in ("astcenc", "etcpak") else LICENSE_TITLES.get(source.name, source.name)
            target = native_licenses / title
            if target.exists():
                parser.error(f"Two native licenses would share the name {target.name}")
            shutil.copy2(source, target)
        shutil.copy2(script, assets / "AndroidPort.u")
        for options in (ROOT / "android/uscript/AndroidPort").glob("AndroidPortOptions*.ini"):
            shutil.copy2(options, assets / options.name)
        # The launcher: its sources in this game's package, the manifest with its markers expanded,
        # assets/launcher (port.json, build.json) and the icons of android/app/res.
        if LAUNCHER is None:
            parser.error("The launcher base is missing: add it as android/launcher (git submodule) or beside the project")
        sys.path.insert(0, str(LAUNCHER / "tools"))
        import launcher as port_launcher
        prepared = port_launcher.prepare(ROOT / "android/port.json", ROOT / "android/app/AndroidManifest.xml", stage / "launcher")
        shutil.copytree(Path(prepared["assets"]) / "launcher", assets / "launcher")
        renderers = json.loads((ROOT / "android/port.json").read_text(encoding="utf-8"))["distributions"][0]["renderers"]
        # The launcher's Vulkan driver check (process :probe) behind the DXVK modes.
        manifest_text = Path(prepared["manifest"]).read_text(encoding="utf-8")
        min_sdk = int(port_launcher.manifest_attribute(manifest_text, "android:minSdkVersion"))
        probe = port_launcher.build_probe(stage / "probe", prepared["package"], api=min_sdk) if prepared["probe"] else None
        if min_sdk < 29:
            # Android 8-9 refuse a library with ELF TLS; say so here and not on the player's phone.
            checked = {"libut3.so": packaged_library, **runtime}
            if probe is not None:
                checked[probe.name] = probe
            blocked = sorted(name for name, path in checked.items() if name not in API29_LIBRARIES and elf_has_tls(path))
            if blocked:
                parser.error(f"minSdkVersion {min_sdk}, but these libraries have a PT_TLS segment (API 29+): {', '.join(blocked)}")
        resources = stage / "resources.zip"
        run(tools / "aapt2.exe", "compile", "--dir", ROOT / "android/app/res", "-o", resources)
        run(tools / "aapt2.exe", "link", "-I", android, "--manifest", prepared["manifest"],
            "-A", assets, resources, "-o", stage / "base.apk")
        sources = sorted((ROOT / "android/app/src").rglob("*.java")) + [Path(p) for p in prepared["sources"]]
        run(java / "javac.exe", "--release", "8", "-encoding", "UTF-8", "-cp", android, "-d", classes, *sources)
        run(java / "java.exe", "-cp", tools / "lib/d8.jar", "com.android.tools.r8.D8",
            "--lib", android, "--min-api", min_sdk, "--output", dex, *sorted(classes.rglob("*.class")))
        unsigned = stage / "unsigned.apk"
        shutil.copy2(stage / "base.apk", unsigned)
        with zipfile.ZipFile(unsigned, "a", zipfile.ZIP_DEFLATED) as apk:
            apk.write(dex / "classes.dex", "classes.dex")
            for name in shader_archives:
                apk.write(stage / name, "assets/" + name, compress_type=zipfile.ZIP_STORED)
            apk.write(packaged_library, "lib/arm64-v8a/libut3.so")
            for name, source in sorted(runtime.items()):
                apk.write(source, "lib/arm64-v8a/" + name)
            if probe is not None:
                apk.write(probe, "lib/arm64-v8a/" + probe.name)
            probe_sha = hashlib.sha256(probe.read_bytes()).hexdigest() if probe is not None else None
        # The mapped shader index contains 64-bit values.
        alignment = "8" if shader_archives else "4"
        run(tools / "zipalign.exe", "-f", "-P", "16", alignment, unsigned, stage / "aligned.apk")
        # Without this apksigner moves stored entries back to 4-byte alignment.
        run(java / "java.exe", "-jar", signer, "sign", *sign, "--alignment-preserved", "true", "--out", out, stage / "aligned.apk")
        run(java / "java.exe", "-jar", signer, "verify", "--verbose", out)
        run(tools / "zipalign.exe", "-c", "-P", "16", "4", out)
        with zipfile.ZipFile(out) as apk, out.open("rb") as raw:
            for name, expected in shader_archives.items():
                entry = apk.getinfo("assets/" + name)
                # The local ZIP header ends with the lengths of the name and extra fields.
                raw.seek(entry.header_offset + 26)
                name_bytes, extra_bytes = struct.unpack("<HH", raw.read(4))
                offset = entry.header_offset + 30 + name_bytes + extra_bytes
                if offset % 8:
                    raise ValueError(f"Packaged shader archive is not 8-byte aligned: {name}")
                with apk.open(entry) as stream:
                    digest = hashlib.file_digest(stream, "sha256").hexdigest()
                if entry.compress_type != zipfile.ZIP_STORED or entry.file_size != expected["bytes"] or digest != expected["sha256"]:
                    raise ValueError(f"Packaged shader archive differs from its input: {name}")
    if any(sha(path) != digest for path, digest in pinned.items()):
        raise ValueError("Native dependencies changed during APK packaging")
    receipt = {"apk": str(out), "sha256": sha(out),
               "library": str(library), "library_sha256": hashlib.sha256(data).hexdigest(),
               "packaged_library_sha256": packaged_library_sha,
               "library_bytes": len(data), "packaged_library_bytes": packaged_library_size,
               "strip_tool_sha256": sha(strip),
               "package": "org.ut3.port", "native_dependencies": native_pins,
               "signer_certificate_sha256": certificate_sha or "debug keystore build/android/debug.keystore",
               "native_settings_package_sha256": script_receipt["sha256"],
               "shader_archives": shader_archives,
               "min_sdk": min_sdk, "renderers": renderers, "audio": "OpenAL Soft / Oboe AAudio",
               "launcher": {"package": prepared["package"], "base": str(LAUNCHER), "commit": port_launcher.git_commit(LAUNCHER),
                            "probe_sha256": probe_sha},
               "gameplay": "NOT YET VERIFIED"}
    out.with_suffix(".json").write_text(json.dumps(receipt, indent=2) + "\n")
    print(json.dumps(receipt, indent=2))


if __name__ == "__main__":
    main()
