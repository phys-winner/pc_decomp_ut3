"""Native VM bodies vs freshly extracted lifted bodies, real dispatch caches, no device."""
from pathlib import Path
import hashlib
import json
import re
import subprocess
import tempfile
import test_render_bitarray_native as host_fixture

ROOT = Path(__file__).resolve().parents[1]
ENTRIES = ("00BD3830", "00BD3AC0", "00BD4440", "00BD4480")
HELPERS = ("01289660", "01289150", "00BD0A00", "00BC0850", "00BC0880", "00BC0890", "00BC08A0", "00BC08B0", "00BC08C0")


def extract(address):
    for path in (ROOT / "generated/ut3").glob("functions_*.c"):
        match = re.search(r"void sub_" + address + r"\(void\) \{.*?\n\}", path.read_text(), re.S)
        if match:
            return match[0]
    raise AssertionError(address)


def pin_native(native, originals):
    # Reject drift anywhere outside the audited dispatch replacements and bridges.
    for address, original in zip(ENTRIES, originals):
        start = native.index(("static inline __attribute__((always_inline)) void hot_body_" if address in ENTRIES[:2] else "static void hot_body_") + address + "(")
        end = native.index("\n}", start) + 2
        body = native[start:end]
        signature = ("static inline __attribute__((always_inline)) void hot_body_" if address in ENTRIES[:2] else "static void hot_body_") + address + ("(int checking)" if address in ENTRIES[:2] else "(void)")
        body = body.replace(signature, "void sub_" + address + "(void)", 1)
        body = re.sub(r"HOT_OPCODE_CALL\(edx\);([^\n]*\n)", r"RECOMP_ICALL(edx);\1    RECOMP_FLAGS_IN();\n", body)
        for entry in ENTRIES[:2]:
            body = body.replace("RECOMP_CALL(guest_hot_" + entry + ")", "RECOMP_CALL(sub_" + entry + ")")
        assert body == original, address + " differs outside the audited transformation"


def main():
    originals = [extract(a) for a in ENTRIES]
    native = (ROOT / "android/host/guest_hot.c").read_text()
    pin_native(native, originals)
    core = (ROOT / "android/host/core.c").read_text()
    with tempfile.TemporaryDirectory(prefix="ut3-guest-hot-") as temporary:
        work = Path(temporary)
        host_fixture.OUT = work
        helpers = [extract(a) for a in HELPERS]
        declarations = "\n".join("void sub_" + x + "(void);" for x in set(re.findall(r"RECOMP_CALL\(sub_([0-9A-F]+)\)", "\n".join(originals + helpers))))
        prefix = '#define RECOMP_GENERATED_CODE\n#define RECOMP_LOCAL_REGS\n#include "recomp_types.h"\n'
        oracle = prefix + declarations + "\n" + "\n\n".join(originals + helpers)
        for entry in ENTRIES:
            oracle = re.sub(r"\bsub_" + entry + r"\b", "oracle_" + entry, oracle)
        # The retained production warm-function protocol uses per-call-site caches.
        oracle = oracle.replace('#include "recomp_types.h"', '#include "recomp_types.h"\n#undef RECOMP_RESOLVE\n#define RECOMP_RESOLVE(va) RECOMP_SITE_RESOLVE(va)')
        (work / "oracle.c").write_text(oracle)
        (work / "native_mode.inc").write_text((ROOT / "android/host/native_mode.inc").read_text())
        (work / "native.c").write_text(native + "\nvoid fixture_reset_mode(void) { hot_mode = -1; }\n"
            "unsigned long long fixture_checks(void) { return hot_checked; }\n"
            "unsigned long long fixture_mismatches(void) { return hot_mismatches; }\n"
            "void fixture_corrupt_opcode(unsigned va, recomp_func_t wrong) { literal_sites[((va >> 4) ^ va) & 255u].fn = wrong; }\n"
            "int fixture_mode_value(void) { return guest_hot_mode(); }\n"
            "int fixture_component(unsigned i) { (void)guest_hot_mode(); return i==0?hot_literal:i==1?void_guest_hot_icache:i==2?hot_hud:hot_terrain; }\n"
            "void fixture_literal_call(uint32_t target, int checking) {\n"
            "uint32_t _flag_k=0,_flag_a=0,_flag_b=0,_cf=0; RECOMP_REGS_LOCALS\n"
            "RECOMP_FLAGS_IN();HOT_OPCODE_CALL(target);RECOMP_FLAGS_OUT();RECOMP_REGS_OUT();}\n")
        registers = core[core.index("VOID_HIDDEN uint32_t g_eax"):core.index("/* --------------------------------------------------------------- logging */")]
        dispatch = core[core.index("typedef struct { uint32_t va;"):core.index("void void_dispatch_image(")]
        start = dispatch.index("static void site_cache_stats(")
        end = dispatch.index("void void_dispatch_add(", start)
        dispatch = dispatch[:start] + dispatch[end:]
        # Previous resolver algorithm, as an independent control for burst timing.
        baseline = r"""
recomp_func_t baseline_resolve_site(recomp_icache_t *site, uint32_t va)
{
    const uint32_t fills=site->fills,key=~va;
    ++site_slow_calls;
    if(fills&SITE_EXT) {
        site_ext *x=&site_exts[fills&SITE_INDEX];
        for(uint32_t i=0;i<SITE_EXT_SLOTS;++i)
            if(x->key[i]==key){++x->hits;return x->fn[i];}
        return site_ext_miss(site,x,va);
    }
    if(fills&SITE_BIG) {
        uint32_t index=fills&SITE_INDEX;
        const site_big_entry *e=&site_bigs[index].e[site_big_slot(va)];
        if(e->key==key){++site_big_hits[index];return e->fn;}
        return site_big_miss(site,index,va);
    }
    if(!fills)return site_first(site,va);
    return site_second(site,va);
}
"""
        (work / "context.c").write_text('#include "host.h"\n#include <sys/mman.h>\n' + registers + dispatch + baseline)
        sources = [work / "oracle.c", work / "native.c", work / "context.c", ROOT / "tests/test_guest_hot.c"]
        commands, binary, env = host_fixture.host_build(sources)
        header = work / "host/host.h"
        header.write_text(header.read_text().replace("#endif", """typedef recomp_func_t void_fn;
void_fn void_dispatch_find(uint32_t);
void void_site_cache_init(void);
void void_guest_hot_init(void);
_Noreturn void void_fatal(const char *, ...);
#endif"""))
        mman = work / "host/sys/mman.h"
        mman.write_text(mman.read_text() + "\n#define MAP_FAILED ((void *)-1)\n#define MAP_NORESERVE 0\n")
        for command in commands:
            built = subprocess.run(command, env=env, cwd=work, capture_output=True, text=True)
            assert built.returncode == 0, built.stdout + built.stderr
        result = subprocess.run([str(binary)], cwd=work, capture_output=True, text=True)
        assert result.returncode == 0, f"exit {result.returncode}: {result.stdout} {result.stderr}"
        print(result.stdout, end="")
        if result.stderr:
            print(result.stderr, end="")
        out = ROOT / "build/relay-20261202/guest-hot-test.json"
        out.write_text(json.dumps({"status": "PASS", "result": result.stdout, "device": False,
            "sha256": {str(p.relative_to(ROOT)): hashlib.sha256(p.read_bytes()).hexdigest()
                       for p in (ROOT / "android/host/guest_hot.c", Path(__file__), ROOT / "tests/test_guest_hot.c")}}, indent=2) + "\n")


if __name__ == "__main__":
    main()
