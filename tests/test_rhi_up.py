"""Compile actual UP spans, queue producers/consumers, legacy API and RHI hooks."""
from pathlib import Path
import os
import subprocess
import tempfile

ROOT = Path(__file__).resolve().parents[1]
def _sl5_root():
    for cand in Path(__file__).resolve().parents:
        if (cand / 'generated/ut3/functions_0692.c').is_file():
            return cand
    raise SystemExit('generated tree not found')
_SL5 = _sl5_root()
host = Path(os.environ.get("RHI_UP_HOST", ROOT / "android/host"))


def function(text, signature):
    start = text.index(signature)
    end = text.index("{", start) + 1
    depth = 1
    while depth:
        depth += (text[end] == "{") - (text[end] == "}")
        end += 1
    return text[start:end] + "\n"


gl = (host / "d3d9_gl.c").read_text()
device = (host / "d3d9_device.c").read_text()
native = (host / "rhi_native.inc").read_text()
vk = (host / "rhi_vk_draw.inc").read_text()
if os.environ.get("FR8_FROZEN"):
    frozen = ROOT / "build/relay-20261202/snap-RH8"
    case = os.environ.get("FR8_CASE")
    old_up = (frozen / "rhi_up.inc").read_text()
    if case == "1":
        old_native = (frozen / "rhi_native.inc").read_text()
        sig = "static void rhi_draw_primitive_up("
        old_reset = function(old_native, "static int rhi_up_reset_matches(")
        old_hook = function(old_native, sig).replace("rhi_up_native_submit(d, &draw, data, stride, 0, 0)",
                                                     "rhi_up_native_submit(d, &draw, data, stride, 0, 0, 0)")
        native = native.replace(function(native, sig),
            (old_reset + old_hook).replace("rhi_up_reset_matches(", "frozen_up_reset_matches("))
source = (ROOT / "tests/test_rhi_up.c").read_text()
source = source.replace("/* HASH */", function(gl, "static uint64_t draw_hash_bytes("))
source = source.replace("/* VK */", function(vk, "int rhi_vk_draw_up_record("))
source = source.replace("/* GLES */", function((host / "rhi_gles_draw.inc").read_text(), "static int rhi_gles_draw_up_record("))
source = source.replace("/* LEGACY_ARGS */", gl[gl.index("typedef struct {\n    uint32_t primitive, start_vertex"):gl.index("static void run_draw_compare(")])
source = source.replace("/* LEGACY_QUEUE */", "\n".join(function(gl, sig) for sig in (
    "static int queue_draw(", "static int rhi_legacy_up_draw(", "int d3d_gl_draw(")))
source = source.replace("/* LEGACY_API */", "#define void_postfx_draw rhi_up_legacy_dispatch\n" + "\n".join(function(device, name) for name in (
    "static uint32_t vertex_count_for(", "static inline void unbind_up_stream(",
    "static inline uint32_t api_draw_primitive_up(", "static inline uint32_t api_draw_indexed_primitive_up(")) + "\n#undef void_postfx_draw\n")
hooks = "static int rhi_native_skip_pending, rhi_native_skip_invalid_decl;\n" + native[native.index('static void rhi_up_reset_state('):native.index('/* Pixel comparison')]
source = source.replace("/* HOOKS */", hooks)
# The real lifted End methods use these vtable slots and clear pending state.
lifted = (_SL5 / "generated/ut3/functions_0694.c").read_text()
assert "eax + 0x130" in function(lifted, "void sub_015973B0(")
assert "edx + 0x13c" in function(lifted, "void sub_01597550(").lower()
assert "MEM32(esi + 0x70) = 0" in function(lifted, "void sub_015973B0(")
assert "MEM32(esi + 0x70) = 0" in function(lifted, "void sub_01597550(")
math = (ROOT / "android/runtime/instruction_math.h").read_text()
source = source.replace("/* INSTRUCTION_MATH */", "".join(function(math, signature) for signature in
    ("static inline uint64_t lift32_read(", "static inline int64_t lift32_signed(", "static inline uint64_t lift32_imul(")))
source = source.replace("/* LIFTED_PENDING */", "\n".join(function(lifted, f"void sub_{va}(")
    for va in ("01597320", "015973B0", "01597440", "01597550")))
up_impl = (host / "rhi_up.inc").read_text()
if os.environ.get("M18_CASE"):

    span_function=function(up_impl,"static int rhi_up_guest_span(")
    up_impl=up_impl.replace(span_function,span_function.replace('{','{ ++span_checks;',1))
    source=source[:source.index('int main(void)')]+(ROOT/'tests/m18_up_regressions.inc').read_text()

if os.environ.get("FR8_FROZEN"):
    if os.environ.get("FR8_CASE") == "2":
        for sig in ("static int rhi_up_span(", "static int rhi_up_guest_span("):
            up_impl = up_impl.replace(function(up_impl, sig), function(old_up, sig).replace("(uint32_t)bytes};", "(uint32_t)bytes, 0};"))
    if os.environ.get("FR8_CASE") == "5":
        old_hash = function(old_up, "static uint64_t rhi_up_hash(").replace("rhi_up_hash(", "frozen_up_hash(")
        wrapper = """static uint64_t rhi_up_hash(const RhiUPRecord *up, uint32_t available) {
            (void)available;
            const uint8_t *bytes=(const uint8_t *)(up+1);
            return frozen_up_hash(&up->draw, up->stride, bytes,
                up->index_bytes ? bytes+((up->vertex_bytes+15u)&~15u) : NULL, up->index32);
        }
"""
        up_impl = up_impl.replace(function(up_impl, "static uint64_t rhi_up_hash("), old_hash + wrapper)
packer = function(up_impl, "static void rhi_up_pack(")
faultable = packer.rsplit("}", 1)[0] + "    if (corrupt_pack == 1 && span->vertex_bytes) bytes[0] ^= 1;\n    if (corrupt_pack == 2 && up->vertex_bytes) --up->vertex_bytes;\n}\n"
source = source.replace('#include "rhi_up.inc"', up_impl.replace(packer, faultable))
resetter = function(native, "static void rhi_up_reset_state(")
source = source.replace(resetter, resetter.rsplit("}", 1)[0] + "    if (corrupt_reset) d->st.stream_stride[0] = 7;\n}\n")
source = (ROOT / 'tests/rhi_slice_stubs.inc').read_text() + source
source = '#define rhi_slice_draw_failure(...) ((void)0)\n' + source

with tempfile.TemporaryDirectory(prefix="ut3-rhi-up-") as temp:
    path, binary = Path(temp) / "test.c", Path(temp) / "test"
    path.write_text(source)
    flags = ["cc", "-std=gnu11", "-O2", "-g", "-Wall", "-Wextra", "-Werror",
             "-Wno-unused-function", "-Wno-unused-variable", "-I" + str(host)]
    if os.environ.get("RH8_SANITIZE"):
        flags += ["-fsanitize=address,undefined", "-fno-omit-frame-pointer"]
    subprocess.run([*flags, str(path), "-o", str(binary), "-lm"], check=True)
    subprocess.run([str(binary)], check=True, timeout=30)
