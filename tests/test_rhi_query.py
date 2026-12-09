"""Run production query ownership, queue, pool, wait and RHI ABI adapters."""
from pathlib import Path
import subprocess
import tempfile

ROOT = Path(__file__).resolve().parents[1]
def _sl5_root():
    for cand in Path(__file__).resolve().parents:
        if (cand / 'generated/ut3/functions_0692.c').is_file():
            return cand
    raise SystemExit('generated tree not found')
_SL5 = _sl5_root()
host = ROOT / "android/host"
resource = (host / "d3d9_resource.c").read_text()
query = resource[resource.index("static void_com_class query_class;"):resource.index("/* ============================================================= state blocks */")]
wait = (host / "query_native.c").read_text()
wait = wait[wait.index("extern void __real_sub_01590CF0"):]
fixture = (ROOT / "tests/test_rhi_query.c").read_text()
fixture = fixture.replace('/* PRODUCTION_QUERY */', query).replace('/* PRODUCTION_WAIT */', wait)
fixture = fixture.replace('/* PRODUCTION_HOOKS */', (host / "rhi_query.inc").read_text())
with tempfile.TemporaryDirectory(prefix="ut3-rhi-query-") as temp:
    source, binary = Path(temp) / "test.c", Path(temp) / "test"
    source.write_text(fixture)
    subprocess.run(["cc", "-std=gnu11", "-O2", "-Wall", "-Wextra", "-Werror",
                    "-Wno-unused-function", "-Wno-unused-variable", "-ffunction-sections",
                    "-fdata-sections", "-pthread", "-I" + str(host), str(source),
                    str(ROOT / "android/host/rhi_context.c"), "-Wl,--gc-sections",
                    "-lGLESv2", "-o", str(binary)], check=True)
    subprocess.run([str(binary)], check=True, timeout=30)

    vk_source = (ROOT / "tests/test_rhi_query_vk.c").read_text().replace(
        "/* PRODUCTION_VK_QUERIES */", (host / "rhi_vk_queries.inc").read_text())
    source.write_text(vk_source)
    subprocess.run(["cc", "-std=gnu11", "-O2", "-Wall", "-Wextra", "-Werror",
                    "-Wno-unused-function", "-I" + str(_SL5 / "reference/dxvk/include/vulkan/include"),
                    str(source), "-o", str(binary)], check=True)
    subprocess.run([str(binary)], check=True, timeout=30)
