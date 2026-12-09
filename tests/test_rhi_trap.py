"""Row-20 rhi-trap census: fast path, COM counters, strict fatal.

The guest ABI (push count, vtable slot, caller VA) comes from generated/ut3/functions_0692.c.
The resolver, COM wrap, fallback macro and route log are the wip production text, compiled as
x86 slices because the ARM64 runtime header refuses a host cc and qemu-user is not installed.
"""
from pathlib import Path
import json
import os
import re
import subprocess
import tempfile

ROOT = Path(__file__).resolve().parents[1]
HOST = ROOT / "android/host"


def repo_root():
    # os.path avoids the RH16 Path shim, which redirects build/ and generated/.
    for candidate in [ROOT, *ROOT.parents]:
        marker = os.path.join(str(candidate), "build", "android", "libut3.json")
        host = os.path.join(str(candidate), "android", "host")
        if os.path.isfile(marker) and os.path.isdir(host):
            return Path(str(candidate))
    raise SystemExit("repo root not found")


LIVE = repo_root()
LIVE_HOST = LIVE / "android" / "host"
CALLER = LIVE / "generated/ut3/functions_0692.c"


def extract_fn(text, signature):
    start = 0
    while True:
        start = text.index(signature, start)
        after = text[start + len(signature):].lstrip()
        if after.startswith("{"):
            break
        start += len(signature)
    brace = start + len(signature) + text[start + len(signature):].index("{")
    depth = 0
    for i in range(brace, len(text)):
        if text[i] == "{":
            depth += 1
        elif text[i] == "}":
            depth -= 1
            if depth == 0:
                return text[start:i + 1]
    raise AssertionError(signature)


def caller_abi():
    text = CALLER.read_text(encoding="utf-8").replace("\r\n", "\n")
    start = text.index("void sub_0158BC90(void)")
    nxt = text.index("\nvoid ", start + 1)
    fn = text[start:nxt]
    create = fn[fn.index("L_0158C5A4:"):fn.index("0x0158C5CB")]
    pushes = create.count("PUSH32(")
    if pushes != 7:
        raise SystemExit(f"CreateDevice PUSH32 count {pushes}")
    if "MEM32(eax + 0x40)" not in create or "RECOMP_ICALL(edx)" not in fn[fn.index("0x0158C5C9"):fn.index("0x0158C5CD") + 40]:
        raise SystemExit("CreateDevice vtable slot or ICALL missing")
    one = fn[fn.index("L_0158C59C:"):fn.index("0x0158C5A2")]
    if one.count("PUSH32(") != 1 or "RECOMP_ICALL(edx)" not in fn[fn.index("0x0158C5A1"):fn.index("0x0158C5A4") + 30]:
        raise SystemExit("one-arg ICALL shape missing")
    return pushes, 0x40 // 4


def source_checks():
    live = (LIVE_HOST / "core.c").read_text(encoding="utf-8").replace("\r\n", "\n")
    wip = (HOST / "core.c").read_text(encoding="utf-8").replace("\r\n", "\n")
    sig = "recomp_func_t void_resolve(uint32_t va)\n"
    if extract_fn(live, sig) != extract_fn(wip, sig):
        raise SystemExit("void_resolve body changed")
    if "if (__builtin_expect(count_thunks == 0, 1))" not in extract_fn(wip, sig):
        raise SystemExit("fast-path predicate missing")
    trace = (HOST / "rhi_trace.inc").read_text(encoding="utf-8").replace("\r\n", "\n")
    tick = trace[trace.index("void rhi_trace_tick"):trace.index("static void rhi_trace_rhi_request")]
    if "rhi_route_log(0)" not in tick or "10000000000ull" not in tick:
        raise SystemExit("interval tick does not call rhi_route_log")
    finish_at = trace.index("void rhi_trace_finish(void) {")
    finish = trace[finish_at:finish_at + 160]
    if "rhi_route_log(1)" not in finish:
        raise SystemExit("teardown does not call rhi_route_log")
    if "[rhi-route] gles-direct=" not in trace or "[rhi-route] device_calls=" not in trace:
        raise SystemExit("route lines missing")
    native = (HOST / "rhi_native.inc").read_text(encoding="utf-8").replace("\r\n", "\n")
    if native.count("RHI_TRACE_FALLBACK") < 2:
        raise SystemExit("fallback macro missing")
    macro = native[native.index("#define RHI_TRACE_FALLBACK"):native.index("#define RHI_STATE_FALLBACK")]
    if "__builtin_expect(rhi_route_trap, 0)" not in macro or "&rhi_route_trap" in macro or "weak" in macro:
        raise SystemExit("fallback macro still probes a weak address")
    if "rhi_route_legacy_fallbacks" not in macro:
        raise SystemExit("fallback macro does not count legacy")
    thread = (HOST / "d3d9_thread.c").read_text(encoding="utf-8").replace("\r\n", "\n")
    queued = extract_fn(thread, "void d3d_rt_frame_queued(void)\n")
    if queued.count("rhi_frame_route_check") != 1 or "rhi_route_on_frame()" not in queued:
        raise SystemExit("frame gate is not one cached flag")
    if "fopen" in queued or "rhi_route_read_switches" in queued or "rhi_token_lookup" in queued:
        raise SystemExit("frame queue grew per-frame switch work")


def windows_path(path):
    text = str(path)
    if text.startswith("/mnt/") and len(text) > 6 and text[5].isalpha() and text[6] == "/":
        return text[5].upper() + ":" + text[6:].replace("/", "\\")
    return text


def ndk_proof(work):
    ndk = os.environ.get("ANDROID_NDK_HOME")
    if not ndk:
        local = os.environ.get("LOCALAPPDATA", "")
        ndk = str(Path(local) / "Android/Sdk/ndk/27.2.12479018") if local else ""
    clang = Path(ndk) / "toolchains/llvm/prebuilt/windows-x86_64/bin/clang.exe"
    if not clang.is_file():
        clang = Path("/mnt/c/Users/Xilonen/AppData/Local/Android/Sdk/ndk/27.2.12479018/toolchains/llvm/prebuilt/windows-x86_64/bin/clang.exe")
    objdump = clang.with_name("llvm-objdump.exe")
    if not clang.is_file() or not objdump.is_file():
        raise SystemExit(f"NDK clang missing: {clang}")
    receipt = json.loads((LIVE / "build/android/libut3.json").read_text(encoding="utf-8"))
    flags = []
    for flag in receipt["cflags"]:
        if flag.startswith("-I"):
            rel = flag[2:].replace("\\", "/")
            name = rel.split("/")[-1]
            if name == "generated" or rel.endswith("/generated"):
                flag = "-I" + str(LIVE / "generated")
            elif name == "host" and "android" in rel:
                flag = "-I" + str(HOST)
            elif rel.startswith("android/") or "/android/" in rel:
                tail = rel.split("android/", 1)[1]
                flag = "-I" + str(LIVE / "android" / tail)
            else:
                flag = "-I" + str(LIVE / rel)
        flags.append(flag)
    flags += ["-std=gnu11", "-Wall", "-Wextra", "-Werror", "-Wno-unused-function",
              "-Wno-unused-variable", "-Wno-missing-field-initializers",
              "-I" + str(LIVE / "android/launcher/native")]
    ndk_out = ROOT / "verify" / "trap-ndk"
    ndk_out.mkdir(parents=True, exist_ok=True)

    def compile_unit(src, out, host_is_wip):
        args = [str(clang)]
        for flag in flags:
            if flag.startswith("-I"):
                include = flag[2:]
                if include == str(HOST) and not host_is_wip:
                    include = str(LIVE_HOST)
                args.append("-I" + windows_path(include))
            else:
                args.append(flag)
        args += ["-c", windows_path(src), "-o", windows_path(out)]
        run = subprocess.run(args, capture_output=True, text=True)
        if run.returncode:
            raise SystemExit(run.stderr)
    compile_unit(HOST / "core.c", ndk_out / "wip-core.o", True)
    compile_unit(HOST / "com.c", ndk_out / "wip-com.o", True)
    compile_unit(HOST / "d3d9_device.c", ndk_out / "wip-device.o", True)
    compile_unit(LIVE_HOST / "core.c", ndk_out / "live-core.o", False)

    def insns(obj):
        run = subprocess.run([str(objdump), "-d", "--disassemble-symbols=void_resolve", windows_path(obj)],
                             capture_output=True, text=True)
        if run.returncode or "void_resolve" not in run.stdout:
            raise SystemExit(run.stderr or run.stdout)
        rows = []
        for line in run.stdout.splitlines():
            line = line.strip()
            if ":" not in line or line.endswith(":"):
                continue
            left, body = line.split(":", 1)
            body = body.strip()
            parts = body.split()
            if not re.fullmatch(r"[0-9a-fA-F]+", left) or not parts or not re.fullmatch(r"[0-9a-fA-F]{8}", parts[0]):
                continue
            encoding = parts.pop(0)
            text = encoding + " " + " ".join(parts)
            text = re.sub(r"0x[0-9a-fA-F]+", "ADDR", text)
            text = re.sub(r"<[^>]*>", "<SYM>", text)
            if text:
                rows.append(text)
        if len(rows) < 4:
            raise SystemExit("void_resolve disassembly is empty")
        return rows

    wip_asm = insns(ndk_out / "wip-core.o")
    live_asm = insns(ndk_out / "live-core.o")
    if wip_asm != live_asm:
        raise SystemExit("void_resolve assembly differs:\nLIVE\n" + "\n".join(live_asm) + "\nWIP\n" + "\n".join(wip_asm))
    ops = [row.split(" ", 1)[1] for row in wip_asm]
    branches = [row for row in ops if row.startswith(("cbnz ", "cbz ", "cmp ", "b.ne "))]
    if [row for row in ops if row.startswith("cbnz ")] != ["cbnz w8, ADDR <SYM>"]:
        raise SystemExit("fast path is not one count_thunks cbnz: " + " | ".join(branches))
    (work / "void_resolve.s").write_text("\n".join(wip_asm) + "\n", encoding="utf-8")
    return "\n".join(wip_asm), branches


PRELUDE = r"""
#include <stdint.h>
#include <stddef.h>
typedef void (*void_fn)(void);
typedef void (*recomp_func_t)(void);
typedef struct recomp_icache { uint32_t key; uint32_t fills; recomp_func_t fn; } recomp_icache_t;
typedef struct { uint32_t address; recomp_func_t func; } recomp_dispatch_entry_t;
#define GUEST_THUNK_BASE 0x7FF00000u
#define GUEST_THUNK_LIMIT 0x7FFD0000u
#define RECOMP_RETADDR 0xDEAD0000u
#define RECOMP_ICACHE_FILLS 64u
extern uint8_t *trap_guest;
#define MEM8(addr) (*(uint8_t *)(trap_guest + (uint32_t)(addr)))
#define MEM16(addr) (*(uint16_t *)(trap_guest + (uint32_t)(addr)))
#define MEM32(addr) (*(uint32_t *)(trap_guest + (uint32_t)(addr)))
#define GPTR(addr) ((void *)(trap_guest + (uint32_t)(addr)))
#define PUSH32(sp, val) do { uint32_t _pv = (uint32_t)(val); (sp) -= 4; MEM32(sp) = _pv; } while (0)
extern uint32_t g_eax, g_ecx, g_esp, g_cur_func;
void void_log(const char *fmt, ...);
void void_log_flush(void);
_Noreturn void void_fatal(const char *fmt, ...);
void void_lift_trap(uint32_t address, const char *instruction);
const char *void_data_dir(void);
void void_module_prepare_call(uint32_t va);
int void_vm_readable(uint32_t address, uint32_t size);
uint32_t void_galloc(uint32_t size);
void void_gfree(uint32_t va);
extern int void_guest_hot_icache;
void void_guest_hot_switch_init(void);
void void_dispatch_add(uint32_t va, void_fn fn);
recomp_func_t void_resolve(uint32_t va);
uint32_t void_thunk(void_fn fn, const char *name);
uint64_t rhi_route_device_calls_load(void);
uint64_t rhi_route_resource_calls_load(void);
uint64_t rhi_route_legacy_fallbacks_load(void);
uint64_t rhi_route_d3d_objects(void);
uint64_t rhi_route_d3d_live(void);
uint64_t rhi_route_slow_entries(void);
void rhi_route_log(int teardown);
typedef struct void_com_class {
    const char *name; int count; const void_fn *methods; uint32_t vtable;
} void_com_class;
typedef struct void_com_object {
    void_com_class *cls; uint32_t guest; int refs; void (*destroy)(struct void_com_object *);
} void_com_object;
"""

DRIVER = r"""
#define _GNU_SOURCE
#include "trap_prelude.h"
#include "rhi_context.h"
#include <stdarg.h>
#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <unistd.h>

uint8_t *trap_guest;
uint32_t g_eax, g_ecx, g_esp, g_cur_func;
int void_guest_hot_icache;
int rhi_trace_enabled;
int rhi_mode = 2;
static void rhi_note_native_fallback(const char *reason) { (void)reason; }
static uint32_t guest_bump = 0x10000u;
int stub_pops;

void void_log(const char *fmt, ...) {
    va_list ap; va_start(ap, fmt); vfprintf(stderr, fmt, ap); va_end(ap); fputc('\n', stderr);
}
void void_log_flush(void) {}
_Noreturn void void_fatal(const char *fmt, ...) {
    va_list ap; char message[1024];
    va_start(ap, fmt); vsnprintf(message, sizeof message, fmt, ap); va_end(ap);
    fprintf(stderr, "[void] FATAL: %s\n", message);
    _exit(70);
}
void void_lift_trap(uint32_t address, const char *instruction) {
    fprintf(stderr, "lift %08X %s\n", address, instruction ? instruction : "");
    _exit(71);
}
const char *void_data_dir(void) { const char *dir = getenv("TRAP_DATA"); return dir ? dir : ""; }
void void_module_prepare_call(uint32_t va) { (void)va; }
void void_guest_hot_switch_init(void) {}
int void_vm_readable(uint32_t address, uint32_t size) {
    return address >= 0x10000u && (uint64_t)address + size <= 0x1000000u;
}
uint32_t void_galloc(uint32_t size) {
    uint32_t at = (guest_bump + 15u) & ~15u;
    if ((uint64_t)at + size >= 0x700000u) { fprintf(stderr, "galloc oom\n"); _exit(71); }
    guest_bump = at + size;
    memset(trap_guest + at, 0, size);
    return at;
}
void void_gfree(uint32_t va) { (void)va; }
void rhi_trace_fallback(const char *reason) { (void)reason; }

/* Production counters and the row-20 line, copied from the wip sources. */
GLES_ROUTE
ROUTE_LOG
FALLBACK_MACRO

recomp_func_t void_resolve(uint32_t va);
uint32_t void_thunk(void_fn fn, const char *name);
void rhi_route_arm(int mode);
int rhi_route_read_switches(void);
uint64_t rhi_route_device_calls_load(void);
uint64_t rhi_route_resource_calls_load(void);
uint64_t rhi_route_legacy_fallbacks_load(void);
uint64_t rhi_route_d3d_objects(void);
uint64_t rhi_route_d3d_live(void);
uint64_t rhi_route_slow_entries(void);
uint32_t void_com_wrap(void_com_object *object, void_com_class *cls, uint32_t extra_guest);
uint32_t void_com_release(void_com_object *object);

static void stub_method(void) { g_eax = 0; g_esp += (uint32_t)stub_pops; }
static void fill_methods(void_fn *table, int count) {
    for (int i = 0; i < count; ++i) table[i] = stub_method;
}
static void expect(int cond, const char *msg) {
    if (!cond) { fprintf(stderr, "fail %s\n", msg); _exit(2); }
}
/* stdcall pop is the guest pushes plus the RECOMP_RETADDR slot RECOMP_ICALL adds. */
static void guest_icall(uint32_t object, int slot, int nargs, uint32_t caller) {
    uint32_t method = MEM32(MEM32(object) + 4u * (uint32_t)slot);
    uint32_t esp = 0x800000u;
    for (int i = 0; i < nargs - 1; ++i) PUSH32(esp, 0);
    PUSH32(esp, object);
    g_cur_func = caller;
    recomp_func_t fn = void_resolve(method);
    PUSH32(esp, RECOMP_RETADDR);
    g_esp = esp;
    stub_pops = 4 * (nargs + 1);
    fn();
    expect(g_esp == 0x800000u, "stdcall pop");
}
static void_com_object *wrap_named(void_com_class *cls, const char *name, void_fn *methods, int count) {
    memset(cls, 0, sizeof *cls);
    cls->name = name;
    cls->count = count;
    cls->methods = methods;
    void_com_object *object = calloc(1, sizeof *object);
    if (!object) _exit(71);
    void_com_wrap(object, cls, 0);
    return object;
}

int main(int argc, char **argv) {
    const char *mode = argc > 1 ? argv[1] : "off";
    trap_guest = mmap(NULL, 0x1000000u, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
    if (trap_guest == MAP_FAILED) _exit(71);
    rhi_route_arm(rhi_route_read_switches());
    if (!strcmp(mode, "off")) {
        uint32_t va = void_thunk(stub_method, "Direct3DCreate9");
        void_resolve(va);
        void_resolve(va);
        expect(rhi_route_slow_entries() == 1, "absent file left the slow path");
        expect(rhi_route_device_calls_load() == 0 && rhi_route_resource_calls_load() == 0, "off calls");
        expect(rhi_route_d3d_objects() == 0 && rhi_route_legacy_fallbacks_load() == 0, "off objects");
        rhi_route_log(0);
        return 0;
    }
    if (!strcmp(mode, "strict")) {
        uint32_t bink = void_thunk(stub_method, "BinkDoFrame");
        g_cur_func = CALLER_VA;
        void_resolve(bink);
        fprintf(stdout, "bink-survived\n");
        fflush(stdout);
        static void_fn methods[CREATE_SLOTS];
        static void_com_class cls;
        fill_methods(methods, CREATE_SLOTS);
        void_com_object *factory = wrap_named(&cls, "IDirect3D9", methods, CREATE_SLOTS);
        guest_icall(factory->guest, CREATE_SLOT, CREATE_NARGS, CALLER_VA);
        fprintf(stderr, "fail strict returned\n");
        return 2;
    }
    static void_fn factory_methods[CREATE_SLOTS], one_method[1];
    static void_com_class factory_cls, device_cls, texture_cls, sound_cls, d3dx_cls;
    fill_methods(factory_methods, CREATE_SLOTS);
    fill_methods(one_method, 1);
    void_com_object *factory = wrap_named(&factory_cls, "IDirect3D9", factory_methods, CREATE_SLOTS);
    void_com_object *device = wrap_named(&device_cls, "IDirect3DDevice9", one_method, 1);
    void_com_object *texture = wrap_named(&texture_cls, "IDirect3DTexture9", one_method, 1);
    void_com_object *sound = wrap_named(&sound_cls, "IDirectSound8", one_method, 1);
    void_com_object *d3dx = wrap_named(&d3dx_cls, "ID3DXBuffer", one_method, 1);
    guest_icall(factory->guest, CREATE_SLOT, CREATE_NARGS, CALLER_VA);
    guest_icall(factory->guest, CREATE_SLOT, CREATE_NARGS, CALLER_VA);
    guest_icall(texture->guest, 0, 1, CALLER_VA);
    uint64_t device_calls = rhi_route_device_calls_load();
    uint64_t resource_calls = rhi_route_resource_calls_load();
    guest_icall(sound->guest, 0, 1, CALLER_VA);
    g_cur_func = CALLER_VA;
    void_resolve(void_thunk(stub_method, "BinkDoFrame"));
    void_resolve(void_thunk(stub_method, "Direct3DCreate9"));
    expect(rhi_route_device_calls_load() == device_calls, "dsound/dinput/bink counted as device");
    expect(rhi_route_resource_calls_load() == resource_calls, "dsound/dinput/bink counted as resource");
    expect(device_calls == 2 && resource_calls == 1, "d3d calls");
    expect(rhi_route_d3d_objects() == 3 && rhi_route_d3d_live() == 3, "object census");
    RHI_TRACE_FALLBACK("qa-trap");
    expect(rhi_route_legacy_fallbacks_load() == 1, "legacy");
    void_com_release(factory); void_com_release(device); void_com_release(texture);
    void_com_release(sound); void_com_release(d3dx);
    expect(rhi_route_d3d_live() == 0, "live after teardown");
    expect(rhi_route_d3d_objects() == 3, "cumulative objects");
    expect(rhi_route_slow_entries() > 1, "trap stayed on the slow path");
    /* rhi-trace is absent. The production 10s frame gate must still log once. */
    rhi_trace_enabled = 0;
    rhi_route_on_frame();
    rhi_route_on_frame();
    rhi_route_log(1);
    rhi_route_log(1);
    return 0;
}
"""


def build_and_run(nargs, slot):
    core = (HOST / "core.c").read_text(encoding="utf-8").replace("\r\n", "\n")
    core = core[core.index("/* ------------------------------------------------------------- dispatch */"):core.index("/* ---------------------------------------------------------------- traps */")]
    com = (HOST / "com.c").read_text(encoding="utf-8").replace("\r\n", "\n")
    com = com.replace('#include "com.h"\n', "").replace("#include <string.h>\n", "")
    trace = (HOST / "rhi_trace.inc").read_text(encoding="utf-8").replace("\r\n", "\n")
    native = (HOST / "rhi_native.inc").read_text(encoding="utf-8").replace("\r\n", "\n")
    gles = "static _Atomic uint64_t rhi_gles_routes[2];\n" + extract_fn(trace, "void rhi_gles_route_count(int direct)") + "\n" + extract_fn(trace, "void rhi_gles_route_counters(uint64_t out[2])")
    route = ("extern int rhi_route_trap;\nuint64_t void_monotonic_ns(void) { return 10000000000ull; }\n"
             "static uint64_t rhi_route_last_ns;\n"
             + extract_fn(trace, "void rhi_route_on_frame(void)\n") + "\n"
             + extract_fn(trace, "void rhi_route_log(int teardown)"))
    macro = native[native.index("#define RHI_TRACE_FALLBACK"):native.index("#define RHI_STATE_FALLBACK")]
    driver = (DRIVER.replace("GLES_ROUTE", gles).replace("ROUTE_LOG", route).replace("FALLBACK_MACRO", macro)
              .replace("CREATE_NARGS", str(nargs)).replace("CREATE_SLOTS", str(slot + 1))
              .replace("CREATE_SLOT", str(slot)).replace("CALLER_VA", "0x0158BC90u"))
    work = Path(tempfile.mkdtemp(prefix="ut3-rhi-trap-"))
    (work / "trap_prelude.h").write_text(PRELUDE, encoding="utf-8")
    (work / "core_slice.c").write_text('#define _GNU_SOURCE\n#include "trap_prelude.h"\n#include <dlfcn.h>\n#include <stdatomic.h>\n#include <stdio.h>\n#include <stdlib.h>\n#include <string.h>\n#include <sys/mman.h>\nconst recomp_dispatch_entry_t recomp_dispatch_table[1] = {{0, NULL}};\nconst uint32_t recomp_dispatch_count = 0;\n' + core, encoding="utf-8")
    (work / "com_slice.c").write_text('#define _GNU_SOURCE\n#include "trap_prelude.h"\n#include <pthread.h>\n#include <stdio.h>\n#include <stdlib.h>\n#include <string.h>\n' + com, encoding="utf-8")
    driver = (ROOT / "tests/rhi_slice_stubs.inc").read_text() + "\n#define ARG(i) MEM32(g_esp + 4 + 4*(i))\n" + driver
    (work / "driver.c").write_text(driver, encoding="utf-8")
    binary = work / "trap"
    flags = ["cc", "-std=gnu11", "-O2", "-g", "-Wall", "-Wextra", "-Werror", "-Wno-unused-function",
             "-Wno-unused-variable", "-pthread", "-I" + str(work), "-I" + str(HOST)]
    built = subprocess.run([*flags, str(work / "core_slice.c"), str(work / "com_slice.c"), str(work / "driver.c"),
                            str(HOST / "rhi_context.c"), "-o", str(binary)], capture_output=True, text=True)
    if built.returncode:
        raise SystemExit(built.stderr)
    asm, compares = ndk_proof(work)
    print("void_resolve asm identical; compares:", compares)
    (work / "asm.txt").write_text(asm, encoding="utf-8")

    def run(mode, data):
        env = os.environ.copy()
        env["TRAP_DATA"] = str(data)
        env.pop("VOID_COUNT_THUNKS", None)
        env.pop("VOID_TRACE_CALLS", None)
        return subprocess.run([str(binary), mode], cwd=work, env=env, capture_output=True, text=True, timeout=30)

    off_dir = work / "off"
    off_dir.mkdir()
    off = run("off", off_dir)
    if off.returncode or "[rhi-route]" in off.stderr:
        raise SystemExit(f"off failed {off.returncode}\n{off.stderr}")
    on_dir = work / "on"
    on_dir.mkdir()
    (on_dir / "rhi-trap").write_bytes(b"")
    on = run("on", on_dir)
    if on.returncode:
        raise SystemExit(f"on failed {on.returncode}\n{on.stderr}\n{on.stdout}")
    lines = [line for line in on.stderr.splitlines() if line.startswith("[rhi-route] device_calls=")]
    if len(lines) != 2:
        raise SystemExit(f"expected interval+teardown, got {lines!r}\n{on.stderr}")
    pattern = re.compile(r"\[rhi-route\] device_calls=(\d+) resource_calls=(\d+) d3d_objects=(\d+) legacy_fallbacks=(\d+) native_draws=(\d+)$")
    for line in lines:
        match = pattern.fullmatch(line)
        if not match or any(int(part) <= 0 for part in match.group(1, 2, 3, 4)):
            raise SystemExit(f"bad census line {line}")
        if int(match.group(1)) != 2 or int(match.group(2)) != 1 or int(match.group(5)) != 0:
            raise SystemExit(f"census is not device=2 resource=1 draws=0: {line}")
        if int(match.group(3)) != 3:
            raise SystemExit(f"d3d_objects not cumulative: {line}")
    strict_dir = work / "strict"
    strict_dir.mkdir()
    (strict_dir / "rhi-strict").write_bytes(b"")
    strict = run("strict", strict_dir)
    if strict.returncode != 70 or "bink-survived" not in strict.stdout:
        raise SystemExit(f"strict rc {strict.returncode}\n{strict.stderr}\n{strict.stdout}")
    if "rhi-strict IDirect3D9#16 caller 0158BC90" not in strict.stderr:
        raise SystemExit(strict.stderr)
    print("trap census ok", lines[0])


if __name__ == "__main__":
    source_checks()
    pushes, slot = caller_abi()
    build_and_run(pushes, slot)
