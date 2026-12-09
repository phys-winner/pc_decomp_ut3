"""Compile the real host registry plus production queue and BSS forwarding adapters.

Guest RHI identity is read from generated/ut3/functions_0692.c: allocator
sub_0158DD20 (0xA4 bytes) calls ctor sub_0158D870, which zeros this+0xC;
update sub_0158BC90 passes that slot to CreateDevice; cleanup is sub_0158CD20
from the deleting destructor sub_0158DCE0. The fixture never takes the size or
the COM slot from rhi_context.c.
"""
from pathlib import Path
import re
import subprocess
import tempfile

ROOT = Path(__file__).resolve().parents[1]
def _sl5_root():
    for cand in Path(__file__).resolve().parents:
        if (cand / 'generated/ut3/functions_0692.c').is_file():
            return cand
    raise SystemExit('generated tree not found')
_SL5 = _sl5_root()
generated = (_SL5 / "generated/ut3/functions_0692.c").read_text(encoding="utf-8", errors="replace")

def function_body(name):
    start = generated.index(f"void {name}(void)")
    nxt = generated.index("\nvoid ", start + 1)
    return generated[start:nxt]

allocator = function_body("sub_0158DD20")
ctor = function_body("sub_0158D870")
update = function_body("sub_0158BC90")
deleting = function_body("sub_0158DCE0")
size = re.search(r"PUSH32\(esp, (0x[0-9A-Fa-f]+)u\); /\* 0x0158DD5D:", allocator)
slot = re.search(r"ebx = esi \+ (0x[0-9A-Fa-f]+); /\* 0x0158C591:", update)
assert size and slot, "generated RHI allocator/CreateDevice slot missing"
assert "RECOMP_CALL(sub_0158D870);" in allocator
assert "esi = ecx;" in ctor and "MEM32(esi + 0xC) = edi;" in ctor
assert "void sub_0158CD20(void)" in generated and "RECOMP_CALL(sub_0158CD20);" in deleting
assert "ret 4" in deleting
instance_bytes = int(size.group(1), 16)
com_offset = int(slot.group(1), 16)
assert instance_bytes == 0xA4 and com_offset == 0xC

thread = (ROOT / "android/host/d3d9_thread.c").read_text()
native = (ROOT / "android/host/rhi_native.inc").read_text()
queue_adapter = thread[thread.index("static void run_shadow_retire"):thread.index("uint64_t d3d_rt_position")]
bss_adapter = native[native.index("static void rhi_shadow_bss_create"):native.index("/* Diagnose only")]
with tempfile.TemporaryDirectory(prefix="ut3-rhi-context-") as temp:
    source = Path(temp) / "test.c"
    source.write_text((ROOT / "tests/test_rhi_context.c").read_text() + "\n" + queue_adapter + bss_adapter)
    binary = Path(temp) / "test"
    subprocess.run(["cc", "-std=gnu11", "-O2", "-Wall", "-Wextra", "-Werror", "-pthread",
                    f"-DRHI_INSTANCE_BYTES={instance_bytes}", f"-DRHI_COM_OFFSET={com_offset}",
                    "-I" + str(ROOT / "android/host"), str(source),
                    str(ROOT / "android/host/rhi_context.c"), "-o", str(binary)], check=True)
    subprocess.run([str(binary)], check=True, timeout=30)
