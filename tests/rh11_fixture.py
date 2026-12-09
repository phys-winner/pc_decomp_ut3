"""Extract real integration consumers for the RH11 host fixture."""
from pathlib import Path

def function(source, signature):
    start = source.index(signature)
    end = source.index('{', start) + 1
    depth = 1
    while depth:
        depth += (source[end] == '{') - (source[end] == '}')
        end += 1
    return source[start:end] + '\n'

def integration_fixture(fixture, host):
    device = (host / 'd3d9_device.c').read_text()
    native = (host / 'rhi_native.inc').read_text()
    prefix = r'''
#define E_NOINTERFACE_ 0x80004002u
static void run_shadow_retire(void *args) { rhi_refs_reclaim(*(RhiHandle *)args); }
void rhi_shadow_retire(uint32_t guest, RhiRefKind kind) {
    RhiHandle h = rhi_refs_retire(guest,kind);
    if (h) d3d_rt_call(run_shadow_retire,&h,sizeof h);
}
'''
    fixture = fixture.replace('/* COM_SUPPORT */', prefix + '/* COM_SUPPORT */') if '/* COM_SUPPORT */' in fixture else fixture.replace('/* Production COM plumbing', prefix + '\n/* Production COM plumbing',1)
    prefix = r'''
#define DEV (&device)
#define rhi_mode mode
static void rhi_native_bad_decl(void);
#define DIRTY(d,v) D3D_RT_DIRTY(d,v)
#define bind_ref d3d_ref_set
#define rhi_states(d) rhi_context_states(d)
static uint32_t bound_decl=UINT32_MAX, bound_vs=UINT32_MAX, bound_ps=UINT32_MAX;
void *void_com_host(uint32_t guest);
uint32_t void_com_release(void_com_object *object);
int rhi_token_active(void) { return 0; }
#ifndef RHI_GUEST_OBJECT_DEFINED
#define RHI_GUEST_OBJECT_DEFINED
void *rhi_guest_object(uint32_t guest) { return void_com_host(guest); }
#endif
uint32_t rhi_release_object(void_com_object *object) { return void_com_release(object); }
'''
    consumers = '\n'.join(function(device, sig) for sig in (
        'static void d3d_object_ref(', 'void d3d_ref_set(', 'static void *host_or_null(',
        'static inline uint32_t api_set_vertex_declaration(',
        'static inline uint32_t api_set_vertex_shader(', 'static inline uint32_t api_set_pixel_shader(',
        'COM_METHOD(dev, SetVertexDeclaration,', 'COM_METHOD(dev, SetVertexShader,', 'COM_METHOD(dev, SetPixelShader,',
        'COM_METHOD(dev, GetVertexDeclaration,', 'COM_METHOD(dev, GetVertexShader,', 'COM_METHOD(dev, GetPixelShader,'))
    fixture = fixture.replace('/* DEVICE_GETTERS */', '')
    legacy = r'''
static uint64_t rhi_calls[1], rhi_native_calls[1];
enum { RHI_SHADERS };
enum { RHI_FB_SHADER_BIND }; static unsigned rhi_fallback_kind;
static int rhi_native_lossy_skip_enabled(void) { return 0; }
static void rhi_note_native_fallback(const char *reason) { (void)reason; }
static unsigned bad_decl_calls;
static void rhi_native_bad_decl(void) { ++bad_decl_calls; }
#define rhi_state_event(...) ((void)0)
#define RHI_STATE_FALLBACK(...) ((void)0)
#define rhi_check(which,label,index,actual,expected) do { (void)(actual); (void)(expected); } while(0)
static void rhi_return(uint32_t sp, unsigned bytes, uint32_t result) { rhi_shader_return(sp,bytes,result); }
static d3d_device *rhi_device(uint32_t guest) { return device.recording ? NULL : rhi_shader_device(guest); }
'''
    legacy += function(native, 'static void rhi_set_bound_shader_state(void)')
    fixture = fixture.replace('/* LEGACY_BIND */', prefix + consumers + legacy)
    return fixture
