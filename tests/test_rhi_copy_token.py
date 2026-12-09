"""SLX6 real resolve producer, persistent views, delayed queue and Vulkan selector."""
from pathlib import Path
import os,subprocess,tempfile
ROOT=Path(__file__).resolve().parents[1]
HOST=Path(os.environ.get('RH15_HOST',str(ROOT/'android/host')))
text=(ROOT/'tests/test_rhi_copy.py').read_text()
ns={'__file__':str(ROOT/'tests/test_rhi_copy.py')}
exec(text[:text.index('with tempfile.TemporaryDirectory')],ns)
source,function=ns['source'],ns['function']
extra=(ROOT/'tests/test_rhi_copy_token.c').read_text()
types=extra[extra.index('/* TYPES */')+len('/* TYPES */'):extra.index('/* BACKEND */')]
backend=extra[extra.index('/* BACKEND */')+len('/* BACKEND */'):extra.index('/* MAIN */')]
main=extra[extra.index('/* MAIN */')+len('/* MAIN */'):]
source=source.replace('typedef struct { d3d_surface s; int has_gl; void *vk; } d3d_surface_rt;\n','')
source=source.replace('static d3d_device device',types+'\nstatic d3d_device device')
source=source.replace('static d3d_device device','static int fail_view_alloc;\n'
    'static void *view_alloc(size_t n,size_t size) {return fail_view_alloc?NULL:calloc(n,size);}\n'
    'static d3d_device device')
source=source.replace('static d3d_texture source_texture,dest_texture;',
    'static d3d_texture_rt source_storage,dest_storage;\n#define source_texture source_storage.t\n#define dest_texture dest_storage.t')
source=source.replace('static d3d_surface source_surface,dest_surface;',
    'static d3d_surface_rt source_view,dest_view;\n#define source_surface source_view.s\n#define dest_surface dest_view.s')
source=source.replace('static int rhi_trace_enabled=1,d3d_vk_active,rhi_mode=1;',
    'static int context_ok=1,view_ok=1;static unsigned native_views;\nstatic int rhi_trace_enabled=1,d3d_vk_active,rhi_mode=1;')
source=source.replace('return &device;}','return context_ok?&device:NULL;}')
source=source.replace('return ref==surface_ref?&view:NULL;','return view_ok && ref==surface_ref?&view:NULL;')
if 'd3d_surface *rhi_copy_texture_surface(' in source:
    a=source.index('{',source.index('d3d_surface *rhi_copy_texture_surface('))+1
    source=source[:a]+'++native_views;'+source[a:]
    view=function(source,'d3d_surface *rhi_copy_texture_surface(')
    source=source.replace(view,view.replace('calloc(1, sizeof(d3d_surface_rt))','view_alloc(1, sizeof(d3d_surface_rt))'))
source=source.replace('static void void_fatal(const char *fmt,...) {fprintf(stderr,"%s\\n",fmt);abort();}',
    'static _Noreturn void void_fatal(const char *fmt,...) {va_list ap;va_start(ap,fmt);vfprintf(stderr,fmt,ap);va_end(ap);fputc(10,stderr);exit(70);}')
source=source.replace('int rhi_token_active(void) { return 0; }','static int token_on;\nint rhi_token_active(void) { return token_on && rhi_mode==1; }')
resources=(HOST/'rhi_vk_resources.inc').read_text()
backend=backend.replace('/* VK_SURFACE */',function(resources,'static vk_attachment vk_surface('))
backend=backend.replace('/* VK_COPY */',function((HOST/'rhi_vk_operations.inc').read_text(),'int rhi_vk_copy_record('))
backend=backend.replace('int rhi_vk_copy_record(', 'static int real_vk_copy_record(')
backend+='''
int rhi_vk_copy_record(const RhiCopyRecord *a) {
    submitted=*a;
    assert(a->dst==dest_texture.surfaces[a->destination_face*dest_texture.levels]);
    return real_vk_copy_record(a);
}
'''
source=source.replace('int rhi_vk_copy_record(const RhiCopyRecord *a) {(void)a;assert(0);return 0;}','')
a=source.index('#define RHI_COPY_PRODUCER')
source=source[:a]+backend+'\n'+source[a:]
source=source[:source.index('int main(int argc,char **argv)')]+main
flags=['-std=gnu11','-O1','-g','-Wall','-Wextra','-Werror','-Wno-unused-function','-Wno-unused-variable',
       '-Wno-missing-field-initializers','-ffunction-sections','-Wl,--gc-sections','-I'+str(HOST),
       '-I'+str(ns['_SL5']/'reference/dxvk/include/vulkan/include')]
if os.environ.get('SLX6_SANITIZE'):
    flags+=['-fsanitize=address,undefined','-fno-omit-frame-pointer']
with tempfile.TemporaryDirectory(prefix='ut3-slx6-copy-') as tmp:
    p=Path(tmp);(p/'copy.c').write_text(source)
    subprocess.run(['cc',*flags,str(p/'copy.c'),'-lm','-o',str(p/'copy')],check=True)
    r=subprocess.run([str(p/'copy')],capture_output=True,text=True)
    print(r.stdout+r.stderr,end='')
    if os.environ.get('SLX6_NEGATIVE'):
        assert r.returncode and 'target && record->dst==target' in r.stderr
        print('Unpatched port22 deterministic persistent-view regression: EXPECTED FAIL')
    else:
        r.check_returncode()
        for case in ('reject','view','gles-reject','gles-view','oom','gles-oom','context','missing','aspect','features','resolve'):
            r=subprocess.run([str(p/'copy'),case],capture_output=True,text=True)
            assert r.returncode==70,(case,r.returncode,r.stdout,r.stderr)
            assert '[rhi-copy]' in r.stderr and 'CopyToResolveTarget' in r.stderr
            if case!='context':
                assert 'src-kind=surface fmt=113 size=2344x1080' in r.stderr,r.stderr
                assert 'dst-kind=cube fmt=113 size=2344x1080' in r.stderr,r.stderr
            else:
                assert 'src-kind=null fmt=0 size=0x0' in r.stderr and 'dst-kind=null fmt=0 size=0x0' in r.stderr
            if case in ('missing','aspect','features','resolve'):
                assert 'Native Vulkan copy has no valid transfer path' in r.stderr
                assert 'face=5 level=0' in r.stderr and 'sr=(0,0,2344,1080)' in r.stderr
            print('SLX6 named fatal '+case+': '+r.stderr.strip())

if not os.environ.get('SLX6_NEGATIVE'):
    # Real resource-token publication/destruction, including the queued frees.
    # This fixture has the actual COM implementation, not the copy test's IDs.
    import test_rhi_token as tokens
    life=tokens.build_texture_source()
    life=life[:life.index('int main(')]
    life=life.replace('static unsigned wraps, com_releases;',
        'static unsigned wraps, com_releases, freed_views, freed_textures;')
    for sig,counter in (('static void run_surface_free(', 'freed_views'),
                        ('static void run_texture_free(', 'freed_textures')):
        a=life.index('{',life.index(sig))+1
        life=life[:a]+'++'+counter+';'+life[a:]
    life+='''
static unsigned consumed;
static void check_live_copy(const RhiCopyRecord *a) {
    assert(!freed_views && !freed_textures && a->src && a->dst);
    assert(a->src->width==16 && a->src->height==16 && a->dst->format==113);
    assert(a->dst->face==5 && !a->dst->level && a->dst->container->levels==3);
    assert(a->dst==a->dst->container->surfaces[15]);
    if(d3d_vk_active)assert(TEX_RT(a->dst->container)->vk);else assert(a->dst->container->gl);
    if(a->src->container)assert(a->src->level==1 && a->src->container->levels==2);
    ++consumed;
}
static void gl_blit(d3d_surface *s,const uint32_t *sr,d3d_surface *d,const uint32_t *dr,uint32_t filter) {
    RhiCopyRecord a={.src=s,.dst=d};(void)sr;(void)dr;(void)filter;check_live_copy(&a);
}
int rhi_vk_copy_record(const RhiCopyRecord *a) {check_live_copy(a);return 1;}
void rhi_copy_event(unsigned event,uint64_t count) {(void)event;(void)count;}
'''
    copy=(HOST/'rhi_copy.inc').read_text()
    life+=function(copy,'static const char *rhi_copy_surface_kind(')
    life+=function(copy,'void rhi_copy_fail(const char *routine, const char *reason, const RhiCopyRecord *a)\n{')
    life+=function(copy,'static void rhi_copy_run(')
    life+='''
static void check_before_free(void *arg) {
    d3d_surface *s=*(d3d_surface **)arg;
    assert(!freed_views && !freed_textures && s->container && !s->com.guest);
    assert(s->width==16 && s->height==16 && s->format==113 && s->face==5);
    if(d3d_vk_active)assert(TEX_RT(s->container)->vk);else assert(s->container->gl);
}
int main(int argc,char **argv) {
    assert(argc==2);token_data_dir=argv[1];rhi_mode=texture_mode=1;
    assert(rhi_token_active());
    for(unsigned backend=0;backend<2;++backend) {
        d3d_vk_active=backend;freed_views=freed_textures=0;
        unsigned w=wraps,r=com_releases;
        d3d_texture *t=d3d_texture_new(&device,5,16,16,1,1,1,113,0);
        uint32_t guest=d3d_wrap_texture(t);
        d3d_surface *s=rhi_copy_texture_surface(t,5);
        assert(s && s==rhi_copy_texture_surface(t,5) && !s->com.guest);
        d3d_rt_call(check_before_free,&s,sizeof s);
        rhi_release_object(&t->com);
        assert(!rhi_token_lookup(guest) && !freed_views && !freed_textures);
        drain();
        assert(freed_views==1 && freed_textures==1 && wraps==w && com_releases==r);
    }
    for(unsigned backend=0;backend<2;++backend)for(unsigned standalone=0;standalone<2;++standalone) {
        d3d_vk_active=backend;freed_views=freed_textures=consumed=0;
        d3d_texture *t=d3d_texture_new(&device,5,16,16,1,3,1,113,0);
        uint32_t guest=d3d_wrap_texture(t);
        d3d_surface *dst=rhi_copy_texture_surface(t,5),*src;
        d3d_texture *st=NULL;
        if(standalone)src=d3d_surface_new(&device,16,16,113,1,0,4);
        else {
            st=d3d_texture_new(&device,3,32,32,1,2,1,113,0);d3d_wrap_texture(st);
            src=texture_surface_view(st,0,1);
        }
        RhiCopyRecord a={.src=src,.dst=dst,.sr={0,0,16,16},.dr={0,0,16,16}};
        d3d_rt_call(rhi_copy_run,&a,sizeof a);
        rhi_release_object(d3d_surface_owner(src));rhi_release_object(&t->com);
        assert(!rhi_token_lookup(guest) && !freed_views && !freed_textures && !consumed);
        /* Recreate before the old copy is consumed. New guest identities and
         * views must not overwrite the old queued host objects. */
        d3d_texture *replacement=d3d_texture_new(&device,5,32,32,1,3,1,113,0);
        d3d_wrap_texture(replacement);
        d3d_surface *new_dst=rhi_copy_texture_surface(replacement,5);
        assert(replacement!=t && new_dst!=dst && new_dst->width==32);
        drain();assert(consumed==1 && freed_views==2 && freed_textures==1+!standalone);
        rhi_release_object(&replacement->com);drain();
    }
    puts("SLX6 real token ownership, cold face reuse, queued consumer-before-free and no COM boundaries: 2/2 PASS");
    puts("VSLX6 actual rhi_copy_run before final frees and replacement creation, cube mip stride and standalone/MSAA or mip1 source: 4/4 PASS");
    return 0;
}
'''
    with tempfile.TemporaryDirectory(prefix='ut3-slx6-lifetime-') as tmp:
        p=Path(tmp);(p/'rhi-token').write_bytes(b'1')
        tokens.compile_and_run(life,[str(HOST/'rhi_context.c')],[(str(p),)],
            extra=['-I'+str(ROOT/'android/texconv'),'-I'+str(ns['_SL5']/'reference/dxvk/include/vulkan/include'),'-lm'])
