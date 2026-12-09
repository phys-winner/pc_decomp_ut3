"""Translate a local SM3 corpus to an Android shader archive on Windows."""

import argparse
from pathlib import Path
import subprocess
import sys
import tempfile

from build_android import MOJO_SOURCES, ROOT

sys.path.insert(0, str(ROOT / "tests"))
from host_environment import CLANG, environment


def build_translator(build, main_source=ROOT / "android/shaderlib/shaderc.c"):
    mojo = ROOT / "reference/mojoshader"
    sources = [main_source, ROOT / "android/host/shader_pairs.c"]
    sources.extend(mojo / name for name in MOJO_SOURCES)
    flags = ["/nologo", "/O2", "/std:c11", "/clang:--target=x86_64-pc-windows-msvc",
             "/clang:-Wno-int-conversion", "/W0", f"/I{mojo}", f"/I{ROOT / 'android/runtime'}",
             "/DMOJOSHADER_FLIP_RENDERTARGET", "/DMOJOSHADER_DEPTH_CLIPPING", "/DMOJOSHADER_VK_ALPHA_TEST",
             "/DSUPPORT_PROFILE_SPIRV=1",
             *(f"/DSUPPORT_PROFILE_{name}=0" for name in ("HLSL", "ARB1", "ARB1_NV", "METAL", "GLSPIRV", "GLSL120"))]
    env, linker = environment("x64")
    objects = []
    for source in sources:
        obj = build / (source.stem + ".obj")
        subprocess.run([str(CLANG), *flags, "/c", str(source), f"/Fo{obj}"], cwd=build, env=env, check=True)
        objects.append(str(obj))
    exe = build / "ut3-shaderc.exe"
    subprocess.run([str(linker), "/nologo", *objects, f"/OUT:{exe}"], cwd=build, env=env, check=True)
    return exe


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("corpus", type=Path, help="The unique SM3 corpus produced by extract_sm3_corpus.py")
    parser.add_argument("--format", choices=("gles", "spirv"), required=True)
    parser.add_argument("--output", type=Path, required=True)
    args = parser.parse_args()
    output = args.output.resolve()
    if output == args.corpus.resolve():
        parser.error("The archive must be separate from the input corpus.")
    output.parent.mkdir(parents=True, exist_ok=True)
    with tempfile.TemporaryDirectory(prefix="ut3-shaderc-", dir=output.parent) as scratch:
        build = Path(scratch)
        translator = build_translator(build)
        result = build / "library.bin"
        subprocess.run([str(translator), args.format, str(args.corpus.resolve()), str(result)], check=True)
        result.replace(output)
    print(f"{output} ({output.stat().st_size:,} bytes)")


if __name__ == "__main__":
    main()
