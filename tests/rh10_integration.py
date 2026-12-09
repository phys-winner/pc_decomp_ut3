"""Prepare the explicit RH10 hooks for files owned by other workers; never apply them."""
from pathlib import Path
import difflib

ROOT = Path(__file__).resolve().parents[1]

def candidate_sources():
    p = ROOT / "android/host/d3d9_device.c"
    s = p.read_text()
    s = s.replace("bind_ref(&state->streams[i], NULL)", "rhi_buffer_ref_set(&state->streams[i], NULL)")
    s = s.replace("bind_ref(&state->indices, NULL)", "rhi_buffer_ref_set(&state->indices, NULL)")
    for before, after in (
        ("d3d_ref_set(&d->recording->state.streams[n], host_or_null(buffer))", "rhi_buffer_ref_set(&d->recording->state.streams[n], rhi_buffer_resolve(buffer))"),
        ("bind_ref(&d->st.streams[n], host_or_null(buffer))", "rhi_buffer_ref_set(&d->st.streams[n], rhi_buffer_resolve(buffer))"),
        ("d3d_ref_set(&d->recording->state.indices, host_or_null(buffer))", "rhi_buffer_ref_set(&d->recording->state.indices, rhi_buffer_resolve(buffer))"),
        ("bind_ref(&d->st.indices, host_or_null(buffer))", "rhi_buffer_ref_set(&d->st.indices, rhi_buffer_resolve(buffer))"),
        ("bind_ref(&d->st.streams[0], NULL)", "rhi_buffer_ref_set(&d->st.streams[0], NULL)"),
        ("bind_ref(&d->st.indices, NULL)", "rhi_buffer_ref_set(&d->st.indices, NULL)"),
        ("bind_ref(&d->st.streams[i], s->streams[i])", "rhi_buffer_ref_set(&d->st.streams[i], s->streams[i])"),
        ("bind_ref(&d->st.indices, s->indices)", "rhi_buffer_ref_set(&d->st.indices, s->indices)"),
    ):
        assert before in s or after in s, before
        s = s.replace(before, after)
    for method in ("GetStreamSource", "GetIndices"):
        a = s.index("COM_METHOD(dev, " + method + ",")
        b = s.index("\n}", a) + 2
        s = s[:a] + s[a:b].replace("void_com_addref(o)", "rhi_buffer_object_addref(o)") + s[b:]
    for method, indexed in (("DrawPrimitive", 0), ("DrawIndexedPrimitive", 1)):
        a = s.index("COM_METHOD(dev, " + method + ",")
        b = s.index("\n}", a) + 2
        guard = f"    if (!rhi_buffer_bindings_unlocked(d, {indexed})) return D3DERR_INVALIDCALL;"
        body = s[a:b]
        if guard not in body:
            body = body.replace("    if (!count) return D3D_OK;", "    if (!count) return D3D_OK;\n" + guard)
        s = s[:a] + body + s[b:]
    for before, after in (
        ("    d3d_rt_device_reset(d);", "    d3d_rt_device_reset(d);\n    rhi_buffer_collect();"),
        ("    d3d_gl_present(d);", "    d3d_gl_present(d);\n    rhi_buffer_collect();"),
        ("    if (g_d3d_device == d) g_d3d_device = NULL;", "    rhi_buffer_collect();\n    if (g_d3d_device == d) g_d3d_device = NULL;"),
    ):
        if after not in s:
            assert before in s
            s = s.replace(before, after)
    if '#define RHI_BUFFER_HOOKS' not in s:
        s = s.replace('#include "rhi_query.inc"', '#include "rhi_query.inc"\n#define RHI_BUFFER_HOOKS\n#include "rhi_buffer.inc"\n#undef RHI_BUFFER_HOOKS')
    entries = [
        ("01592D30", "rhi_create_index_buffer"), ("01592BE0", "rhi_lock_index_buffer"), ("01592C70", "rhi_unlock_index_buffer"),
        ("01593090", "rhi_create_vertex_buffer"), ("01592F30", "rhi_lock_vertex_buffer"), ("01592FD0", "rhi_unlock_vertex_buffer"),
        ("0158D3D0", "rhi_vertex_buffer_addref"), ("0158D3F0", "rhi_vertex_buffer_removeref"), ("0158D410", "rhi_vertex_buffer_refcount"),
        ("0158D350", "rhi_index_buffer_addref"), ("0158D370", "rhi_index_buffer_removeref"), ("0158D390", "rhi_index_buffer_refcount"),
    ]
    registrations = "\n".join(f"    void_dispatch_add(0x{va}u, {fn});" for va, fn in entries)
    marker = "    void_dispatch_add(0x0158D750u, rhi_query_addref);"
    assert marker in s
    if 'void_dispatch_add(0x01592D30u, rhi_create_index_buffer);' not in s:
        s = s.replace(marker, registrations + "\n" + marker)
    result = {p: s}
    p = ROOT / "android/host/rhi_native.inc"
    s = p.read_text().replace("bind_ref(&d->st.indices, NULL)", "rhi_buffer_ref_set(&d->st.indices, NULL)")
    for method, indexed, pop in (("rhi_draw_indexed_primitive", 1, "0x1C"), ("rhi_draw_primitive", 0, "0xC")):
        a = s.index("static void " + method + "(void)")
        b = s.index("\n}", a) + 2
        body = s[a:b]
        guard = f"    if (count && !rhi_buffer_bindings_unlocked(d, {indexed})) {{ rhi_return(sp, {pop}, D3DERR_INVALIDCALL); return; }}"
        if guard not in body:
            body = body.replace("    rhi_draw_submit(d, &draw);", guard + "\n    rhi_draw_submit(d, &draw);")
        s = s[:a] + body + s[b:]
    result[p] = s
    p = ROOT / "android/host/rhi_trace.inc"
    s = p.read_text()
    marker = "    RhiRefCounters refs;"
    assert marker in s
    result[p] = s if '    rhi_buffer_trace();' in s else s.replace(marker, "    rhi_buffer_trace();\n" + marker, 1)
    return result

if __name__ == "__main__":
    patch = ""
    for path, after in candidate_sources().items():
        name = path.relative_to(ROOT).as_posix()
        patch += "".join(difflib.unified_diff(path.read_text().splitlines(keepends=True),
            after.splitlines(keepends=True), fromfile="a/" + name, tofile="b/" + name))
    (ROOT / "tests/rh10_integration.patch").write_text(patch)
