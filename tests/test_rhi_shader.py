"""Exercise production shader storage, ABI hooks, archives and reflection on a host."""
from pathlib import Path
import os
import re
import struct
import subprocess
import sys
import tempfile

ROOT = Path(__file__).resolve().parents[1]
def _sl5_root():
    for cand in Path(__file__).resolve().parents:
        if (cand / 'generated/ut3/functions_0692.c').is_file():
            return cand
    raise SystemExit('generated tree not found')
_SL5 = _sl5_root()
sys.path.insert(0, str(ROOT / "tools"))
from build_android import MOJO_SOURCES

host = Path(os.environ.get("RH11_HOST", ROOT / "android/host"))
shader = (host / "d3d9_shader.c").read_text()
internal = (host / "d3d9_internal.h").read_text()
types = internal[internal.index("typedef struct d3d_vertex_element {"):internal.index("typedef struct d3d_query {")]
producer = shader[shader.index("/* Operand counts"):shader.index("/* ------------------------------------------------------------- programs */")]
program = (host / "rhi_vk_program.inc").read_text()
vk = program[program.index("typedef struct {\n    shader_spv_module"):program.index("static const d3d_vertex_element *vk_find_element(")]
fixture = (ROOT / "tests/test_rhi_shader.c").read_text().replace("/* TYPES */", types)
fixture = fixture.replace("/* PRODUCER */", producer).replace("/* VK_LOADER */", vk)
com = (host / "com.c").read_text().replace('#include "com.h"', '')
for signature in ('void *void_com_host(uint32_t guest)', 'uint32_t void_com_addref(void_com_object *object)', 'uint32_t void_com_release(void_com_object *object)'):
    at = com.index('{', com.index(signature))
    com = com[:at+1] + ' ++com_calls; ' + com[at+1:]
wrap_sig = 'uint32_t void_com_wrap(void_com_object *object, void_com_class *cls, uint32_t extra_guest)'
wrap_at = com.index('{', com.index(wrap_sig))
com = com[:wrap_at+1] + ' ++com_wraps; if (cls && !strncmp(cls->name, "IDirect3D", 9)) ++d3d_objects; ' + com[wrap_at+1:]
com += '''
static void *com_slot_object(uint32_t index)
{
    return index && index < MAX_OBJECTS ? objects[index] : NULL;
}
'''
header = (host / "com.h").read_text()
support = header[header.index('#define THIS_'):header.index('/* An unimplemented slot')]
# Only the real GUID/error constants needed by the extracted COM methods.
support += '\n'.join(line for line in internal.splitlines() if line.startswith('static const uint8_t IID_') or line.startswith('#define D3D_OK') or line.startswith('#define D3DERR_INVALIDCALL') or line.startswith('#define E_NOINTERFACE_'))
support += '\nstatic uint32_t g_cur_func;\nstatic void void_lift_trap(uint32_t va, const char *why) { (void)va; (void)why; abort(); }\n'
support += 'static void_fn thunks[256]; static unsigned thunk_count;\nstatic uint32_t void_thunk(void_fn fn, const char *name) { free((void *)name); thunks[++thunk_count]=fn; return 0x1000+4*thunk_count; }\n'
fixture = fixture.replace('/* COM_SUPPORT */', support).replace('/* COM_SOURCE */', com)
fixture = fixture.replace('/* INIT_SHADER */', 'rhi_shader_init(&mode,invalidate' + (',rhi_set_bound_shader_state' if 'void (*legacy_bind)(void)' in shader else '') + ');')
# Reuse the actual port7 binder and actual D3D getter/ref/setter consumers.
from rh11_fixture import integration_fixture, function
fixture = integration_fixture(fixture, host)
# Corrupt only the actual loaded SPIR-V arm immediately before first-link QA.
fixture = fixture.replace('out->from_archive = 1;', 'out->from_archive = 1; fr11_vk_fault(&out->module);')
fixture = fixture.replace('typedef struct vk_program vk_program;', 'typedef struct vk_program vk_program;\nstatic void fr11_vk_fault(shader_spv_module *m);')
fixture = fixture.replace('/* FR11_CASES */', (ROOT / 'tests/test_rhi_fr11.inc').read_text())
fixture = fixture.replace('/* SL4_CASES */', os.environ.get('SL4_CASES', ''))
# Decode every usage from the original PE jump table and lifted target stores.
pe = (_SL5 / 'generated/input/UT3.exe').read_bytes()
nt = struct.unpack_from('<I', pe, 0x3c)[0]
sections, optional = struct.unpack_from('<H', pe, nt+6)[0], struct.unpack_from('<H', pe, nt+20)[0]
base = struct.unpack_from('<I', pe, nt+24+28)[0]
for i in range(sections):
    at = nt+24+optional+40*i
    virtual_size, rva, raw_size, raw = struct.unpack_from('<IIII', pe, at+8)
    if rva <= 0x01592388-base < rva+max(raw_size,virtual_size):
        targets = struct.unpack_from('<8I', pe, raw+0x01592388-base-rva)
        break
else:
    raise AssertionError('original UE usage table missing')
lifted = (_SL5 / 'generated/ut3/functions_0693.c').read_text()
usages = [int(re.search(r'L_' + f'{va:08X}' + r':\s+MEM8\(esp \+ 0x16\) = \(uint8_t\)\((0x[0-9A-Fa-f]+u|[0-9]+)\)', lifted).group(1).rstrip('u'), 0) for va in targets]
assert usages == [0,5,1,2,3,6,7,10], usages
fixture = fixture.replace('/* UE_USAGES */', ','.join(map(str, usages)))


def fnv(data):
    value = 1469598103934665603
    for byte in data:
        value = ((value ^ byte) * 1099511628211) & ((1 << 64) - 1)
    return value


# Retained compiler outputs contain stock bytecode as well as mod bytecode.
# Select by the real archive index, never synthesize/rekey a stock cache hit.
archive = (_SL5 / "build/shader-library/stock-shaders.utsl").read_bytes()
count = struct.unpack_from("<I", archive, 8)[0]
keys = {(h, size) for h, size, variant, *_ in struct.iter_unpack("<QIIII", archive[16:16 + 24 * count]) if not variant}
samples = {}
for path in sorted((_SL5 / "generated/mod-shaders/compiled").glob("*.bin")):
    data = path.read_bytes()
    if data[:4] not in (b"\0\3\xfe\xff", b"\0\3\xff\xff"):
        continue
    if (fnv(data), len(data)) in keys:
        samples.setdefault("ps" if data[2] == 255 else "vs", data)
    if len(samples) == 2:
        break
assert len(samples) == 2, "Retained stock VS/PS bytecode required"

if os.environ.get('HOOKS2_FIXTURE'):
    from hooks2_fixture import extend_fixture
    fixture = extend_fixture(fixture, host)
    fixture += function((host / 'd3d9_resource.c').read_text(), 'static void stateblock_destroy(')
else:
    fixture = fixture.replace(
        'typedef struct d3d_state { void *decl, *vs, *ps; uint32_t fvf, stream_freq[16]; } d3d_state;',
        'typedef struct d3d_state { void *textures[20]; void *streams[16]; void *indices; void *decl, *vs, *ps; uint32_t fvf, stream_freq[16]; } d3d_state;')
    fixture += r'''
static void rhi_trace_event(const char *kind, const char *family, const char *name, uint64_t amount)
{ (void)kind; (void)family; (void)name; (void)amount; }
#define RHI_TRACE_EVENT(kind, family, name, amount) do { \
    if (__builtin_expect(rhi_trace_enabled, 0)) rhi_trace_event(kind, family, name, amount); \
} while (0)
'''
    fixture += function((host / 'd3d9_device.c').read_text(), 'void d3d_state_release(')
    fixture += function((host / 'd3d9_resource.c').read_text(), 'static void stateblock_destroy(')

if os.environ.get('SL7_GENERATED_DECL_CALLER'):
    generated = (_SL5 / 'generated/ut3/functions_0694.c').read_text(encoding='utf-8')
    start = generated.index('void sub_01597E70(void) {')
    end = generated.index('\nvoid ', start + 10)
    caller = generated[start:end].replace('sub_01597E70', 'sub_01597E70_generated', 1)
    assert '0x15C' in caller and '0x170' in caller and '0x1AC' in caller
    generated_create = (_SL5 / 'generated/ut3/functions_0693.c').read_text(encoding='utf-8')
    create_caller = function(generated_create, 'void sub_01592510(void) {')
    create_caller = create_caller.replace('sub_01592510', 'sub_01592510_generated', 1)
    create_caller = create_caller.replace('RECOMP_ENTER(0x01592510u);', 'RECOMP_ENTER(0x01592510u); uint32_t sl7_entry_esp=esp;')
    create_icall = create_caller.index('    RECOMP_ICALL(eax);')
    create_caller = create_caller[:create_icall] + '    RECOMP_ICALL(eax);\nL_015925DD:\n    esp=sl7_entry_esp+8; RECOMP_REGS_OUT(); return;\n}\n'
    device_source = (host / 'd3d9_device.c').read_text()
    create_api = function(device_source, 'COM_METHOD(dev, CreateVertexDeclaration,')
    fixture = fixture.replace('int main(int argc, char **argv)', 'static unsigned sl7_generated_create_calls; static uint32_t sl7_create_elements, sl7_create_out;\nint main(int argc, char **argv)', 1)
    fixture += '''\nuint32_t d3d_decl_create(d3d_device *d, uint32_t elements, uint32_t fvf)\n{ assert(d == &device); assert(fvf == 0); ++sl7_generated_create_calls; sl7_create_elements=elements; return 0x770004; }\n'''
    fixture += create_api
    fixture = fixture.replace('int main(int argc, char **argv)', 'void sub_01597E70_generated(void);\nvoid sub_01592510_generated(void);\nstatic void sub_01592600_generated(void);\nstatic void dev_CreateVertexDeclaration(void);\nstatic void dev_SetFVF(void);\nint main(int argc, char **argv)', 1)
    fixture += '''\n#define FK_NONE 0\n#define FK_CMP 1\n#define FK_TEST 2\n#define FK_ADD 3\n#define CMP_B(a,b) ((uint32_t)(a) < (uint32_t)(b))\n#define CMP_NE(a,b) ((uint32_t)(a) != (uint32_t)(b))\n#define CMP_EQ(a,b) ((uint32_t)(a) == (uint32_t)(b))\n#define TEST_Z(a,b) (!((a) & (b)))\n#define FS_BASE 0x1000u\n#define PUSH32(sp,v) do { (sp)-=4; MEM32(sp)=(v); } while (0)\n#define POP32_VAL(sp) ({ uint32_t value=MEM32(sp); (sp)+=4; value; })\n#define RECOMP_REGS_LOCALS uint32_t esp=g_esp,eax=g_eax,ecx=g_ecx,edx=g_edx,ebx=0,esi=0,edi=0,ebp=0;\n#define RECOMP_REGS_OUT() do { g_esp=esp;g_eax=eax;g_ecx=ecx;g_edx=edx; } while (0)\n#define RECOMP_ENTER(va) ((void)(va))\n#define RECOMP_FLAGS_IN() ((void)0)\n#define RECOMP_FLAGS_OUT() ((void)0)\nstatic void generated_icall(uint32_t target);\n#define RECOMP_ICALL(target) do { g_esp=esp-4;MEM32(g_esp)=0;g_ecx=ecx;generated_icall(target);esp=g_esp;eax=g_eax;ecx=g_ecx; } while (0)\n#define RECOMP_CALL(fn) do { (void)0; eax=0; } while (0)\n''' + caller + '\n' + create_caller + '''\nstatic void generated_icall(uint32_t target)\n{\n    const uint32_t device_guest=0x200, vtable=0x3000;\n    if (target == 0x7204 || target == 0x7208) {\n        uint32_t guest = MEM32(g_esp + 4);\n        void *obj = void_com_host(guest);\n        if (obj) rhi_shader_payload_ref(obj, target == 0x7204 ? 1 : -1);\n        g_eax = obj ? (uint32_t)((void_com_object *)obj)->refs : 0;\n        g_esp += 8;\n        return;\n    }\n    if (target == 0x71A8 || !target) { g_esp += 8; return; }\n    if (target == MEM32(vtable+0x158)) {\n        assert(MEM32(g_esp+4)==0x3100);\n        sl7_create_out=MEM32(g_esp+12);\n        dev_CreateVertexDeclaration();\n        if (mode == 1 && sl7_create_out && MEM32(sl7_create_out)) {\n            uint32_t guest = MEM32(sl7_create_out);\n            MEM32(0x3204) = 0x7204; MEM32(0x3208) = 0x7208; MEM32(guest) = 0x3200;\n        }\n        return;\n    }\n    assert(MEM32(g_esp+4)==device_guest); if (target == MEM32(vtable+0x15c)) dev_SetVertexDeclaration();\n    else if (target == MEM32(vtable+0x170)) dev_SetVertexShader();\n    else { assert(target == MEM32(vtable+0x1ac)); dev_SetPixelShader(); }\n}\n#undef RECOMP_ICALL\n#undef RECOMP_REGS_LOCALS\n#undef RECOMP_REGS_OUT\n#undef RECOMP_ENTER\n#undef RECOMP_FLAGS_IN\n#undef RECOMP_FLAGS_OUT\n#undef RECOMP_CALL\n#undef PUSH32\n#undef POP32_VAL\n#undef CMP_B\n#undef CMP_NE\n#undef CMP_EQ\n#undef TEST_Z\n#undef FS_BASE\n#undef FK_NONE\n#undef FK_CMP\n#undef FK_TEST\n#undef FK_ADD\n'''

    fixture = fixture.replace('int rec_decl, rec_vs, rec_ps;', 'int rec_decl, rec_vs, rec_ps, rec_fvf;', 1)
    fvf_at = device_source.index('static struct { uint32_t fvf; uint32_t guest; } fvf_decls[64];')
    fvf_fn = device_source.index('static void *fvf_declaration(')
    full_inner = function(generated_create, 'void sub_01592510(void) {')
    full_inner = full_inner.replace('void sub_01592510(void)', 'static void sub_01592510_full(void)', 1)
    full_outer = function(generated_create, 'void sub_01592600(void) {')
    full_outer = full_outer.replace('void sub_01592600(void)', 'static void sub_01592600_generated(void)', 1)
    full_outer = full_outer.replace('RECOMP_CALL(sub_01592510)', 'RECOMP_CALL(sub_01592510_full)', 1)
    assert 'RECOMP_CALL(sub_01592440)' in full_inner and '0x1A8' in full_outer and 'sub_01592510_full' in full_outer
    fixture += '\n#define BOUND_UNKNOWN UINT32_MAX\n' + device_source[fvf_at:fvf_fn] + function(device_source, 'static void *fvf_declaration(') + function(device_source, 'COM_METHOD(dev, SetFVF,')
    fixture += r'''
#define LO8(r) ((uint8_t)((r) & 0xFF))
#define FK_NONE 0
#define FK_CMP 1
#define FK_TEST 2
#define FK_ADD 3
#define CMP_B(a,b) ((uint32_t)(a) < (uint32_t)(b))
#define CMP_NE(a,b) ((uint32_t)(a) != (uint32_t)(b))
#define CMP_EQ(a,b) ((uint32_t)(a) == (uint32_t)(b))
#define TEST_Z(a,b) (!((a) & (b)))
#define FS_BASE 0x7000u
#define PUSH32(sp,v) do { (sp)-=4; MEM32(sp)=(v); } while (0)
#define POP32_VAL(sp) ({ uint32_t value=MEM32(sp); (sp)+=4; value; })
#define RECOMP_REGS_LOCALS uint32_t esp=g_esp,eax=g_eax,ecx=g_ecx,edx=g_edx,ebx=0,esi=0,edi=0,ebp=0;
#define RECOMP_REGS_OUT() do { g_esp=esp;g_eax=eax;g_ecx=ecx;g_edx=edx; } while (0)
#define RECOMP_ENTER(va) ((void)(va))
#define RECOMP_FLAGS_IN() ((void)0)
#define RECOMP_FLAGS_OUT() ((void)0)
static void generated_icall(uint32_t target);
#define RECOMP_ICALL(target) do { g_esp=esp-4;MEM32(g_esp)=0;g_ecx=ecx;generated_icall(target);esp=g_esp;eax=g_eax;ecx=g_ecx; } while (0)
#define RECOMP_CALL(fn) do { PUSH32(esp, 0); RECOMP_REGS_OUT(); fn(); esp=g_esp; eax=g_eax; ecx=g_ecx; edx=g_edx; } while (0)
static void sub_01591E90(void) { g_eax = 0; g_esp += 8; }
static void sub_0158E340(void) { g_eax = 0; g_esp += 4; }
static void sub_01592440(void)
{
    uint32_t slot = MEM32(g_esp + 8);
    uint32_t guest = slot ? MEM32(slot) : 0;
    void *obj = guest ? void_com_host(guest) : NULL;
    if (obj) rhi_shader_payload_ref(obj, 1);
    g_eax = slot;
    g_esp += 12;
}
static void sub_01592190(void)
{
    static const int types[12] = {-1,0,1,2,3,5,5,8,4,6,9,15}, usages[8] = {0,5,1,2,3,6,7,10};
    uint32_t decl = MEM32(g_esp + 4), dst = g_ecx, count = MEM32(decl + 256), n = 0;
    if (count > 16) count = 0;
    for (unsigned stream = 0; stream < 16; ++stream)
        for (unsigned offset = 0; offset < 256; ++offset)
            for (unsigned i = 0; i < count; ++i) {
                uint32_t p = decl + i * 16u;
                if (MEM8(p) != stream || MEM8(p + 1) != offset) continue;
                uint32_t e = dst + n * 8u;
                MEM16(e) = (uint16_t)stream; MEM16(e + 2) = (uint16_t)offset;
                MEM8(e + 4) = (uint8_t)types[MEM8(p + 2)]; MEM8(e + 5) = 0;
                MEM8(e + 6) = (uint8_t)usages[MEM8(p + 3)]; MEM8(e + 7) = MEM8(p + 4);
                ++n;
            }
    MEM16(dst + n * 8u) = 0xFF; MEM8(dst + n * 8u + 4) = 17;
    g_eax = dst;
    g_esp += 8;
}
''' + full_inner + full_outer + r'''
#undef RECOMP_ICALL
#undef RECOMP_CALL
#undef RECOMP_REGS_LOCALS
#undef RECOMP_REGS_OUT
#undef RECOMP_ENTER
#undef RECOMP_FLAGS_IN
#undef RECOMP_FLAGS_OUT
#undef PUSH32
#undef POP32_VAL
#undef LO8
#undef CMP_B
#undef CMP_NE
#undef CMP_EQ
#undef TEST_Z
#undef FS_BASE
#undef FK_NONE
#undef FK_CMP
#undef FK_TEST
#undef FK_ADD
'''

if os.environ.get("SLX4_BOOT_RESOURCE"):
    from test_rhi_boot_resource import extend_fixture
    fixture = extend_fixture(fixture, host, _SL5)

fixture = (ROOT / "tests/rhi_slice_stubs.inc").read_text() + fixture
with tempfile.TemporaryDirectory(prefix="ut3-rhi-shader-") as temp:
    folder = Path(temp)
    for stage, data in samples.items():
        (folder / (stage + ".bin")).write_bytes(data)
    source, binary = folder / "test.c", folder / "test"
    source.write_text(fixture)
    mojo = _SL5 / "reference/mojoshader"
    flags = ["cc", "-std=gnu11", "-O1", "-g", "-Wall", "-Wextra", "-Werror",
             "-Wno-unused-function", "-Wno-unused-variable", "-Wno-unused-label", "-Wno-unused-but-set-variable", "-Wno-missing-field-initializers",
             "-ffunction-sections", "-fdata-sections", "-DMOJOSHADER_FLIP_RENDERTARGET",
             "-DMOJOSHADER_DEPTH_CLIPPING", "-DMOJOSHADER_VK_ALPHA_TEST", "-DSUPPORT_PROFILE_SPIRV=1",
             *("-DSUPPORT_PROFILE_" + name + "=0" for name in ("HLSL", "ARB1", "ARB1_NV", "METAL", "GLSPIRV", "GLSL120")),
             "-I" + str(host), "-I" + str(mojo), "-I" + str(_SL5 / "android/runtime"), "-pthread"]
    if sanitize := os.environ.get("RH11_SANITIZE"):
        flags += ["-fsanitize=" + ("address,undefined" if sanitize == "1" else sanitize),
                  "-fno-omit-frame-pointer", "-DTEST_GUEST_BASE=0x300000000000ull"]
    if extra := os.environ.get("SL4_CFLAGS"):
        flags += extra.split()
    if os.environ.get("HOOKS2_FIXTURE"):
        flags.append("-DRHI_SHADER_HOOKS2")
    # Keep external dependency warnings independent of strict production code.
    objects = []
    for number, name in enumerate(MOJO_SOURCES):
        obj = folder / (str(number) + ".o")
        subprocess.run([*flags, "-w", "-c", str(mojo / name), "-o", str(obj)], check=True)
        objects.append(str(obj))
    subprocess.run([*flags, str(source), str(host / "rhi_context.c"), *objects,
                    "-Wl,--wrap=rhi_context_lookup", "-Wl,--gc-sections", "-lz", "-lGLESv2", "-lm", "-o", str(binary)], check=True)
    library = _SL5 / "build/shader-library"
    token_path = library / "rhi-shader-token"
    if token_path.exists():
        token_path.unlink()

    def run_binary(finding):
        result = subprocess.run([str(binary), str(library), str(folder), *([str(finding)] if finding else [])], capture_output=True, text=True, timeout=120)
        expected_fail = bool(os.environ.get("FR11_EXPECT_FAILURE"))
        assert (result.returncode != 0) == expected_fail, (finding, result.returncode, result.stdout, result.stderr)
        if expected_fail:
            assertions = {1:'usage==expected[u]', 2:'guest==r->guest', 3:'mismatches()==before+1', 4:'originals==original_before', 5:'after[RHI_SHADER_ARCHIVE_HITS]'}
            assert assertions[finding] in result.stderr, (finding, result.stderr)
            print(result.stderr.strip(), flush=True)
        else:
            print(f"FR11 {finding}: fixed passes" if finding else result.stdout, flush=True)
        return result

    findings = range(1, 6) if os.environ.get("FR11_REGRESSIONS") else [None]
    if not os.environ.get("SL4_SKIP_ABSENT"):
        for finding in findings:
            run_binary(finding)
    # hooks2 and the FR11 regression driver must stay on the absent-switch path.
    if not os.environ.get("FR11_REGRESSIONS") and not os.environ.get("HOOKS2_FIXTURE"):
        token_path.write_text("1")
        try:
            for finding in findings:
                run_binary(finding)
        finally:
            if token_path.exists():
                token_path.unlink()
print("PASS RH11 native/legacy declaration, VS/PS, stock GLSL/SPIR-V, mod miss, BSS ownership/default PS, compare faults")
