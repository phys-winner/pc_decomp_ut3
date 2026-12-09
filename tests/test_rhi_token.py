"""Mode-1 resource tokens: no void_com_wrap/release, guest layouts, reuse, copy VAs."""
from pathlib import Path
import os
import subprocess
import tempfile

ROOT = Path(__file__).resolve().parents[1]
HOST = ROOT / "android/host"
CC = os.environ.get("CC", "cc")
FLAGS = ["-std=gnu11", "-O1", "-Wall", "-Wextra", "-Werror", "-Wno-unused-function",
         "-Wno-unused-variable", "-Wno-missing-field-initializers", "-pthread", "-I" + str(HOST)]


def function(text, signature):
    start = text.index(signature)
    end = text.index("{", start) + 1
    depth = 1
    while depth:
        depth += (text[end] == "{") - (text[end] == "}")
        end += 1
    return text[start:end]


def run(cmd, **kw):
    subprocess.run(cmd, check=True, **kw)


def layouts():
    """Guest arithmetic is taken from the generated callers, not from the port."""
    f693 = (ROOT / "generated/ut3/functions_0693.c").read_text()
    f692 = (ROOT / "generated/ut3/functions_0692.c").read_text()
    f387 = (ROOT / "generated/ut3/functions_0387.c").read_text()
    create_vb = function(f693, "void sub_01593090(")
    assert "sub_0158E340" in create_vb
    assert "eax = MEM32(edi + 0x68)" in create_vb
    adjust = function(f692, "void sub_0158E340(")
    assert "RECOMP_ICALL(eax)" in adjust
    surface = function(f693, "void sub_01594550(")
    assert "ret 0x1c" in surface
    cube = function(f693, "void sub_01594A10(")
    assert "ret 0x1c" in cube
    assert "ret 0xc" in function(f693, "void sub_015954C0(")
    assert "ret 0x1c" in function(f693, "void sub_01594D40(")
    plane = function(f387, "void sub_00E0B360(")
    assert "esp += 4;" in plane and "ret 0x" not in plane.split("RECOMP_FLAGS_OUT")[-1]
    resource = (HOST / "d3d9_resource.c").read_text()
    fresh = function(resource, "d3d_texture *d3d_texture_new(")
    assert "rhi_publish" not in fresh and "void_com_wrap" not in fresh
    assert "void_com_wrap(&d->com, &decl_class, 0)" in resource


def token_block():
    resource = (HOST / "d3d9_resource.c").read_text()
    begin = resource.index("/* RHI_TOKEN_BEGIN")
    end = resource.index("/* RHI_TOKEN_END */") + len("/* RHI_TOKEN_END */")
    return resource[begin:end]


def write_mode(directory, native, token):
    path = Path(directory)
    path.mkdir(parents=True, exist_ok=True)
    if native is None:
        native_path = path / "rhi-native"
        if native_path.exists():
            native_path.unlink()
    else:
        (path / "rhi-native").write_bytes(native)
    if token is None:
        token_path = path / "rhi-token"
        if token_path.exists():
            token_path.unlink()
    else:
        (path / "rhi-token").write_bytes(token)


def compile_and_run(source, link, args_list, extra=None, libs=None):
    with tempfile.TemporaryDirectory(prefix="ut3-rhi-token-") as temp:
        src = Path(temp) / "test.c"
        exe = Path(temp) / "test"
        src.write_text(source)
        cmd = [CC, *FLAGS, *(extra or []), str(src), *link, *(libs or []), "-o", str(exe)]
        run(cmd)
        for args in args_list:
            run([str(exe), *args], timeout=60)


STUBS = """int rhi_token_active(void) { return 0; }
void *rhi_token_lookup(uint32_t guest) { (void)guest; return NULL; }
int rhi_token_owns(const void_com_object *object) { (void)object; return 0; }
uint32_t rhi_token_publish(void_com_object *object, void_com_class *cls)
{ (void)object; (void)cls; abort(); return 0; }
uint32_t rhi_token_release(void_com_object *object) { (void)object; abort(); return 0; }
"""

MODE_PREAMBLE = """#include "native_mode.inc"
static const char *token_data_dir;
const char *void_data_dir(void) { return token_data_dir; }
uint32_t void_com_vtable(void_com_class *cls) {
    if (!cls->vtable) {
        cls->vtable = void_galloc(4u * (uint32_t)cls->count);
        for (int i = 0; i < cls->count; ++i) MEM32(cls->vtable + 4u * (uint32_t)i) = (uint32_t)(i + 1);
    }
    return cls->vtable;
}
"""
# test_rhi_query.c already declares void_native_mode with external linkage.
QUERY_PREAMBLE = """static const char *token_data_dir;
const char *void_data_dir(void) { return token_data_dir; }
int void_native_mode(int module_mode) {
    const char *mode = getenv("UT3_EXECUTION_MODE");
    return mode && !strcmp(mode, "exact") ? 0 : module_mode;
}
static unsigned wraps, com_releases;
uint32_t void_com_vtable(void_com_class *cls) {
    if (!cls->vtable) {
        cls->vtable = void_galloc(4u * (uint32_t)cls->count);
        for (int i = 0; i < cls->count; ++i) MEM32(cls->vtable + 4u * (uint32_t)i) = (uint32_t)(i + 1);
    }
    return cls->vtable;
}
"""
# The texture fixture pastes com.c, which already defines void_com_vtable.
TEXTURE_PREAMBLE = """#include "native_mode.inc"
static const char *token_data_dir;
const char *void_data_dir(void) { return token_data_dir; }
"""


def buffer_case():
    device = (HOST / "d3d9_device.c").read_text()

    def grab(signature):
        return function(device, signature) + "\n"

    consumers = "\n".join(grab(signature) for signature in (
        "void d3d_state_release(", "static inline uint32_t api_set_stream_source(",
        "static inline uint32_t api_set_stream_source_freq(", "static inline uint32_t api_set_indices(",
        "static inline void unbind_up_stream(", "COM_METHOD(dev, GetStreamSource,", "COM_METHOD(dev, GetIndices,"))
    source = (ROOT / "tests/test_rhi_buffer.c").read_text().replace("/* PRODUCTION_CONSUMERS */", consumers)
    source = source.replace(STUBS, MODE_PREAMBLE + "\n" + token_block() + "\n")
    source = source[:source.index("int main(void)")] + r"""
int main(int argc, char **argv) {
    assert(argc == 3);
    token_data_dir = argv[1];
    int expect = atoi(argv[2]);
    memory = mmap(NULL, 32u * 1024u * 1024u, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
    assert(memory != MAP_FAILED);
    threaded = 0; d3d_vk_active = 0;
    for (int index = 0; index <= 1; ++index) {
        unsigned w = wraps, rel = com_releases;
        unsigned char data[64]; memset(data, 0x5a, sizeof data);
        RhiBuffer *n = rhi_buffer_create(&device, index, 64, 0, index ? 101u : 0u, 1, data, 64);
        assert(n && rhi_buffer_find(n->guest + 4) == n);
        assert(MEM32(n->guest + 4) == 0 && MEM32(n->guest + 8) == 0 && MEM32(n->guest) != 0);
        uint32_t out = 0;
        assert(!rhi_buffer_lock(n, 0, 16, 0, &out) && ((uint8_t *)GPTR(out))[0] == 0x5a);
        assert(!rhi_buffer_unlock(n));
        void *slot = NULL;
        rhi_buffer_ref_set(&slot, n->backend);
        assert(rhi_buffer_refcount(n) == 2);
        rhi_buffer_ref_set(&slot, NULL);
        assert(rhi_buffer_refcount(n) == 1);
        uint32_t guest = n->guest; RhiHandle handle = n->handle;
        assert(!rhi_buffer_release(n));
        assert(!rhi_buffer_find(guest) && !rhi_buffer_find(guest + 4));
        drain(); shadow_collect(0); gpu_fence();
        if (!expect) { assert(wraps > w); continue; }
        assert(wraps == w && com_releases == rel);
        assert(!rhi_refs_legacy(handle, index ? RHI_REF_INDEX : RHI_REF_VERTEX));
        token_reuse = guest;
        RhiBuffer *n2 = rhi_buffer_create(&device, index, 64, 0, index ? 101u : 0u, 1, NULL, 0);
        assert(n2 && n2->guest == guest && n2->handle != handle);
        assert(rhi_buffer_find(guest + 4) == n2 && rhi_token_lookup(guest) == n2->backend);
        assert(MEM32(guest + 4) == 0 && MEM32(guest + 8) == 0);
        assert(wraps == w && com_releases == rel);
        assert(!rhi_buffer_release(n2));
        drain(); shadow_collect(0); gpu_fence();
    }
    munmap(memory, 32u * 1024u * 1024u);
    puts("token buffers PASS");
    return 0;
}
"""
    return source


def query_case():
    resource = (HOST / "d3d9_resource.c").read_text()
    query = resource[resource.index("static void_com_class query_class;"):resource.index("/* ============================================================= state blocks */")]
    source = (ROOT / "tests/test_rhi_query.c").read_text()
    source = source.replace("/* PRODUCTION_QUERY */", query)
    source = source.replace("/* PRODUCTION_WAIT */", "")
    source = source.replace("/* PRODUCTION_HOOKS */", (HOST / "rhi_query.inc").read_text())
    source = source.replace(STUBS, "")
    source = source.replace(
        "static inline void *rhi_guest_object(uint32_t guest)\n{\n    void *found = rhi_token_lookup(guest);\n    return found ? found : void_com_host(guest);\n}\n"
        "static uint32_t rhi_publish(void_com_object *object, void_com_class *cls)\n"
        "{ return rhi_token_active() ? rhi_token_publish(object, cls) : void_com_wrap(object, cls, 0); }\n"
        "static uint32_t rhi_release_object(void_com_object *object)\n"
        "{ return rhi_token_owns(object) ? rhi_token_release(object) : void_com_release(object); }\n",
        QUERY_PREAMBLE + "\n" + token_block() + "\n")
    source = source.replace(
        "uint32_t void_galloc(uint32_t size)\n"
        "{\n"
        "    assert(size == 8);\n"
        "    uint32_t guest = query_guest_free_count ? query_guest_free[--query_guest_free_count] : query_guest_next;\n"
        "    if (guest == query_guest_next) query_guest_next += 8;\n"
        "    assert(guest >= 0x800 && guest < 0xA00);\n"
        "    unsigned slot = (guest - 0x800) / 8;\n"
        "    assert(!query_guest_live[slot]); query_guest_live[slot] = 1; ++allocated;\n"
        "    return guest;\n"
        "}\n"
        "void void_gfree(uint32_t guest)\n"
        "{\n"
        "    assert(guest >= 0x800 && guest < 0xA00 && allocated && query_guest_free_count < 64);\n"
        "    unsigned slot = (guest - 0x800) / 8;\n"
        "    assert(query_guest_live[slot]); query_guest_live[slot] = 0; --allocated;\n"
        "    query_guest_free[query_guest_free_count++] = guest;\n"
        "}",
        "static uint32_t qheap = 0x1000, recycle8, recycle16;\n"
        "uint32_t void_galloc(uint32_t size) {\n"
        "    if (size == 8 && recycle8) { uint32_t p = recycle8; recycle8 = 0; return p; }\n"
        "    if (size == 16 && recycle16) { uint32_t p = recycle16; recycle16 = 0; return p; }\n"
        "    uint32_t p = qheap; qheap += (size + 31u) & ~31u; return p; }\n"
        "void void_gfree(uint32_t guest) { (void)guest; }")
    source = source.replace(
        "uint32_t void_com_wrap(void_com_object *o, void_com_class *cls, uint32_t guest)\n"
        "{ (void)guest; wrapped_query = (d3d_query *)o; o->cls = cls; o->guest = 0x900; o->refs = 1; return o->guest; }",
        "uint32_t void_com_wrap(void_com_object *o, void_com_class *cls, uint32_t guest)\n"
        "{ (void)guest; ++wraps; wrapped_query = (d3d_query *)o; o->cls = cls; o->guest = 0x900; o->refs = 1;\n"
        "  MEM32(o->guest) = void_com_vtable(cls); return o->guest; }")
    source = source.replace(
        "void *void_com_host(uint32_t guest) { ++com_calls; assert(guest == 0x500); return &legacy; }",
        "void *void_com_host(uint32_t guest) { ++com_calls;\n"
        "    if (wrapped_query && guest == wrapped_query->com.guest) return wrapped_query;\n"
        "    assert(guest == 0x500); return &legacy; }")
    source = source.replace(
        "uint32_t void_com_release(void_com_object *o)\n{",
        "uint32_t void_com_release(void_com_object *o)\n{ ++com_releases;")
    source = source.replace(
        "static void_fn recorded_methods[64];\nstatic int nrecorded;\n",
        "")
    # void_com_vtable from MODE_PREAMBLE stores indices, not host functions. Record beside it.
    source = source.replace(
        "uint32_t void_com_vtable(void_com_class *cls) {\n"
        "    if (!cls->vtable) {\n"
        "        cls->vtable = void_galloc(4u * (uint32_t)cls->count);\n"
        "        for (int i = 0; i < cls->count; ++i) MEM32(cls->vtable + 4u * (uint32_t)i) = (uint32_t)(i + 1);\n"
        "    }\n"
        "    return cls->vtable;\n}\n",
        "static void_fn recorded_methods[64];\nstatic int nrecorded;\n"
        "uint32_t void_com_vtable(void_com_class *cls) {\n"
        "    if (!cls->vtable) {\n"
        "        cls->vtable = void_galloc(4u * (uint32_t)cls->count);\n"
        "        for (int i = 0; i < cls->count; ++i) {\n"
        "            recorded_methods[nrecorded] = cls->methods[i];\n"
        "            MEM32(cls->vtable + 4u * (uint32_t)i) = (uint32_t)nrecorded++;\n"
        "        }\n"
        "    }\n"
        "    return cls->vtable;\n}\n"
        "static void guest_release(uint32_t guest) {\n"
        "    g_esp = 0x4000; MEM32(g_esp) = 0xdeadbeefu; MEM32(g_esp + 4) = guest;\n"
        "    recorded_methods[MEM32(MEM32(guest) + 8)]();\n"
        "}\n")
    source = source[:source.index("int main(void)")] + r"""
int main(int argc, char **argv) {
    assert(argc == 3);
    token_data_dir = argv[1];
    int expect = atoi(argv[2]);
    assert(mmap((void *)VOID_GUEST_BASE, 0x2000000, PROT_READ | PROT_WRITE,
        MAP_PRIVATE | MAP_ANONYMOUS | MAP_FIXED, -1, 0) == (void *)VOID_GUEST_BASE);
    threaded = 0;
    device.com.refs = 1;
    device.st.viewport[2] = 100; device.st.viewport[3] = 50;
    unsigned w = wraps, rel = com_releases;
    RhiQuery *q = rhi_query_create(&device);
    assert(q && ((d3d_query *)q->backend)->type == 9 && rhi_query_find(q->guest + 4) == q);
    assert(MEM32(q->guest) == 0 && MEM32(q->guest + 4) == 0);
    assert(device.com.refs == (expect ? 1 : 2));
    uint32_t guest = q->guest; RhiHandle handle = q->handle;
    assert(!rhi_query_release(q));
    assert(!rhi_query_find(guest) && !rhi_query_find(guest + 4));
    assert(!rhi_refs_legacy(handle, RHI_REF_QUERY));
    if (expect) {
        assert(wraps == w && com_releases == rel && device.com.refs == 1);
        recycle8 = guest;
        RhiQuery *q2 = rhi_query_create(&device);
        assert(q2 && q2->guest == guest && q2->handle != handle && rhi_query_find(guest + 4) == q2);
        assert(!rhi_query_release(q2));
        assert(wraps == w && com_releases == rel);
    }
    unsigned w2 = wraps, rel2 = com_releases;
    int refs_before = device.com.refs;
    uint32_t event = d3d_query_create(&device, 8);
    assert(event && MEM32(event) != 0);
    if (expect) {
        assert(MEM32(event + 4) == 0 && MEM32(event + 8) == 0);
        assert(device.com.refs == refs_before && rhi_token_lookup(event));
        guest_release(event);
        assert(!rhi_token_lookup(event));
        assert(wraps == w2 && com_releases == rel2 && device.com.refs == refs_before);
        recycle16 = event;
        uint32_t event2 = d3d_query_create(&device, 8);
        assert(event2 == event && rhi_token_lookup(event2) && wraps == w2 && com_releases == rel2);
        guest_release(event2);
        assert(!rhi_token_lookup(event2) && wraps == w2 && com_releases == rel2);
    } else {
        assert(wraps == w2 + 1 && device.com.refs == refs_before + 1);
        guest_release(event);
        assert(com_releases > rel2);
    }
    drain();
    puts("token queries PASS");
    return 0;
}
"""
    return source


def copy_case():
    # Reuse the production fixture assembly, then swap the active stub and main.
    import test_rhi_copy as copy_mod
    # The module runs at import. Build the source the same way instead.
    raise AssertionError("replaced below")


def build_copy_source():
    text = (ROOT / "tests/test_rhi_copy.py").read_text()
    # Execute only the source-construction half by stopping before compile.
    cut = text.index("with tempfile.TemporaryDirectory")
    namespace = {"__file__": str(ROOT / "tests/test_rhi_copy.py")}
    exec(text[:cut], namespace)
    source = namespace["source"]
    mode = """#include "native_mode.inc"
static const char *token_data_dir;
const char *void_data_dir(void) { return token_data_dir; }
static int rhi_token_ready, rhi_token_on;
""" + function(token_block(), "static int rhi_token_mode_file(") + "\n" + function(token_block(), "int rhi_token_active(") + "\n"
    source = source.replace("int rhi_token_active(void) { return 0; }\n", mode)
    source = source[:source.index("int main(int argc,char **argv)")] + r"""
int main(int argc, char **argv) {
    assert(argc == 2);
    token_data_dir = argv[1];
    prepare(); rhi_copy_draw_enabled = 0; rhi_mode = 1;
    unsigned before = legacy;
    call_resolve(0);
    source_surface.format = 113; /* ineligible read: today's path calls 01594D40 */
    call_read();
    if (rhi_token_active()) assert(legacy == before);
    else assert(legacy == before + 2);
    prepare(); rhi_mode = 2; before = legacy;
    call_resolve(0); call_read();
    assert(legacy == before + 2);
    prepare(); rhi_mode = 0; before = legacy;
    call_resolve(0); call_read();
    assert(legacy == before + 2);
    /* Non-blit resolve (different extents) must still submit natively. */
    prepare(); rhi_mode = 1; rhi_copy_draw_enabled = 0;
    dest_surface.width = dest_texture.width = 4;
    dest_surface.height = dest_texture.height = 4;
    MEM32(0x700c) = MEM32(0x7010) = 4;
    unsigned q0 = qcount, leg0 = legacy;
    call_resolve(0);
    if (rhi_token_active()) assert(legacy == leg0 && qcount == q0 + 1);
    else assert(legacy == leg0 + 1);
    /* Format 113 read stays off 01594D40 and takes the native read. */
    prepare(); rhi_mode = 1;
    /* The child at +12 selects the destination level. Both sides are 113. */
    source_surface.format = dest_surface.format = 113;
    source_texture.format = dest_texture.format = 113;
    source_surface.fmt = dest_surface.fmt = d3d_format_find(113);
    unsigned r0 = reads, l0 = legacy;
    call_read();
    if (rhi_token_active()) assert(legacy == l0 && reads == r0 + 1);
    else assert(legacy == l0 + 1);
    puts("token copy PASS");
    return 0;
}
"""
    return source


def build_ui_source():
    text = (ROOT / "tests/test_rhi_ui.py").read_text()
    cut = text.index("with tempfile.TemporaryDirectory")
    namespace = {"__file__": str(ROOT / "tests/test_rhi_ui.py")}
    exec(text[:cut], namespace)
    source = namespace["source"]
    source = source.replace(
        "int rhi_token_active(void) { return 0; }\nvoid *rhi_token_lookup(uint32_t guest) { (void)guest; return NULL; }\n",
        "typedef struct void_com_class { const char *name; int count; const void_fn *methods; uint32_t vtable; } void_com_class;\n"
        "typedef struct void_com_object { void_com_class *cls; uint32_t guest; int refs; void (*destroy)(struct void_com_object *); } void_com_object;\n"
        "static uint32_t heap_tok = 0x20000;\n"
        "static uint32_t void_galloc(uint32_t n) { uint32_t p = heap_tok; heap_tok += (n + 31u) & ~31u; return p; }\n"
        "static void void_gfree(uint32_t p) { (void)p; }\n"
        "void *void_com_host(uint32_t guest) { (void)guest; abort(); return NULL; }\n"
        "uint32_t void_com_wrap(void_com_object *o, void_com_class *c, uint32_t e) { (void)o;(void)c;(void)e; abort(); return 0; }\n"
        "uint32_t void_com_release(void_com_object *o) { (void)o; abort(); return 0; }\n"
        + MODE_PREAMBLE + "\n" + token_block() + "\n")
    source = source[:source.index("int main(void)")] + r"""
static void ui_nop(void) {}
static const void_fn ui_methods[] = { ui_nop };
static void_com_class ui_cls = { "token-ui", 1, ui_methods, 0 };
static unsigned ui_dtors;
static void ui_dtor(void) { ++ui_dtors; }
static void_fn ui_find(uint32_t va) { return va == 0x0158DCE0u ? ui_dtor : NULL; }
int main(int argc, char **argv) {
    assert(argc == 2);
    token_data_dir = argv[1];
    ui_dispatch_hook = ui_find;
    rhi_ui_configure(legacy_plane, legacy_unlock);
    rhi_mode = 1;
    void_com_object object = {0};
    uint32_t guest = rhi_token_publish(&object, &ui_cls);
    assert(rhi_token_active());
    assert(MEM32(guest + 4) == 0 && MEM32(guest + 8) == 0);
    uint32_t base = void_galloc(32);
    uint32_t vt = base + 16;
    MEM32(vt) = 0x0158DCE0u;
    MEM32(base) = vt;
    MEM32(base + 4) = 1;
    MEM32(base + 8) = guest;
    uint32_t ref = base + 12;
    uint32_t sp = 0x30000;
    MEM32(sp) = 0xffu; MEM32(sp + 4) = ref;
    g_esp = sp; g_ebx = 4;
    unsigned planes = legacy_planes;
    rhi_ui_plane();
    assert(legacy_planes == planes);
    assert(g_eax == ref && g_esp == sp + 4);
    assert(MEM32(base + 4) == 0);
    assert(ui_dtors == 1);
    puts("token ui PASS");
    return 0;
}
"""
    return source


def build_texture_source():
    text = (ROOT / "tests/test_rhi_texture.py").read_text()
    cut = text.index("with tempfile.TemporaryDirectory")
    namespace = {"__file__": str(ROOT / "tests/test_rhi_texture.py")}
    exec(text[:cut], namespace)
    source = namespace["source"]
    source = source.replace(STUBS, TEXTURE_PREAMBLE + "\n" + token_block() + "\n")
    # The real token block defines rhi_publish. Drop the fixture copies that followed the stubs.
    source = source.replace(
        "static uint32_t rhi_publish(void_com_object *object, void_com_class *cls)\n"
        "{ return rhi_token_active() ? rhi_token_publish(object, cls) : void_com_wrap(object, cls, 0); }\n"
        "static uint32_t rhi_release_object(void_com_object *object)\n"
        "{ return rhi_token_owns(object) ? rhi_token_release(object) : void_com_release(object); }\n",
        "")
    source = source.replace(
        "static uint32_t void_galloc(uint32_t size) { uint32_t a=heap;heap+=(size+31)&~31u;assert(heap<0x1b00000);memset(GPTR(a),0,size);return a; }",
        "static uint32_t reuse_guest;\n"
        "static uint32_t void_galloc(uint32_t size) {\n"
        "    if (size==16 && reuse_guest) { uint32_t p=reuse_guest; reuse_guest=0; memset(GPTR(p),0,size); return p; }\n"
        "    uint32_t a=heap;heap+=(size+31)&~31u;assert(heap<0x1b00000);memset(GPTR(a),0,size);return a; }")
    source = source.replace(
        "uint32_t void_com_wrap(void_com_object *object, void_com_class *cls, uint32_t extra_guest)\n{",
        "static unsigned wraps, com_releases;\n"
        "uint32_t void_com_wrap(void_com_object *object, void_com_class *cls, uint32_t extra_guest)\n{ ++wraps;")
    source = source.replace(
        "uint32_t void_com_release(void_com_object *object)\n{",
        "uint32_t void_com_release(void_com_object *object)\n{ ++com_releases;")
    source = source[:source.index("int main(")] + r"""
static void call_release(uint32_t guest) {
    uint32_t ent = MEM32(MEM32(guest) + 8);
    g_esp = 0x180000; MEM32(g_esp) = 0xffu; MEM32(g_esp + 4) = guest;
    void_dispatch_find(ent)();
}
int main(int argc, char **argv) {
    assert(argc == 2);
    token_data_dir = argv[1];
    assert(rhi_token_active());
    unsigned w = wraps, rel = com_releases;
    d3d_surface *s = d3d_surface_new(&device, 4, 4, 21, 0, D3DPOOL_SYSTEMMEM, 0);
    assert(s && s->com.guest && s->width == 4 && s->sysmem);
    assert(MEM32(s->com.guest + 4) == 0 && MEM32(s->com.guest + 8) == 0 && MEM32(s->com.guest) != 0);
    uint32_t sg = s->com.guest;
    call_release(sg);
    drain();
    assert(!rhi_token_lookup(sg) && wraps == w && com_releases == rel);
    reuse_guest = sg;
    d3d_surface *s2 = d3d_surface_new(&device, 4, 4, 21, 0, D3DPOOL_SYSTEMMEM, 0);
    assert(s2 && s2->com.guest == sg && rhi_token_lookup(sg) == &s2->com);
    assert(MEM32(sg + 4) == 0 && MEM32(sg + 8) == 0);
    call_release(sg); drain();
    assert(wraps == w && com_releases == rel);
    d3d_texture *raw = d3d_texture_new(&device, D3DRTYPE_TEXTURE, 4, 4, 1, 1, 0, 21, D3DPOOL_SYSTEMMEM);
    assert(raw && !raw->com.guest && wraps == w);
    free(raw->sysmem); free(raw->surfaces); free(raw);
    d3d_texture *t = d3d_texture_new(&device, D3DRTYPE_TEXTURE, 4, 4, 1, 1, 0, 21, D3DPOOL_SYSTEMMEM);
    uint32_t ref = rhi_texture_wrapper(t, 0x1baaff8u, 1);
    uint32_t tg = t->com.guest;
    assert(tg && MEM32(tg + 4) == 0 && MEM32(tg + 8) == 0 && MEM32(tg) != 0);
    assert(ref && MEM32(ref - 4) == tg && MEM32(ref) == 1);
    uint32_t child = d3d_texture_surface(t, 0, 0);
    assert(child && MEM32(child + 4) == 0 && MEM32(child + 8) == 0 && rhi_token_lookup(child));
    call_release(tg); drain();
    assert(!rhi_token_lookup(tg) && wraps == w && com_releases == rel);
    d3d_texture *cube = d3d_texture_new(&device, D3DRTYPE_CUBETEXTURE, 4, 4, 1, 1, 0, 21, D3DPOOL_SYSTEMMEM);
    uint32_t cg = d3d_wrap_texture(cube);
    assert(MEM32(cg + 4) == 0 && MEM32(cg + 8) == 0);
    uint32_t face = d3d_texture_surface(cube, 3, 0);
    assert(face && rhi_token_lookup(face) && MEM32(face + 8) == 0);
    call_release(cg); drain();
    assert(wraps == w && com_releases == rel && !rhi_token_lookup(cg));
    puts("token textures PASS");
    return 0;
}
"""
    return source


def build_block_source():
    internal = (HOST / "d3d9_internal.h").read_text()
    state = internal[internal.index("typedef struct d3d_state {"):internal.index("typedef struct d3d_stateblock {")]
    block = internal[internal.index("typedef struct d3d_stateblock {"):internal.index("struct d3d_device {")]
    resource = (HOST / "d3d9_resource.c").read_text()
    start = resource.index("/* ============================================================= state blocks */")
    end = resource.index("uint32_t d3d_swapchain_create", start)
    end = end + len(function(resource[end - 1:], "uint32_t d3d_swapchain_create("))
    # function() searched from end-1 which may include a preceding newline. Recompute cleanly.
    end = resource.index("uint32_t d3d_swapchain_create", start)
    section = resource[start:end] + function(resource[end:], "uint32_t d3d_swapchain_create(") + "\n"
    return r"""
#include "rhi_context.h"
#include "native_mode.inc"
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
typedef void (*void_fn)(void);
typedef struct void_com_class { const char *name; int count; const void_fn *methods; uint32_t vtable; } void_com_class;
typedef struct void_com_object { void_com_class *cls; uint32_t guest; int refs; void (*destroy)(struct void_com_object *); } void_com_object;
typedef struct d3d_surface { void_com_object com; } d3d_surface;
typedef struct d3d_device d3d_device;
""" + state + "\n" + block + r"""
struct d3d_device { void_com_object com; uint32_t pp[14]; d3d_surface *backbuffer; d3d_state st; d3d_stateblock *recording; uint32_t frame; };
static uint8_t memory[0x400000];
static uint32_t g_esp, g_eax, g_ecx, g_cur_func, heap = 0x1000, reuse16;
static unsigned wraps, com_releases;
#define GPTR(a) (memory + (uint32_t)(a))
#define MEM32(a) (*(uint32_t *)GPTR(a))
#define ARG(i) MEM32(g_esp + 4u + 4u * (uint32_t)(i))
#define THIS_ ARG(0)
#define COM_METHOD(prefix, name, nargs) \
    static uint32_t prefix##_##name##_impl(void); \
    static void prefix##_##name(void) { uint32_t _r = prefix##_##name##_impl(); g_eax = _r; g_esp += 4u + 4u * (nargs); } \
    static uint32_t prefix##_##name##_impl(void)
#define RHI_TRACE_EVENT(...) ((void)0)
#define D3D_OK 0
#define D3DERR_INVALIDCALL 0x8876086cu
#define E_NOINTERFACE_ 0x80004002u
static const uint8_t IID_IDirect3DStateBlock9[16], IID_IUnknown[16], IID_IDirect3DSwapChain9[16];
static void_fn recorded[80];
static int nrecorded;
static const char *token_data_dir;
const char *void_data_dir(void) { return token_data_dir; }
uint32_t void_galloc(uint32_t n) {
    if (n == 16 && reuse16) { uint32_t p = reuse16; reuse16 = 0; memset(GPTR(p), 0, 16); return p; }
    uint32_t p = heap; heap += (n + 31u) & ~31u; assert(heap < sizeof memory); return p;
}
void void_gfree(uint32_t p) { (void)p; }
_Noreturn void void_fatal(const char *fmt, ...) { fprintf(stderr, "%s\n", fmt); abort(); }
uint32_t void_com_vtable(void_com_class *cls) {
    if (!cls->vtable) {
        cls->vtable = void_galloc(4u * (uint32_t)cls->count);
        for (int i = 0; i < cls->count; ++i) { recorded[nrecorded] = cls->methods[i]; MEM32(cls->vtable + 4u * (uint32_t)i) = (uint32_t)nrecorded++; }
    }
    return cls->vtable;
}
static void_com_object *com_objects[64];
static uint32_t com_n;
uint32_t void_com_wrap(void_com_object *o, void_com_class *c, uint32_t extra) {
    (void)extra; ++wraps; o->cls = c; o->refs = 1; o->guest = void_galloc(16);
    MEM32(o->guest) = void_com_vtable(c); MEM32(o->guest + 4) = 1;
    if (com_n < 64) com_objects[com_n++] = o;
    return o->guest;
}
uint32_t void_com_release(void_com_object *o) {
    ++com_releases; if (--o->refs) return (uint32_t)o->refs;
    for (uint32_t i = 0; i < com_n; ++i) if (com_objects[i] == o) com_objects[i] = NULL;
    if (o->destroy) o->destroy(o); else free(o); return 0;
}
uint32_t void_com_addref(void_com_object *o) { return (uint32_t)++o->refs; }
int void_guid_equal(uint32_t guest, const uint8_t guid[16]) { (void)guest; (void)guid; return 0; }
void *void_com_host(uint32_t guest) {
    for (uint32_t i = 0; i < com_n; ++i)
        if (com_objects[i] && com_objects[i]->guest == guest) return com_objects[i];
    abort();
    return NULL;
}
void d3d_state_release(d3d_state *s) { (void)s; }
void d3d_ref_set(void **slot, void *object) { if (slot) *slot = object; }
void rhi_buffer_ref_set(void **slot, void *object) { if (slot) *slot = object; }
void d3d_stateblock_capture(d3d_stateblock *sb);
void d3d_stateblock_apply(d3d_stateblock *sb) { (void)sb; }
void d3d_gl_present(d3d_device *d) { (void)d; }
void d3d_gl_frame_pace(void) {}
void ut3_adpf_work_end(void) {}
void (*recomp_yield_hook)(void);
""" + token_block() + "\n" + section + r"""
static void call_method(uint32_t guest, int method) {
    g_esp = 0x300000; MEM32(g_esp) = 0xffu; MEM32(g_esp + 4) = guest;
    recorded[MEM32(MEM32(guest) + 4u * (uint32_t)method)]();
}
int main(int argc, char **argv) {
    assert(argc == 3);
    token_data_dir = argv[1];
    int expect = atoi(argv[2]);
    d3d_device dev = {0}; dev.com.refs = 1;
    unsigned w = wraps, rel = com_releases;
    uint32_t guest = d3d_stateblock_create(&dev, 0);
    assert(guest && MEM32(guest) != 0);
    if (expect) assert(MEM32(guest + 4) == 0 && MEM32(guest + 8) == 0);
    call_method(guest, 4);
    call_method(guest, 2);
    if (expect) {
        assert(wraps == w && com_releases == rel && !rhi_token_lookup(guest));
        reuse16 = guest;
        uint32_t guest2 = d3d_stateblock_create(&dev, 0);
        assert(guest2 == guest && rhi_token_lookup(guest2) && MEM32(guest + 4) == 0 && MEM32(guest + 8) == 0);
        call_method(guest2, 2);
        assert(wraps == w && com_releases == rel && !rhi_token_lookup(guest2));
    } else assert(wraps == w + 1 && com_releases > rel);
    unsigned w2 = wraps, rel2 = com_releases;
    uint32_t chain = d3d_swapchain_create(&dev);
    assert(chain && MEM32(chain) != 0);
    if (expect) assert(MEM32(chain + 4) == 0 && MEM32(chain + 8) == 0);
    call_method(chain, 2);
    if (expect) assert(wraps == w2 && com_releases == rel2 && !rhi_token_lookup(chain));
    else assert(wraps == w2 + 1 && com_releases > rel2);
    puts("token stateblock/swapchain PASS");
    return 0;
}
"""


def cases(tmp):
    base = Path(tmp)
    specs = {
        "on": (None, b"1"),
        "off": (None, None),
        "native0": (b"0", b"1"),
        "native2": (b"2", b"1"),
    }
    made = {}
    for name, (native, token) in specs.items():
        directory = base / name
        write_mode(directory, native, token)
        made[name] = str(directory)
    return made


def build_host_case():
    device = (HOST / "d3d9_device.c").read_text(encoding="utf-8").replace("\r\n", "\n")
    destroy = function(device, "static void device_destroy(")
    back = function(device, "static void make_backbuffer(")
    close = function(device, "void d3d_boot_close(")
    for body, label in ((destroy, "destroy"), (back, "backbuffer"), (close, "boot_close")):
        if "rhi_release_object(&d->backbuffer->com)" not in body and "rhi_release_object(&dev->backbuffer->com)" not in body:
            raise SystemExit(label + " still releases the backbuffer as a COM object")
        if "void_com_host(d->swapchain)" in body or "void_com_release(&d->backbuffer->com)" in body:
            raise SystemExit(label + " still void_com_host/releases a token")
    if "void_com_host(d->swapchain)" in destroy:
        raise SystemExit("swapchain teardown still calls void_com_host")
    host = function(device, "static void *host_or_null(")
    return r"""#include <assert.h>
#include <stdint.h>
#include <stdlib.h>
static int token_on, lookups, hosts, guest_calls;
int rhi_token_active(void) { return token_on; }
void *rhi_token_lookup(uint32_t guest) { (void)guest; ++lookups; return (void *)(uintptr_t)0x11; }
void *rhi_guest_object(uint32_t guest) { ++guest_calls; return rhi_token_lookup(guest); }
void *void_com_host(uint32_t guest) { (void)guest; ++hosts; return (void *)(uintptr_t)0x22; }
""" + host + r"""
int main(int argc, char **argv) {
    assert(argc == 2);
    token_on = argv[1][0] == '1';
    assert(host_or_null(0) == NULL);
    void *got = host_or_null(0x1000);
    if (token_on) {
        assert(got == (void *)(uintptr_t)0x11 && guest_calls == 1 && lookups == 1 && hosts == 0);
    } else {
        assert(got == (void *)(uintptr_t)0x22 && guest_calls == 0 && lookups == 0 && hosts == 1);
    }
    return 0;
}
"""


def main():
    layouts()
    compile_and_run(build_host_case(), [], [("1",), ("0",)])
    start = os.environ.get("TOKEN_FROM", "")
    with tempfile.TemporaryDirectory(prefix="ut3-token-modes-") as tmp:
        made = cases(tmp)
        link_ctx = [str(HOST / "rhi_context.c")]
        if not start or start == "buffer":
            compile_and_run(buffer_case(), link_ctx, [(made["on"], "1"), (made["off"], "0"), (made["native0"], "0"), (made["native2"], "0")])
        if not start or start in ("buffer", "query"):
            compile_and_run(query_case(), link_ctx, [(made["on"], "1"), (made["off"], "0"), (made["native0"], "0"), (made["native2"], "0")],
                            extra=["-ffunction-sections", "-fdata-sections"], libs=["-Wl,--gc-sections", "-lGLESv2"])
        if not start or start in ("buffer", "query", "copy"):
            compile_and_run(build_copy_source(), [], [(made["on"],), (made["off"],), (made["native0"],), (made["native2"],)], extra=["-lm"])
        if not start or start in ("buffer", "query", "copy", "ui"):
            compile_and_run(build_ui_source(), [], [(made["on"],)],
                            extra=["-Wno-unused-but-set-variable", "-Wno-unused-label", "-Wl,--wrap=sub_00E0B360"])
        if start not in ("block",):
            tex = build_texture_source()
            with tempfile.TemporaryDirectory(prefix="ut3-token-tex-") as texdir:
                (Path(texdir) / "rhi_texture.inc").write_text((HOST / "rhi_texture.inc").read_text())
                compile_and_run(tex, link_ctx, [(made["on"],)], extra=["-I" + texdir, "-I" + str(ROOT / "android/texconv"),
                    "-I" + str(ROOT / "reference/dxvk/include/vulkan/include"), "-lm"])
        compile_and_run(build_block_source(), link_ctx, [(made["on"], "1"), (made["off"], "0"), (made["native0"], "0"), (made["native2"], "0")])
    print("test_rhi_token PASS")


if __name__ == "__main__":
    main()
