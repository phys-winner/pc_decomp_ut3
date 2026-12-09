"""Mode-1 shader tokens. Guest pops and the +4 ref bias come from the lifted callers."""
from pathlib import Path
import os
import re
import subprocess
import sys

ROOT = Path(__file__).resolve().parents[1]
LIVE = Path(os.environ.get("SL4_LIVE", ROOT))
# wip trees redirect generated/ and build/ through the slice-2 sitecustomize.
if not (ROOT / "generated/ut3/functions_0694.c").exists():
    live = Path(os.environ.get("SL2_LIVE", "/mnt/e/static_recompilation/ut3"))
    if not live.exists():
        live = Path(r"E:/static_recompilation/ut3")
    os.environ.setdefault("SL2_PRIVATE", str(ROOT))
    os.environ.setdefault("SL2_LIVE", str(live))
    os.environ.setdefault("PYTHONPATH", str(ROOT / "verify/python"))
    os.execv(sys.executable, [sys.executable, "-B", str(Path(__file__).resolve()), *sys.argv[1:]])

generated_vs = (ROOT / "generated/ut3/functions_0693.c").read_text(encoding="utf-8", errors="replace")
generated_bind = (ROOT / "generated/ut3/functions_0694.c").read_text(encoding="utf-8", errors="replace")


def body(text, name):
    start = text.index(f"void {name}(void)")
    nxt = text.index("\nvoid ", start + 1)
    return text[start:nxt]


def last_ret(fn):
    found = list(re.finditer(r"/\* 0x[0-9A-Fa-f]+: ret(?: (0x[0-9A-Fa-f]+|\d+))? \*/", fn))
    assert found, "lifted ret missing"
    raw = found[-1].group(1)
    return int(raw, 0) if raw else 0


vs = body(generated_vs, "sub_015928F0")
ps = body(generated_vs, "sub_015929C0")
bss = body(generated_vs, "sub_01592A90")
bind = body(generated_bind, "sub_01597E70")
create_ret = last_ret(vs)
assert create_ret == last_ret(ps) and create_ret > 0
bss_ret = last_ret(bss)
bind_ret = last_ret(bind)
assert "lea eax, [ecx + 4]" in vs and "lea eax, [ecx + 4]" in ps
assert "RECOMP_CALL(sub_00C6BBB0)" in bind
assert "add eax, -4" in bind
bias = int(re.search(r"lea eax, \[ecx \+ (0x[0-9A-Fa-f]+|\d+)\]", vs).group(1), 0)
adjust = 4
assert "eax = eax + 0xFFFFFFFCu;" in bind

log_path = ROOT / "build/relay-20261202/qa-SERIAL-gles-ut3.log"
historical = None
if log_path.exists():
    for line in log_path.read_text(encoding="utf-8", errors="replace").splitlines():
        match = re.search(r"SetBoundShaderState (\d+) \((\d+)\)", line)
        if match and int(match.group(1)) != int(match.group(2)):
            historical = int(match.group(1)) - int(match.group(2))
            break
assert historical == 1, historical
print(f"historical non-native BSS per frame {historical}", flush=True)

cases = r"""
    {
        assert(rhi_shader_token_on());
        rhi_context_register(0x300, &device);
        uint32_t saved_slot = MEM32(0x30c);
        MEM32(0x30c) = 0x111;
        unsigned wraps = com_wraps, orig = originals;
        MEM32(code_array) = vs_code;
        prepare(out, code_array, 0, 0, 0);
        uint32_t esp0 = g_esp;
        rhi_shader_vs_entry();
        assert(originals == orig && com_wraps == wraps + 1);
        assert(g_esp == esp0 + 4u + SL4_CREATE_RET && g_eax == out);
        uint32_t vs_ref = MEM32(out);
        RhiShaderResource *vs = rhi_shader_lookup(vs_ref);
        assert(vs && MEM32(vs->guest) == 0 && vs_ref == vs->guest + SL4_REF_BIAS);
        uint32_t vs_index = MEM32(vs->guest + 4);
        assert(vs_index && com_slot_object(vs_index) == vs->payload.object);
        assert(vs->payload.object->refs == 1);
        prepare(vs_ref, 0, 0, 0, 0); rhi_shader_vs_add();
        assert(g_eax == 2 && vs->payload.object->refs == 2 && MEM32(vs->guest + 4) == vs_index);
        prepare(vs_ref, 0, 0, 0, 0); rhi_shader_vs_remove();
        assert(g_eax == 1 && vs->payload.object->refs == 1 && MEM32(vs->guest + 4) == vs_index);
        MEM32(code_array) = ps_code;
        prepare(out, code_array, 0, 0, 0);
        rhi_shader_ps_entry();
        assert(com_wraps == wraps + 2);
        uint32_t ps_ref = MEM32(out);
        RhiShaderResource *pshader = rhi_shader_lookup(ps_ref);
        assert(pshader && MEM32(pshader->guest) == 0 && ps_ref == pshader->guest + SL4_REF_BIAS);
        MEM32(0x30c) = saved_slot;
        prepare(out, input, 0, 0, 0); rhi_shader_decl_entry();
        assert(com_wraps == wraps + 3);
        uint32_t decl_ref = MEM32(out);
        RhiShaderResource *decl = rhi_shader_lookup(decl_ref);
        assert(decl && MEM32(decl->guest) == 0 && decl->payload.object->cls == NULL);
        assert(rhi_shader_decl_known(decl->guest + 4));
        uint32_t raw = void_galloc(20);
        MEM32(raw + 8) = decl->guest; MEM32(raw + 12) = vs->guest; MEM32(raw + 16) = 0;
        orig = originals;
        unsigned lookups = default_lookups, creates = default_creates;
        uint64_t misses = rhi_shader_miss_binds();
        prepare(raw + 8, 0, 0, 0, 0);
        esp0 = g_esp;
        rhi_shader_bind_entry();
        assert(g_esp == esp0 + 4u + SL4_BIND_RET);
        assert(originals == orig);
        assert(default_lookups == lookups + 1 && default_creates == creates + 1);
        assert(rhi_shader_miss_binds() == misses + 1);
        assert(MEM32(0x8004) == 0x500);
        RhiShaderResource *def = rhi_shader_lookup(default_ref);
        assert(def && device.st.ps == (void *)def->payload.shader);
        assert(def->guest + SL4_PS_ADJUST == default_ref && MEM32(def->guest) == 0);
        uint64_t frame = rhi_shader_miss_binds();
        prepare(out, decl_ref, 0, vs_ref, ps_ref);
        esp0 = g_esp;
        rhi_shader_bss_entry();
        assert(g_esp == esp0 + 4u + SL4_BSS_RET);
        uint32_t bss_ref = MEM32(out);
        RhiShaderResource *bss = rhi_shader_lookup(bss_ref);
        assert(bss);
        for (int i = 0; i < 32; ++i) { prepare(bss_ref, 0, 0, 0, 0); rhi_shader_bind_entry(); }
        prepare(raw + 8, 0, 0, 0, 0); rhi_shader_bind_entry();
        assert(rhi_shader_miss_binds() - frame == 1);
        assert(originals == orig);
        printf("miss-route per frame %llu\n", (unsigned long long)(rhi_shader_miss_binds() - frame));
        mode = 0;
        orig = originals; wraps = com_wraps;
        MEM32(code_array) = vs_code;
        prepare(out, code_array, 0, 0, 0);
        rhi_shader_vs_entry();
        assert(originals == orig + 1 && com_wraps == wraps + 1);
        { void_com_object *legacy = void_com_host(MEM32(out) - SL4_REF_BIAS); assert(legacy && MEM32(legacy->guest) != 0); void_com_release(legacy); }
        drain();
        rhi_context_associate(0x300, device.com.guest, 2);
        mode = 2;
        uint64_t m = mismatches();
        orig = originals;
        fault = 6;
        prepare(raw + 8, 0, 0, 0, 0);
        rhi_shader_bind_entry();
        assert(originals == orig + 1 && mismatches() == m + 1);
        fault = 0;
        m = mismatches(); orig = originals;
        prepare(raw + 8, 0, 0, 0, 0);
        rhi_shader_bind_entry();
        assert(originals == orig + 1 && mismatches() == m);
        mode = 1; fault = 0;
        clear_state();
        rhi_shader_forget_device(&device);
        if (bss) rhi_shader_ref(bss, -1);
        rhi_shader_ref(vs, -1);
        rhi_shader_ref(pshader, -1);
        rhi_shader_ref(decl, -1);
        if (default_ref) {
            RhiShaderResource *held = rhi_shader_lookup(default_ref);
            if (held) rhi_shader_ref(held, -1);
            default_ref = 0;
        }
        drain();
        /* mode-0 VS create and the mode-2 mismatch stand-in are the only new wraps. */
        assert(com_wraps == wraps + 2);
    }
"""
os.environ["SL4_CASES"] = cases
os.environ["SL4_CFLAGS"] = (
    f"-DSL4_CREATE_RET={create_ret} -DSL4_BSS_RET={bss_ret} -DSL4_BIND_RET={bind_ret} "
    f"-DSL4_REF_BIAS={bias} -DSL4_PS_ADJUST={adjust}"
)
os.environ["SL4_SKIP_ABSENT"] = "1"
env = os.environ.copy()
result = subprocess.run([sys.executable, "-B", str(ROOT / "tests/test_rhi_shader.py")], cwd=ROOT, env=env)
if result.returncode != 0:
    raise SystemExit(result.returncode)
print("PASS SL4 shader tokens, zero COM wraps, missing PS skips 01597E70, mode 0/2, mode 2 mismatch")
