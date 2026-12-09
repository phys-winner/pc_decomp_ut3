"""Regress V2 map bounds, recording, int32 packing and setter accounting."""
from pathlib import Path
import subprocess
import tempfile

ROOT = Path(__file__).resolve().parents[1]
host = ROOT / "android/host"
device = (host / "d3d9_device.c").read_text()
shader = (host / "d3d9_shader.c").read_text()
d3dx = (host / "d3dx9.c").read_text()


def function(source, marker):
    start = source.index(marker)
    opening = source.index("{", start)
    depth, end = 1, opening + 1
    while depth:
        depth += (source[end] == "{") - (source[end] == "}")
        end += 1
    return source[start:end]


program = shader[shader.index("typedef struct { int type, index, count; } umap_t;"):
                 shader.index("static program_t *programs[")]
mapping = function(shader, "static int build_map(")
setter = function(device, "uint32_t d3d_set_constants(")
adapters = function(device, "static inline uint32_t api_set_vs_constants(") + "\n"
adapters += function(device, "static inline uint32_t api_set_ps_constants(") + "\n"
adapters += device[device.index("#define CONST_SET("):device.index("#define CONST_GET(")]
for stage in ("Vertex", "Pixel"):
    for bank in ("I", "B"):
        adapters += function(device, f"COM_METHOD(dev, Set{stage}ShaderConstant{bank},") + "\n"
apply = device[device.index("    int constants = 0;   /* shader constants recorded"):
               device.index("    FOR_FLAGS(i, sb->rec_transform", device.index("    int constants = 0;"))]
writers = d3dx[d3dx.index("static void write_f("):d3dx.index("COM_METHOD(ct, SetMatrix,")]
fixture = (ROOT / "tests/test_rhi_review_v2.c").read_text()
fixture = fixture.replace("/* PRODUCTION_MAP */", program + mapping)
fixture = fixture.replace("/* PRODUCTION_SETTER */", setter + "\n" + adapters)
fixture = fixture.replace("/* PRODUCTION_APPLY */", apply)
fixture = fixture.replace("/* PRODUCTION_D3DX */", writers)
with tempfile.TemporaryDirectory(prefix="ut3-rhi-v2-") as temp:
    source, binary = Path(temp) / "test.c", Path(temp) / "test"
    source.write_text(fixture)
    subprocess.run(["cc", "-std=gnu11", "-O2", "-Wall", "-Wextra", "-Werror",
                    "-Wno-unused-function", "-pthread", "-I" + str(host), str(source),
                    str(host / "rhi_context.c"), "-o", str(binary)], check=True)
    subprocess.run([str(binary)], check=True, timeout=30)
