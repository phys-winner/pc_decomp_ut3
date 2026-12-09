"""Generate the complete, unapplied RH11 device/native/trace integration."""
from pathlib import Path
import difflib
ROOT = Path(__file__).resolve().parents[1]

def candidate_sources():
    p = ROOT / 'android/host/d3d9_device.c'
    s = p.read_text()
    s = s.replace('#include "rhi_context.h"', '#include "rhi_context.h"\n#include "rhi_shader.inc"', 1)
    s = s.replace('static void bound_clear(void)       /*', 'static void rhi_shader_invalidate_bindings(void)\n{ bound_decl = bound_vs = bound_ps = BOUND_UNKNOWN; }\n\nstatic void bound_clear(void)       /*', 1)
    s = s.replace('    rhi_context_forget(d);', '    rhi_shader_forget_device(d);\n    rhi_context_forget(d);', 1)
    marker = '    void_dispatch_add(0x015970E0u, rhi_set_render_target);'
    assert marker in s
    s = s.replace(marker, marker + '\n    rhi_shader_activate();', 1)
    # COM-compatible native payloads make generic refs/lookups/getters correct
    # without additional shader probes. These consumers remain byte-identical.
    result = {p: s}
    p = ROOT / 'android/host/rhi_native.inc'
    s = p.read_text()
    # Keep a documented forwarding boundary for the legacy port7 bind path.
    marker = 'static void rhi_set_bound_shader_state(void)'
    assert marker in s
    marker = '/* 01596D70 / 01596DA0 (Shader, BufferIndex, BaseIndex, NumBytes, NewValue):'
    assert marker in s
    s = s.replace(marker, '/* Keep the port7 binder available for RH11 legacy objects after a mode flip. */\nstatic void rhi_shader_activate(void)\n{ rhi_shader_init(&rhi_mode, rhi_shader_invalidate_bindings, rhi_set_bound_shader_state); }\n\n' + marker, 1)
    result[p] = s
    p = ROOT / 'android/host/rhi_trace.inc'
    s = p.read_text()
    s = s.replace('void rhi_trace_init(void);', 'void rhi_trace_init(void);\nvoid rhi_shader_log(void);', 1)
    marker = '    rhi_refs_counters(&refs);'
    assert marker in s
    s = s.replace(marker, marker + '\n    rhi_shader_log();', 1)
    result[p] = s
    return result

if __name__ == '__main__':
    patch = ''
    for path, after in candidate_sources().items():
        name = path.relative_to(ROOT).as_posix()
        patch += ''.join(difflib.unified_diff(path.read_text().splitlines(keepends=True), after.splitlines(keepends=True), fromfile='a/' + name, tofile='b/' + name, n=1))
    (ROOT / 'tests/rh11_integration.patch').write_text(patch)
